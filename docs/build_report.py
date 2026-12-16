"""Build the WiFiScope university project report (DOCX)."""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

from docx import Document
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH, WD_TAB_ALIGNMENT, WD_TAB_LEADER
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor

BASE = Path(__file__).resolve().parent.parent
DOCS = BASE / "docs"
FIGURES = DOCS / "figures"
CAPTURES = DOCS / "captures"
# Usage: python build_report.py [out.docx] [toc_pages.json]
OUT = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else DOCS / "report-masked.docx"
TOC_PAGES = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else DOCS / "toc_pages-masked.json"

FONT_BODY = "Calibri"
FONT_CODE = "Consolas"
NAVY = "1F3864"
BLUE = "2E74B5"
SLATE = "475569"
GRAY = "6B7280"
HEADER_BG = "1F3864"
CODE_BG = "F4F6F8"
RULE_COLOR = "C9D4E3"

TOC_ENTRIES = [
    "Abstract",
    "1 Introduction",
    "2 Background",
    "3 Requirements and design",
    "4 Implementation",
    "5 Testing and results",
    "6 Discussion",
    "7 Conclusion",
    "References",
    "Appendix A: Build and run",
    "Appendix B: Command reference",
    "Appendix C: Captured output",
    "Appendix D: Project layout",
]


# ---------------------------------------------------------------------------
# Basic OOXML helpers
# ---------------------------------------------------------------------------
def shade(cell, fill):
    tc_pr = cell._tc.get_or_add_tcPr()
    shd = OxmlElement("w:shd")
    shd.set(qn("w:val"), "clear")
    shd.set(qn("w:color"), "auto")
    shd.set(qn("w:fill"), fill)
    tc_pr.append(shd)


def set_cell_margins(cell, top=70, start=100, bottom=70, end=100):
    tc = cell._tc
    tc_pr = tc.get_or_add_tcPr()
    tc_mar = tc_pr.first_child_found_in("w:tcMar")
    if tc_mar is None:
        tc_mar = OxmlElement("w:tcMar")
        tc_pr.append(tc_mar)
    for tag, val in (("w:top", top), ("w:start", start), ("w:bottom", bottom), ("w:end", end)):
        node = tc_mar.find(qn(tag))
        if node is None:
            node = OxmlElement(tag)
            tc_mar.append(node)
        node.set(qn("w:w"), str(val))
        node.set(qn("w:type"), "dxa")


def set_repeat_header(row):
    tr_pr = row._tr.get_or_add_trPr()
    header = OxmlElement("w:tblHeader")
    header.set(qn("w:val"), "true")
    tr_pr.append(header)


def set_cant_split(row):
    tr_pr = row._tr.get_or_add_trPr()
    cant = OxmlElement("w:cantSplit")
    cant.set(qn("w:val"), "true")
    tr_pr.append(cant)


def add_bottom_border(paragraph, color=RULE_COLOR, size=6):
    p_pr = paragraph._p.get_or_add_pPr()
    p_bdr = OxmlElement("w:pBdr")
    bottom = OxmlElement("w:bottom")
    bottom.set(qn("w:val"), "single")
    bottom.set(qn("w:sz"), str(size))
    bottom.set(qn("w:space"), "4")
    bottom.set(qn("w:color"), color)
    p_bdr.append(bottom)
    p_pr.append(p_bdr)


def add_field(paragraph, instruction, placeholder="1"):
    run = paragraph.add_run()
    fld_begin = OxmlElement("w:fldChar")
    fld_begin.set(qn("w:fldCharType"), "begin")
    run._r.append(fld_begin)
    run = paragraph.add_run()
    instr = OxmlElement("w:instrText")
    instr.set(qn("xml:space"), "preserve")
    instr.text = f" {instruction} "
    run._r.append(instr)
    run = paragraph.add_run()
    fld_sep = OxmlElement("w:fldChar")
    fld_sep.set(qn("w:fldCharType"), "separate")
    run._r.append(fld_sep)
    paragraph.add_run(placeholder)
    run = paragraph.add_run()
    fld_end = OxmlElement("w:fldChar")
    fld_end.set(qn("w:fldCharType"), "end")
    run._r.append(fld_end)


# ---------------------------------------------------------------------------
# Text and layout helpers
# ---------------------------------------------------------------------------
MARKUP = re.compile(r"(\*\*[^*]+\*\*|`[^`]+`)")


def add_markup(paragraph, text):
    for part in MARKUP.split(text):
        if not part:
            continue
        if part.startswith("**") and part.endswith("**"):
            run = paragraph.add_run(part[2:-2])
            run.bold = True
        elif part.startswith("`") and part.endswith("`"):
            run = paragraph.add_run(part[1:-1])
            run.font.name = FONT_CODE
            run.font.size = Pt(9)
            run.font.color.rgb = RGBColor(0x0F, 0x3B, 0x5C)
        else:
            paragraph.add_run(part)


def para(doc, text, style=None, align=None, space_after=None, keep_with_next=False):
    paragraph = doc.add_paragraph(style=style) if style else doc.add_paragraph()
    add_markup(paragraph, text)
    if align is not None:
        paragraph.alignment = align
    if space_after is not None:
        paragraph.paragraph_format.space_after = Pt(space_after)
    if keep_with_next:
        paragraph.paragraph_format.keep_with_next = True
    return paragraph


def bullet(doc, text, level=1):
    style = "List Bullet" if level == 1 else "List Bullet 2"
    paragraph = doc.add_paragraph(style=style)
    add_markup(paragraph, text)
    paragraph.paragraph_format.space_after = Pt(2)
    return paragraph


def step(doc, number, text):
    paragraph = doc.add_paragraph()
    paragraph.paragraph_format.left_indent = Cm(0.65)
    paragraph.paragraph_format.first_line_indent = Cm(-0.65)
    paragraph.paragraph_format.space_after = Pt(3)
    add_markup(paragraph, f"{number}.  {text}")
    return paragraph


def caption(doc, text):
    paragraph = doc.add_paragraph(style="Caption")
    add_markup(paragraph, text)
    paragraph.alignment = WD_ALIGN_PARAGRAPH.CENTER
    return paragraph


def figure(doc, path, width_cm, text):
    paragraph = doc.add_paragraph()
    paragraph.alignment = WD_ALIGN_PARAGRAPH.CENTER
    paragraph.paragraph_format.keep_with_next = True
    paragraph.paragraph_format.space_after = Pt(2)
    paragraph.add_run().add_picture(str(path), width=Cm(width_cm))
    caption(doc, text)


def code_block(doc, text, size=7.5):
    lines = text.splitlines() if isinstance(text, str) else list(text)
    table = doc.add_table(rows=1, cols=1)
    table.alignment = WD_TABLE_ALIGNMENT.CENTER
    table.autofit = False
    set_cant_split(table.rows[0])
    cell = table.cell(0, 0)
    cell.width = Cm(17.0)
    shade(cell, CODE_BG)
    set_cell_margins(cell, 80, 110, 80, 110)
    first = True
    for line in lines:
        paragraph = cell.paragraphs[0] if first else cell.add_paragraph()
        first = False
        paragraph.paragraph_format.space_before = Pt(0)
        paragraph.paragraph_format.space_after = Pt(0)
        paragraph.paragraph_format.line_spacing = 1.0
        run = paragraph.add_run(line if line else " ")
        run.font.name = FONT_CODE
        run.font.size = Pt(size)
        run.font.color.rgb = RGBColor(0x1F, 0x29, 0x37)
    spacer = doc.add_paragraph()
    spacer.paragraph_format.space_after = Pt(2)
    spacer.paragraph_format.space_before = Pt(0)


def table(doc, headers, rows, widths, font_size=8.5, first_col_bold=False):
    tbl = doc.add_table(rows=1, cols=len(headers))
    tbl.style = "Table Grid"
    tbl.alignment = WD_TABLE_ALIGNMENT.CENTER
    tbl.autofit = False
    header_cells = tbl.rows[0].cells
    for i, (text, width) in enumerate(zip(headers, widths)):
        cell = header_cells[i]
        cell.width = Cm(width)
        shade(cell, HEADER_BG)
        set_cell_margins(cell, 60, 90, 60, 90)
        paragraph = cell.paragraphs[0]
        paragraph.paragraph_format.space_after = Pt(0)
        run = paragraph.add_run(text)
        run.bold = True
        run.font.size = Pt(font_size)
        run.font.color.rgb = RGBColor(0xFF, 0xFF, 0xFF)
    set_repeat_header(tbl.rows[0])
    for row in rows:
        cells = tbl.add_row().cells
        for i, value in enumerate(row):
            cell = cells[i]
            cell.width = Cm(widths[i])
            set_cell_margins(cell, 50, 90, 50, 90)
            paragraph = cell.paragraphs[0]
            paragraph.paragraph_format.space_after = Pt(0)
            add_markup(paragraph, str(value))
            for run in paragraph.runs:
                run.font.size = Pt(font_size)
                if i == 0 and first_col_bold:
                    run.bold = True
    spacer = doc.add_paragraph()
    spacer.paragraph_format.space_after = Pt(2)
    spacer.paragraph_format.space_before = Pt(0)


# ---------------------------------------------------------------------------
# Document construction
# ---------------------------------------------------------------------------
def setup_document():
    doc = Document()
    section = doc.sections[0]
    section.page_width = Cm(21.0)
    section.page_height = Cm(29.7)
    section.top_margin = Cm(2.0)
    section.bottom_margin = Cm(1.9)
    section.left_margin = Cm(2.0)
    section.right_margin = Cm(2.0)
    section.header_distance = Cm(1.0)
    section.footer_distance = Cm(0.9)
    section.different_first_page_header_footer = True

    normal = doc.styles["Normal"]
    normal.font.name = FONT_BODY
    normal.font.size = Pt(10.5)
    normal.font.color.rgb = RGBColor(0x26, 0x26, 0x26)
    normal.paragraph_format.space_after = Pt(6)
    normal.paragraph_format.line_spacing = 1.12
    normal.paragraph_format.widow_control = True

    heading_specs = [
        ("Heading 1", 16, NAVY, 16, 6),
        ("Heading 2", 12.5, BLUE, 12, 4),
        ("Heading 3", 11, SLATE, 10, 3),
    ]
    for name, size, color, before, after in heading_specs:
        style = doc.styles[name]
        style.font.name = FONT_BODY
        style.font.size = Pt(size)
        style.font.bold = True
        style.font.color.rgb = RGBColor.from_string(color)
        style.paragraph_format.space_before = Pt(before)
        style.paragraph_format.space_after = Pt(after)
        style.paragraph_format.keep_with_next = True

    for name in ("List Bullet", "List Bullet 2"):
        style = doc.styles[name]
        style.font.name = FONT_BODY
        style.font.size = Pt(10.5)
        style.paragraph_format.space_after = Pt(2)

    cap_style = doc.styles["Caption"]
    cap_style.font.name = FONT_BODY
    cap_style.font.size = Pt(8.5)
    cap_style.font.italic = True
    cap_style.font.color.rgb = RGBColor.from_string(GRAY)
    cap_style.paragraph_format.space_before = Pt(2)
    cap_style.paragraph_format.space_after = Pt(10)

    # Header (not on the title page).
    header_paragraph = section.header.paragraphs[0]
    header_paragraph.text = ""
    header_run = header_paragraph.add_run("WiFiScope  |  University project report")
    header_run.font.name = FONT_BODY
    header_run.font.size = Pt(8.5)
    header_run.font.color.rgb = RGBColor.from_string(GRAY)
    add_bottom_border(header_paragraph)

    # Footer with page fields.
    footer_paragraph = section.footer.paragraphs[0]
    footer_paragraph.text = ""
    footer_paragraph.paragraph_format.tab_stops.add_tab_stop(Cm(17.0), WD_TAB_ALIGNMENT.RIGHT)
    footer_paragraph.paragraph_format.tab_stops.add_tab_stop(Cm(8.5), WD_TAB_ALIGNMENT.CENTER)
    left = footer_paragraph.add_run("Amir  |  December 2026")
    left.font.size = Pt(8.5)
    left.font.color.rgb = RGBColor.from_string(GRAY)
    footer_paragraph.add_run("\t")
    center = footer_paragraph.add_run("WiFiScope 1.0.0")
    center.font.size = Pt(8.5)
    center.font.color.rgb = RGBColor.from_string(GRAY)
    footer_paragraph.add_run("\t")
    page_text = footer_paragraph.add_run("Page ")
    page_text.font.size = Pt(8.5)
    page_text.font.color.rgb = RGBColor.from_string(GRAY)
    add_field(footer_paragraph, "PAGE")
    of_text = footer_paragraph.add_run(" of ")
    of_text.font.size = Pt(8.5)
    of_text.font.color.rgb = RGBColor.from_string(GRAY)
    add_field(footer_paragraph, "NUMPAGES")
    for run in footer_paragraph.runs:
        run.font.size = Pt(8.5)
        if run.font.color.rgb is None:
            run.font.color.rgb = RGBColor.from_string(GRAY)
    return doc


def title_page(doc):
    for _ in range(3):
        doc.add_paragraph()
    label = doc.add_paragraph()
    run = label.add_run("UNIVERSITY PROJECT REPORT")
    run.font.name = FONT_BODY
    run.font.size = Pt(10)
    run.bold = True
    run.font.color.rgb = RGBColor.from_string(BLUE)
    label.paragraph_format.space_after = Pt(10)

    title = doc.add_paragraph()
    run = title.add_run("WiFiScope")
    run.font.name = FONT_BODY
    run.font.size = Pt(42)
    run.bold = True
    run.font.color.rgb = RGBColor.from_string(NAVY)
    title.paragraph_format.space_after = Pt(2)

    subtitle = doc.add_paragraph()
    run = subtitle.add_run("A low-footprint cross-platform Wi-Fi scanner and passive 802.11 analyzer")
    run.font.name = FONT_BODY
    run.font.size = Pt(16)
    run.font.color.rgb = RGBColor.from_string(SLATE)
    subtitle.paragraph_format.space_after = Pt(16)

    rule = doc.add_paragraph()
    rule.paragraph_format.space_after = Pt(20)
    add_bottom_border(rule, color="2E74B5", size=18)

    for _ in range(4):
        doc.add_paragraph()

    author_label = doc.add_paragraph()
    run = author_label.add_run("Prepared by")
    run.font.size = Pt(9.5)
    run.font.color.rgb = RGBColor.from_string(GRAY)
    author_label.paragraph_format.space_after = Pt(1)
    author = doc.add_paragraph()
    run = author.add_run("Amir")
    run.font.size = Pt(17)
    run.bold = True
    run.font.color.rgb = RGBColor.from_string(NAVY)
    author.paragraph_format.space_after = Pt(6)
    date = doc.add_paragraph()
    run = date.add_run("December 2026")
    run.font.size = Pt(11)
    run.font.color.rgb = RGBColor.from_string(SLATE)
    date.paragraph_format.space_after = Pt(30)

    footer = doc.add_paragraph()
    run = footer.add_run("C++17   |   Windows Native Wifi   |   Linux nl80211   |   206 automated checks")
    run.font.size = Pt(9)
    run.font.color.rgb = RGBColor.from_string(GRAY)

    doc.add_page_break()


def contents_page(doc, pages):
    heading = doc.add_paragraph("Contents", style="Heading 1")
    heading.paragraph_format.space_after = Pt(12)
    for entry in TOC_ENTRIES:
        paragraph = doc.add_paragraph()
        paragraph.paragraph_format.tab_stops.add_tab_stop(Cm(17.0), WD_TAB_ALIGNMENT.RIGHT, WD_TAB_LEADER.DOTS)
        paragraph.paragraph_format.space_after = Pt(7)
        paragraph.paragraph_format.left_indent = Cm(0.0 if not entry[0].isdigit() else 0.0)
        page = pages.get(entry, "")
        run = paragraph.add_run(entry)
        run.font.size = Pt(10.5)
        run.font.color.rgb = RGBColor(0x26, 0x26, 0x26)
        paragraph.add_run("\t")
        if page:
            number = paragraph.add_run(str(page))
            number.font.size = Pt(10.5)
            number.font.color.rgb = RGBColor(0x26, 0x26, 0x26)
    doc.add_page_break()


def abstract(doc):
    doc.add_paragraph("Abstract", style="Heading 1")
    para(
        doc,
        "WiFiScope is a C++17 console application that scans Wi-Fi networks on Windows and Linux, "
        "presents the radio, security and capability fields exposed by the operating system, and decodes "
        "the 802.11 information elements carried in beacons and probe responses. On Windows it uses the "
        "Native Wifi API (`wlanapi`) and merges BSS scan results with connection, interface and OS-reported "
        "security data. On Linux it speaks `nl80211` directly over generic netlink, avoiding `libnl`. A deep "
        "information element decoder covers 25 element types, including RSN/WPA2/WPA3, PMF, WPS, HT, VHT, "
        "HE and 6 GHz operation. An optional passive monitor-mode path turns radiotap and raw 802.11 frames "
        "into the same BSS model and can reveal hidden SSIDs, record probe requests and track client MAC "
        "addresses without injecting frames or attempting decryption.",
    )
    para(
        doc,
        "The implementation emphasises a small footprint and simple deployment: the Windows release is a "
        "single 2.0 MB executable with a statically linked C runtime and no third-party dependencies for "
        "scanning. On the test machine, a Windows 11 24H2 system with a MediaTek Wi-Fi 6 adapter, a full scan "
        "completed in about 2.7 s; the process consumed 0.016 s of CPU time and peaked at 6.69 MB of working "
        "set. A suite of 206 automated checks exercises the parsers, decoders, frame handling and export code. "
        "The Linux sources cross-compile to a static ELF binary with Zig, although the Linux nl80211 scan and "
        "monitor paths could not be exercised on Linux hardware in this environment, and the optional Windows "
        "monitor backend requires Npcap.",
    )
    para(
        doc,
        "The report documents the requirements, design, implementation, verification results, limitations and "
        "ethical boundaries of the project. The complete source, tests, captured console output and build "
        "instructions are included with the submission.",
    )
    doc.add_page_break()


def introduction(doc):
    doc.add_heading("1 Introduction", level=1)
    doc.add_heading("1.1 Context and motivation", level=2)
    para(
        doc,
        "Wi-Fi is the default network edge for laptops, phones and embedded devices, and its operation is "
        "governed by a dense set of IEEE 802.11 management frames. The information needed to understand why "
        "a network behaves the way it does, including its PHY capabilities, channel width, PMF state, WPS "
        "configuration and client load, is advertised in those frames, but the operating system's Wi-Fi UI "
        "shows only a small summary. Tools that expose the details exist, but they typically bring a large "
        "dependency stack, a graphical interface or a packet-capture runtime. The project brief asked for a "
        "Wi-Fi scanner in C or C++ that uses as little CPU and RAM as possible, is easy to run, and shows "
        "everything about nearby Wi-Fi networks. That brief motivated a native console application: it calls "
        "the WLAN interfaces the OS already provides, decodes the returned information elements itself, and "
        "stays out of the way while the OS performs the actual radio scan.",
    )
    doc.add_heading("1.2 Objectives", level=2)
    bullet(doc, "**Scan and list** nearby BSSs on Windows and Linux, with interface selection and connection state.")
    bullet(doc, "**Show everything exposed by the OS**, including PHY, channel, signal, security, driver rate set, profile, age and capability flags.")
    bullet(doc, "**Decode information elements in depth**: RSN/WPA2/WPA3, PMF, WPS, HT, VHT, HE, 6 GHz operation, Country, BSS Load and more.")
    bullet(doc, "**Offer an optional passive monitor mode** that can reveal hidden SSIDs, observe probe requests and track client MAC addresses, without frame injection or decryption.")
    bullet(doc, "**Keep the runtime small and self-contained**: a single Windows executable with no third-party DLLs for scanning, and no `libnl`, `libpcap` or Python runtime on Linux.")
    bullet(doc, "**Make results accessible** through a readable console, JSON and CSV, with robust handling of untrusted input.")
    bullet(doc, "**Verify and document** the core logic with automated tests, live captures, build instructions and this report.")

    doc.add_heading("1.3 Scope and non-goals", level=2)
    para(
        doc,
        "In scope are Windows 10/11 and Linux, active scans, complete detail views, raw information-element "
        "dumps, JSON/CSV export, and passive monitor capture. Out of scope are a graphical interface, frame "
        "injection, WPS PIN testing, key capture or cracking, decryption, PCAP file output, decoding of Wi-Fi 7 "
        "EHT elements, and channel control on Windows beyond what Npcap's `WlanHelper.exe` can do. WiFiScope is "
        "a measurement and education utility, not a penetration-testing framework. The monitor feature is "
        "passive by construction and is documented as such in the help text, README and this report.",
    )
    doc.add_heading("1.4 Deliverables and report structure", level=2)
    para(
        doc,
        "The submission contains the C++17 source and CMake build, a test executable, the README, the "
        "captured console outputs used as evidence, the report figures and this report. Section 2 explains the "
        "necessary Wi-Fi and operating-system background. Section 3 derives the requirements and describes the "
        "architecture. Section 4 covers the implementation of the Windows and Linux providers, the IE decoder, "
        "the monitor pipeline and the user interface. Section 5 presents the test strategy, live results, "
        "performance measurements and testing limitations. Section 6 discusses trade-offs, ethics and future "
        "work, and Section 7 concludes.",
    )


def background(doc):
    doc.add_heading("2 Background", level=1)
    doc.add_heading("2.1 Active scanning and the BSS model", level=2)
    para(
        doc,
        "An infrastructure basic service set (BSS) is identified by its BSSID and advertised through beacons "
        "that an access point transmits periodically. Beacons carry a timestamp, a beacon interval and a "
        "capability field, followed by a sequence of information elements. Clients discover networks by sending "
        "probe requests, to which access points answer with probe responses in a similar format. The channel, "
        "security suites, cipher suites, PMF capabilities, WPS settings, spatial-stream capabilities and channel "
        "width that tools display are therefore not fields in a single structured header; most of them are "
        "encoded as information elements. An active scan asks the OS or driver to perform this exchange and "
        "then returns the cached BSS records. An active scan can also wake a radio that is idle, which is why it "
        "needs privileges on some platforms.",
    )
    para(
        doc,
        "Both target operating systems expose an API that returns a list of BSS entries with an information "
        "element blob. The representations differ, so WiFiScope normalises both into one BSS model. Important "
        "fields include BSSID, SSID, frequency, channel, band, RSSI, beacon interval, TSF, capability bits, "
        "OS-reported PHY and rates, raw IE bytes, and provenance flags that distinguish active-scan data from "
        "monitor-mode observations.",
    )
    doc.add_heading("2.2 Information elements and the security state", level=2)
    para(
        doc,
        "An information element is a type-length-value record: a one-octet element ID, a one-octet length and a "
        "body. Some families continue past one octet: extension elements use ID 255 and a second, one-octet "
        "extension ID, while vendor-specific elements use ID 221 and begin with a three-octet organisationally "
        "unique identifier (OUI) plus a type. The RSN element (ID 48) contains a version, a group data cipher "
        "suite, pairwise cipher suites, AKM suites, RSN capabilities, and optional fields for a PMKID count and "
        "list and for a group management cipher suite. The MFPC and MFPR bits in the RSN capabilities advertise "
        "management-frame protection capable and required. AKM suite values distinguish PSK, SAE (WPA3-Personal), "
        "802.1X (enterprise), OWE, DPP and Suite-B variants; a WPA2/WPA3 transition AP advertises both PSK and "
        "SAE. The group management cipher is normally BIP-CMAC-128 when PMF is used.",
    )
    para(
        doc,
        "WPA (WPA1) is carried in a vendor element with OUI 00:50:F2 and type 1, WMM uses type 2, and WPS uses "
        "type 4. WPS contains TLVs for the version, configuration state, configuration methods, device name, "
        "manufacturer, model, serial number, UUID-E, device type and RF bands. WiFiScope reports these fields as "
        "advertised; it does not test, brute-force or otherwise attack WPS. HT Capabilities and Operation (IDs "
        "45 and 61), VHT Capabilities and Operation (IDs 191 and 192), HE Capabilities and Operation (extension "
        "IDs 35 and 36) and the HE 6 GHz Band Capabilities element (extension ID 59) describe the radio's "
        "supported MCS sets, beamforming features, channel width and, for 6 GHz, centre frequencies. BSS Load "
        "(ID 11) reports station count, channel utilisation and available admission capacity; Country (ID 7) "
        "describes regulatory limits; Extended Capabilities (ID 127), Interworking (ID 107), Roaming Consortium "
        "(ID 111) and Supported Operating Classes (ID 59) add further context.",
    )
    doc.add_heading("2.3 Passive monitor mode", level=2)
    para(
        doc,
        "In monitor mode an adapter delivers raw 802.11 frames rather than filtering only the current "
        "connection. On Linux this requires changing the interface type with `nl80211` and capturing through an "
        "`AF_PACKET` socket. On Windows frames can be captured through Npcap if the adapter and driver support "
        "raw 802.11. A radiotap header may precede each frame and carries metadata such as the channel, signal "
        "strength and FCS presence. Beacons and probe responses update BSS records; probe requests expose client "
        "MAC addresses and the SSIDs they are searching for. A hidden SSID can be learned when a probe "
        "response, association or probe request carries it. Data frames reveal client MAC addresses through the "
        "transmitter/receiver address fields and the ToDS/FromDS flags. Capturing is passive: no frame is "
        "injected, and encrypted payloads are not decrypted.",
    )
    para(
        doc,
        "Monitor mode is inherently partial because one radio cannot listen on every channel at once. Linux "
        "hops channels with a 90 ms dwell time; the Windows backend captures the current monitor channel, and "
        "Npcap's `WlanHelper.exe` can change that channel. Frames may be missed during a hop or during dwell "
        "periods. These limits are documented rather than hidden.",
    )
    doc.add_heading("2.4 Operating-system interfaces", level=2)
    para(
        doc,
        "**Windows.** The Native Wifi API in `wlanapi.dll` provides the handle and interface functions "
        "(`WlanOpenHandle`, `WlanEnumInterfaces`), scan triggering (`WlanScan`), scan-completion notifications "
        "(`WlanRegisterNotification`), result retrieval (`WlanGetNetworkBssList` and "
        "`WlanGetAvailableNetworkList`) and state queries (`WlanQueryInterface`). Starting with Windows 11 "
        "24H2, Microsoft gates WLAN information behind location consent: if the Location service is disabled, "
        "or desktop apps are not allowed to access location, calls such as `WlanScan` and "
        "`WlanGetNetworkBssList` return `ERROR_ACCESS_DENIED`. The `netsh wlan` commands can still expose an "
        "OS-cached view in some configurations, which is why they are used as a clearly labelled fallback. "
        "Monitor mode on Windows is provided by Npcap, which WiFiScope loads dynamically; Npcap's "
        "`WlanHelper.exe` handles channel changes.",
    )
    para(
        doc,
        "**Linux.** The kernel's `nl80211` interface is exposed over generic netlink "
        "(`NETLINK_GENERIC`). A client resolves the `nl80211` family and the `scan` multicast group, sends "
        "commands such as `NL80211_CMD_TRIGGER_SCAN`, `NL80211_CMD_GET_SCAN`, `NL80211_CMD_GET_INTERFACE`, "
        "`NL80211_CMD_SET_INTERFACE` and `NL80211_CMD_SET_WIPHY`, and parses nested attributes. Active scans and "
        "monitor-mode operations require `CAP_NET_ADMIN` (root in practice). The project implements the netlink "
        "protocol directly instead of using `libnl`, which removes a dependency and keeps the build small at "
        "the cost of more protocol code.",
    )


def requirements(doc):
    doc.add_heading("3 Requirements and design", level=1)
    doc.add_heading("3.1 Requirements", level=2)
    caption(doc, "Table 1. Requirements and how they are realised.")
    table(
        doc,
        ["ID", "Requirement", "Realisation"],
        [
            ["F1", "Active scan on Windows and Linux with interface selection.",
             "Windows provider (`WlanScan`); Linux provider (`NL80211_CMD_TRIGGER_SCAN`); `interfaces` and `interface` commands."],
            ["F2", "Show all fields exposed by the OS.",
             "One `BssEntry` model merges OS fields, connection state, profile, driver rate set and provenance; detail view prints them."],
            ["F3", "Decode beacon and probe-response information elements in depth.",
             "25 element types decoded; per-element summaries; raw IE table and `show <n> --raw`."],
            ["F4", "Optional passive monitor mode with hidden-SSID, probe and client detection.",
             "Linux `nl80211` + `AF_PACKET`; Windows Npcap backend; radiotap and 802.11 parser feeds a shared engine."],
            ["F5", "Machine-readable output and raw data.",
             "`--json` (JSON only on stdout), `export .json`, `export .csv`, raw IE hex."],
            ["F6", "Robust against malformed or hostile input.",
             "Bounds-checked parsing; sanitised SSID/WPS text; malformed IEs recorded and tested."],
            ["F7", "Easy to build and run.",
             "CMake build, single static `.exe` on Windows, no third-party libraries for scanning, root-only requirement on Linux."],
            ["N1", "Low CPU and memory use.",
             "Event-driven waits, no background threads or frameworks; measured 0.016 s CPU and 6.69 MB peak working set for a full scan."],
            ["N2", "Portable C++17 with a maintainable structure.",
             "Standard library plus OS APIs; core, platform, monitor and UI layers separated; CMake test target."],
            ["N3", "Safe privileged operation.",
             "Root/privilege hints; interface type and flags restored on exit; passive-only monitor; no key handling."],
            ["N4", "Clear limitations and failure modes.",
             "Actionable errors, honest fallback notes, README, this report."],
        ],
        [1.0, 5.4, 10.6],
    )

    doc.add_heading("3.2 Architecture", level=2)
    para(
        doc,
        "WiFiScope is organised as a static core library plus a platform-specific executable. Every "
        "OS-specific result is converted into the same `BssEntry` structure, so decoding, rendering and export "
        "code are shared by both platforms. Figure 1 shows the layers and the main data flows.",
    )
    figure(doc, FIGURES / "architecture.png", 16.4, "Figure 1. WiFiScope architecture. Both providers return the same BSS model; capture backends feed the same monitor engine.")
    caption(doc, "Table 2. Main modules and responsibilities.")
    table(
        doc,
        ["Module", "Responsibility"],
        [
            ["`core/model.h`", "BSS, information element, security, rate, capability and monitor structures."],
            ["`core/ie_parser.*`", "Sequential IE decoding, RSN/WPA/WPS parsing, security classification, field derivation and summaries."],
            ["`core/frames.*`", "Radiotap header parser; beacon, probe response, probe request and data-frame parsing."],
            ["`core/monitor_engine.*`", "BSS and client aggregation for monitor frames; hidden-SSID reveal and event callbacks."],
            ["`core/json_export.*`", "Full JSON document writer and CSV summary writer."],
            ["`platform/platform.h`, `platform/windows_platform.cpp`", "Provider interface; Windows Native Wifi implementation with netsh fallback."],
            ["`platform/linux_netlink.*`, `platform/linux_platform.cpp`", "Raw generic-netlink nl80211 client and Linux provider wrapper."],
            ["`monitor/monitor_linux.cpp`, `monitor/monitor_windows.cpp`", "Monitor-mode capture backends (AF_PACKET on Linux, optional Npcap on Windows)."],
            ["`app.*`, `ui.*`, `main.cpp`", "Global options, interactive shell, commands, tables, detail view, monitor flow and styling."],
            ["`core/oui_table.cpp`", "Generated 40,465-entry 24-bit OUI vendor lookup table."],
        ],
        [5.5, 11.5],
    )

    doc.add_heading("3.3 Shared BSS model and data flow", level=2)
    para(
        doc,
        "A scan command follows the same conceptual pipeline on both platforms. The provider selection helper "
        "creates the Windows or Linux platform object, lists interfaces, and picks the requested interface, the "
        "currently connected one or the first available one. The scan trigger then asks the OS to perform a "
        "fresh scan. When the results arrive, each BSS's information element blob is decoded, derived fields "
        "such as band, channel, width, centre frequency, hidden-SSID state and PHY are filled, and the list is "
        "sorted by signal strength, SSID and BSSID. The detail view, raw dump, JSON and CSV exports all consume "
        "the same in-memory records.",
    )
    para(
        doc,
        "**Provenance matters.** Each BSS records whether it came from the active scan, from monitor capture or "
        "from both, and whether its PHY came from the OS. The decoder prefers the OS-reported PHY when one is "
        "available and otherwise infers it from the element set (HE, VHT, HT, ERP or legacy rates). Hidden "
        "SSIDs stay hidden until a non-empty SSID is seen; a later probe response can reveal the name and set a "
        "`ssidRevealed` flag. Failed or partial decodes are retained as raw bytes and do not abort the scan.",
    )

    doc.add_heading("3.4 Scan workflow", level=2)
    step(doc, 1, "**Selection.** Parse global options, create the platform, list interfaces and select one. Print an actionable error if no wireless interface exists.")
    step(doc, 2, "**Collect.** Trigger a scan and wait for the OS notification or timeout. On Windows, merge the BSS list, available-network metadata and the current connection. On Linux, dump `NL80211_CMD_GET_SCAN`."
    )
    step(doc, 3, "**Decode.** Walk every information element with bounds checks, fill the decoded model and derive band, channel, width, centre, hidden state and PHY. Record a decode error without discarding the raw IE blob.")
    step(doc, 4, "**Present.** Print the width-aware table; keep the entries for `show`, `export` and later commands. In JSON mode only the JSON document goes to stdout.")
    step(doc, 5, "**Degrade gracefully.** A failed scan trigger or denied API still allows cached or fallback results to be shown, with a clearly worded note.")

    doc.add_heading("3.5 Monitor workflow", level=2)
    step(doc, 1, "**Check.** Verify the platform capability and privileges; explain the missing prerequisite (root, Npcap) before capture starts.")
    step(doc, 2, "**Configure.** Save the interface state, enter monitor type on Linux, choose a fixed channel or build a channel plan, and emit the plan in the banner.")
    step(doc, 3, "**Seed and capture.** Optionally seed the monitor engine with the current active-scan results, then feed each captured radiotap or raw frame into the shared engine.")
    step(doc, 4, "**Aggregate.** Update the BSS map, reveal hidden SSIDs, record probe requests and clients, and print events while the summary counters accumulate.")
    step(doc, 5, "**Restore.** On duration expiry, Ctrl+C or error, restore the interface type and flags on Linux. Windows capture closes the Npcap handle. The monitor engine's data is merged into the BSS records used by the detail view and exports.")

    doc.add_heading("3.6 Low-footprint design choices", level=2)
    bullet(doc, "**No framework or runtime.** The application links only the C++ standard library and, on Windows, `wlanapi.dll` and `advapi32.dll`. The CRT is linked statically (`/MT`) so the release is one `.exe`.")
    bullet(doc, "**No background work while waiting.** Scan waits are event-driven (Windows notification or timed sleep); there are no polling loops, threads or timers when idle.")
    bullet(doc, "**Compact vendor lookup.** A sorted, compile-time array of 40,465 prefixes is searched with binary search instead of loading a database or JSON file at startup.")
    bullet(doc, "**Console-first UI.** No GUI toolkit, browser engine or rendering library; tables and detail views are formatted as text and wrap to the terminal width.")
    bullet(doc, "**Shared core.** Decoding, exports and monitor aggregation exist once, avoiding duplicated and inconsistent behaviour across platforms.")
    bullet(doc, "**Simple deployment.** One executable on Windows; on Linux the binary depends only on libc and the kernel interfaces. The build uses CMake and has no package-manager step.")

    doc.add_heading("3.7 Safety, privacy and robustness by design", level=2)
    bullet(doc, "**Bounds-checked parsing.** Every length is validated before reading; element offsets, IE sizes, radiotap header lengths and frame addresses are checked against the available buffer.")
    bullet(doc, "**Untrusted text is escaped.** SSIDs, WPS strings and any other bytes from the air are escaped for terminal and JSON consumption, so a crafted SSID cannot inject ANSI escape sequences or break the JSON document.")
    bullet(doc, "**No shell command injection.** The only child process on Windows is a fixed `netsh` command line built from static strings. Interface names and export paths are never passed through a shell.")
    bullet(doc, "**Privilege hygiene.** Linux monitor mode is refused without root and restores the original interface type and flags on every exit path. Windows monitor requires Npcap and Administrator rights.")
    bullet(doc, "**Passive-only monitor.** There is no code to inject, replay or craft frames, request keys, crack keys or decrypt payloads. The help text and README state this boundary.")
    bullet(doc, "**Honest fallbacks.** If Windows denies native access, the app explains the Location settings path and labels netsh-derived data as basic OS-cache data without raw IEs.")


def implementation(doc):
    doc.add_heading("4 Implementation", level=1)
    doc.add_heading("4.1 Windows provider", level=2)
    para(
        doc,
        "The Windows provider opens a WLAN client handle, enumerates interfaces with `WlanEnumInterfaces`, and "
        "queries each interface's state, radio state and channel through `WlanQueryInterface`. It also asks "
        "`WlanGetInterfaceCapability` for the supported PHY list and formats the 16-byte interface GUID as text. "
        "For a scan it registers a notification callback with `WlanRegisterNotification`, calls `WlanScan` for "
        "the chosen interface, and waits for a scan-complete event with a 5.5-second ceiling. If the wait times "
        "out or Windows denies the call, the application reports the condition and continues with the results "
        "that are available.",
    )
    para(
        doc,
        "Results come from `WlanGetNetworkBssList` with `dot11_BSS_type_any` and no security filter. Each "
        "`WLAN_BSS_ENTRY` contributes the SSID, BSSID, frequency, RSSI, link quality, beacon interval, TSF, "
        "capability, OS PHY and its `wlanRateSet`. The information element pointer is computed as the entry "
        "start plus `ulIeOffset` and validated against the list's `dwTotalSize` before decoding, which guards "
        "against truncated or inconsistent lists. `WlanGetAvailableNetworkList` supplies additional metadata "
        "for SSIDs that are not present as BSS entries (for example when only the available-network cache is "
        "populated); those entries are marked. A current-connection query is merged so the connected BSS can be "
        "marked and, if it is missing from the BSS list, a connection-only entry is added. The BSS type, profile "
        "name, connectability, OS security state, auth algorithm, cipher algorithm and flags are copied into the "
        "shared model. Every raw IE blob is passed to the same decoder used by Linux.",
    )
    para(
        doc,
        "**Windows 11 24H2 fallback.** If `WlanGetNetworkBssList` fails, the provider runs "
        "`netsh wlan show networks mode=bssid` with `CreateProcessW`, redirected pipes and no shell. Output is "
        "converted from the OEM code page to UTF-8 and parsed for SSID, network type, authentication, "
        "encryption, BSSID, signal, radio type, band, channel, BSS Load, basic rates and other rates. Those "
        "records fill the same model, but width is left unknown because the cache does not expose operation "
        "elements. Connection details are taken from `netsh wlan show interfaces` when the native query is "
        "denied. The parser targets the English labels; unsupported locales fail with a clear note. The "
        "environment variable `WIFISCOPE_FORCE_NETSH=1` forces this path for testing and demos. The fallback is "
        "a deliberate availability compromise: it keeps the tool useful when Windows denies the native API, "
        "while clearly marking the reduced data set.",
    )
    para(
        doc,
        "The Windows monitor backend is optional. It loads `wpcap.dll` at runtime from the Npcap installation "
        "directory, verifies that the loaded library is Npcap, checks the adapter's raw-802.11 support, and "
        "configures monitor mode with `pcap_set_rfmon` and `pcap_activate`. Depending on the adapter and driver "
        "it receives radiotap (DLT 127) or raw 802.11 (DLT 105) frames. A missing Npcap, a non-wireless device "
        "or an unusable adapter produces a specific error rather than a crash; Administrator rights may be "
        "required before capture can start.",
    )

    doc.add_heading("4.2 Linux provider", level=2)
    para(
        doc,
        "The Linux provider is a self-contained nl80211 client. It opens an `AF_NETLINK` socket for "
        "`NETLINK_GENERIC`, resolves the `nl80211` family and the `scan` multicast group, and serialises generic "
        "netlink commands with nested attributes. Interface discovery uses `NL80211_CMD_GET_INTERFACE`; the "
        "provider stores the ifindex, name, MAC address, interface type, operational state and channel. When "
        "constructing the platform, the provider also checks whether the kernel exposes the expected "
        "generic-netlink family and reports a readable error if it does not.",
    )
    para(
        doc,
        "A scan is triggered with `NL80211_CMD_TRIGGER_SCAN` and a wildcard SSID attribute, followed by a "
        "three-second wait for the acknowledgement. `EBUSY` and `EALREADY` are tolerated because they indicate "
        "a scan already in progress. If the client successfully joined the scan multicast group, it waits up to "
        "8 seconds for `NL80211_CMD_NEW_SCAN_RESULTS`; otherwise it sleeps for up to 4.2 seconds and then reads "
        "the cached results. Results are requested with `NL80211_CMD_GET_SCAN` using a dump request. For each "
        "nested `NL80211_ATTR_BSS` attribute the client reads the BSSID, frequency, TSF, beacon interval, "
        "capability, signal strength, status, age, frequency offset, information elements and beacon elements. "
        "The regular information-element attribute is preferred; beacon elements are used if the former is "
        "missing. The element blob is then decoded and derived exactly as on Windows. Permission errors are "
        "translated into a root/CAP_NET_ADMIN hint.",
    )
    para(
        doc,
        "For monitor mode the provider saves the interface type and flags, brings the interface down, sets "
        "`NL80211_IFTYPE_MONITOR` with `NL80211_CMD_SET_INTERFACE`, brings it up, and selects a fixed frequency "
        "or a hopping plan. Channel changes use `NL80211_CMD_SET_WIPHY` with a channel-frequency attribute. "
        "Capture uses a raw `AF_PACKET` socket bound to the interface. An RAII guard restores the original type "
        "and up/down state on every exit path. The monitor loop accepts radiotap or raw 802.11 link types, uses "
        "the radiotap parser when present, and otherwise hands raw frames directly to the 802.11 parser. The "
        "loop calls `poll` with a short timeout so that channel hops and stop checks remain responsive.",
    )

    doc.add_heading("4.3 Information element decoding and derivation", level=2)
    para(
        doc,
        "The decoder is a linear TLV walk with bounds checks at every step. It records each element's ID, "
        "extension ID, length, offset, raw body, human-readable name and summary for the detail table, while "
        "simultaneously filling a typed `DecodedIe` structure. Unknown elements are kept and shown in hex. A "
        "truncated element, an extension element without an extension ID, an oversized SSID or trailing bytes "
        "set a decode error; the caller keeps the raw blob and marks the record as partially decoded. Table 3 "
        "summarises the element coverage.",
    )
    caption(doc, "Table 3. Information element coverage.")
    table(
        doc,
        ["Group", "Elements and decoded data"],
        [
            ["Identity and basic rates", "SSID (0); Supported Rates (1); Extended Supported Rates (50); DS Parameter Set (3); TIM (5); ERP (42); Power Constraint (32)."],
            ["Security", "RSN (48): version, group cipher, pairwise and AKM suites, capabilities, PMF bits, optional PMKID count/list and group management cipher. RSN Extension (244). Vendor WPA (00:50:F2 type 1), WMM (type 2) and WPS (type 4 with version, state, config methods, names, serial, UUID-E, device type and RF bands)."],
            ["Radio capabilities", "HT Capabilities (45) and Operation (61); VHT Capabilities (191) and Operation (192); HE Capabilities (extension 35) and Operation (extension 36), including 6 GHz operation info; HE 6 GHz Band Capabilities (extension 59)."],
            ["Regulatory, load and interworking", "Country (7); BSS Load (11); Supported Operating Classes (59); RM Enabled Capabilities (70); Interworking (107); Roaming Consortium (111); Extended Capabilities (127)."],
            ["Mobility and other", "Mobility Domain (54). All other IDs are retained with raw hex and a generic name or summary."],
            ["Not decoded yet", "EHT Operation/Multi-Link/Capabilities (extension 106/107/108) are recognised by ID and displayed raw."],
        ],
        [4.2, 12.8],
    )
    para(
        doc,
        "**Security classification.** RSN and WPA descriptors share a common parser. The tool counts the "
        "pairwise and AKM suites, recognises PSK, SAE, 802.1X, OWE, DPP and Suite-B 192, and derives a class "
        "such as WPA2-Personal, WPA3-Personal, WPA2/WPA3-Personal or WPA3-Enterprise 192-bit. The summary adds "
        "the cipher list, PMF capable/required and WPS presence. A WPA vendor element is treated separately "
        "from RSN. Some Ralink/MediaTek access points include an optional zero PMKID Count before the group "
        "management cipher even in beacons; the parser accepts both the minimal and PMKID-extended layout.",
    )
    para(
        doc,
        "**Width and PHY derivation.** Width is taken from the HE 6 GHz Operation information when present, "
        "otherwise from VHT Operation, otherwise from HT Operation, otherwise from legacy rate/DS elements. The "
        "centre frequency follows the same precedence, with HT secondary-channel offsets and VHT segments. The "
        "PHY is inferred from the element set (HE, VHT, HT, ERP or rates) unless the OS supplied one. The "
        "`phyFromOs` flag preserves that choice. Band and channel are derived from the frequency; the DS "
        "Parameter Set is used only when the frequency is missing.",
    )
    para(
        doc,
        "**WPS and display strings.** WPS TLVs are length-checked and their text fields are escaped. Strings "
        "such as device name and manufacturer are shown exactly as advertised, with non-printable bytes rendered "
        "as `\\xNN` escapes. The WPS summary includes the version, configuration state, lock state, "
        "configuration methods, device name, vendor, model, serial, UUID-E, device type and RF bands when the "
        "AP provides them.",
    )

    doc.add_heading("4.4 Frame parsing and the monitor engine", level=2)
    para(
        doc,
        "The radiotap parser starts with the version/length header and the present-field bitmap, then walks the "
        "fields using the standard per-field alignment and sizes, skipping fields it does not need. It records "
        "the flags (including FCS at the end and bad-FCS flags), channel frequency, dBm signal and antenna "
        "number, and it remembers the header length so the 802.11 frame can be found at the correct offset. If "
        "the capture contains an FCS it is stripped based on the flags. Malformed or short radiotap headers are "
        "rejected without touching the engine.",
    )
    para(
        doc,
        "The 802.11 parser identifies management and data frames by subtype, copies the three addresses, and "
        "for management frames locates the fixed fields of beacons (subtype 8) and probe responses (subtype 5): "
        "timestamp, beacon interval and capability information, followed by the information elements. Probe "
        "requests (subtype 4) carry their element list immediately after the header. Data frames use the "
        "ToDS/FromDS bits to map the transmitter/receiver to a BSSID and client. Frame lengths, header lengths "
        "and element boundaries are checked before each read.",
    )
    para(
        doc,
        "The monitor engine owns a map from BSSID to `BssEntry` and a summary of frame counters, per-frequency "
        "counts, probe-request clients and probed SSIDs. It can be seeded with active-scan results so passive "
        "observations enrich existing records rather than duplicating them. For a beacon or probe response it "
        "updates the RSSI statistics, beacon interval, TSF, capability, raw element blob and decoded fields. A "
        "non-empty SSID in a later frame reveals a previously hidden BSS and raises an `SSID REVEALED` event; "
        "the first frame of a new BSS simply creates it. Probe requests create or update the prober list and "
        "increment the probed-SSID map. Data frames attach the client MAC to the BSS and count its frames. "
        "Events are emitted through a callback so the UI can print them immediately, while the final summary is "
        "printed at the end of the capture.",
    )

    doc.add_heading("4.5 Console interface, commands and outputs", level=2)
    para(
        doc,
        "The application has a one-shot command interface and an interactive shell. With no arguments it "
        "prints a banner and auto-scans only when stdin is a terminal, so a script that pipes commands does not "
        "trigger an unintended radio scan. Commands include `scan`, `list`, `show`, `interfaces`, `interface`, "
        "`monitor`, `watch`, `export`, `clear`, `help` and `quit`. `show` can print the information-element "
        "table or the full raw blob. `watch` clears the screen and rescans on an interval. The table has three "
        "column sets selected by terminal width; details wrap fields to the available width. ANSI colour is "
        "used when the output is a terminal, with `--no-color`, `--color` and `--ascii` switches for other "
        "environments.",
    )
    para(
        doc,
        "`--json` is designed for pipelines: the JSON document is the only output on stdout and all status "
        "messages move to stderr. Exports are produced by `export <file>` with a `.json` extension for the full "
        "document or `.csv` for the summary. The JSON writer outputs every field of the BSS model, including "
        "raw rate sets, the decoded security and capability groups, each information element with raw hex and "
        "monitor observations. The CSV writer emits one row per BSS for spreadsheets and reports. Ctrl+C is "
        "handled with a console handler on Windows and `sigaction` on Linux for monitor and watch loops; the "
        "Linux monitor guard still restores the interface.",
    )

    doc.add_heading("4.6 Vendor lookup, build and packaging", level=2)
    para(
        doc,
        "Vendor names come from a generated table of 40,465 24-bit OUI prefixes. The table is a sorted array "
        "of prefix/name pairs searched binary-search style at display time; locally administered and multicast "
        "MAC addresses are detected before the lookup. The data is derived from Wireshark's `manuf` file and is "
        "attributed in `NOTICE.md`; no Wireshark code is linked. The table is the largest single source file "
        "(about 1.8 MB) but is still much smaller and faster than parsing a manufacturer database at startup.",
    )
    para(
        doc,
        "The CMake build creates a static `wifiscope_core` library, the platform executable and a test "
        "executable. MSVC builds use `/W4 /utf-8 /permissive-` and the static runtime; GCC/Clang-style builds "
        "use `-Wall -Wextra`. The core has no platform dependencies, which lets the test executable link "
        "without any OS-specific code. The Windows release executable is about 2.0 MB and depends only on "
        "Windows system DLLs. The Linux sources were also cross-compiled with Zig 0.17.1 to "
        "`x86_64-linux-musl`; a matching test executable was cross-compiled but not executed here.",
    )

    doc.add_heading("4.7 Defensive implementation details", level=2)
    para(
        doc,
        "A few small details are worth recording because they affect correctness. The `--json` writer had to "
        "emit one-octet fields as numbers rather than as characters; this was found when PowerShell refused to "
        "parse a document containing a `wps_rf_bands` value of 2 as a raw control byte, and the fix is covered "
        "by a regression check that looks for the numeric field. Interface names and export paths are handled "
        "without shells. The Windows monitor backend loads `wpcap.dll` dynamically and validates its identity "
        "before use. The Linux monitor path uses a guard object for interface restoration and reports failed "
        "restores without hiding the original error. Status messages, errors and scan summaries are all "
        "prefixed and clearly separated from machine-readable output.",
    )


def testing(doc):
    doc.add_heading("5 Testing and results", level=1)
    doc.add_heading("5.1 Automated test suite", level=2)
    para(
        doc,
        "The tests build synthetic information elements and 802.11 frames in code, so they are deterministic "
        "and do not need a wireless adapter. They link only the platform-independent core, which means the same "
        "test executable can be built on Windows and Linux. The suite contains 206 individual checks grouped as "
        "shown in Table 4. The complete run printed:",
    )
    code_block(
        doc,
        "[test] utilities\n"
        "[test] RSN/WPA2+WPA3 transition + PMF\n"
        "[test] full beacon IE decode + derivation\n"
        "[test] malformed input safety\n"
        "[test] radiotap parser\n"
        "[test] 802.11 frame parsing + monitor engine\n"
        "[test] JSON / CSV export\n"
        "ALL TESTS PASSED (206/206 checks)",
        size=8,
    )
    caption(doc, "Table 4. Test groups and the behaviour they cover.")
    table(
        doc,
        ["Test group", "Coverage"],
        [
            ["Utilities", "2.4/5/6 GHz channel and frequency conversion; RSSI/quality mapping; MAC parsing, multicast and locally administered detection; SSID formatting and hidden handling; terminal sanitisation; UTF-8 display width and truncation; argument splitting and numeric parsing; OUI lookup; Windows rate-set normalisation."],
            ["RSN/WPA2+WPA3 transition + PMF", "Cipher and AKM suite names; RSN capabilities; PMF capable/required; group management cipher with an optional zero PMKID Count; security class and summary strings; legacy-privacy and Open classification."],
            ["Full beacon IE decode and derivation", "Synthetic 6 GHz 802.11ax beacon with SSID, rates, DS, HT, HE, 6 GHz operation, RSN (SAE + PMF), WPS, Country and BSS Load elements; band/channel/width/centre/PHY derivation; WPS TLVs; IE names and summaries."],
            ["Malformed input safety", "Truncated SSID; truncated RSN; extension element with zero length; trailing byte after the last element; error setting without crashes."],
            ["Radiotap parser", "Header length and field alignment (including a TSFT field); channel, signal and antenna fields; FCS-at-end and bad-FCS flags; too-short header rejection."],
            ["802.11 frame parsing + monitor engine", "Beacon, hidden-SSID beacon, probe response that reveals the SSID, probe request, data frame and client attachment; event ordering; counters; summary per frequency."],
            ["JSON and CSV export", "JSON escaping and field names; raw IE output; static JSON type checks including the numeric `wps_rf_bands` fix; CSV header and row; malicious SSID escaping."],
        ],
        [4.6, 12.4],
    )
    para(
        doc,
        "The JSON produced by the live tool was additionally parsed with PowerShell's `ConvertFrom-Json`; this "
        "caught the one-octet serialisation bug described in Section 4.7. The same export was checked for raw "
        "information elements, security summaries and monitor fields. No test mocks an OS API: the OS "
        "providers are exercised by live smoke tests instead, while the decoder and engine are tested in "
        "isolation.",
    )

    doc.add_heading("5.2 Live Windows scan", level=2)
    para(
        doc,
        "The live tests ran on Windows 11 24H2 (build 26100.3476) with a MediaTek Wi-Fi 6 MT7902LEN adapter. "
        "The Windows release build was copied to a normal local folder and run from a console. Figure 2 shows "
        "the scan table from a typical run; the connected BSS is marked with a bullet and the table fits the "
        "chosen terminal width. The tool discovered the connected 5 GHz network and two other BSSs, including "
        "an 802.11n network, and reported the expected PHY, security and width fields.",
    )
    figure(doc, FIGURES / "scan.png", 16.4, "Figure 2. Live scan table from the Windows release build (sample data from the test environment).")
    para(
        doc,
        "The `interfaces` command also showed the interface GUID, the connected SSID and BSSID, the negotiated "
        "receive/transmit rates, the signal percentage, the channel and the supported PHY list. The scan banner "
        "identified the interface, and the successful scan reported a completion time of 2.7 to 2.8 s. The "
        "native path was used; no fallback note appeared in this run.",
    )

    doc.add_heading("5.3 Detail view and exports", level=2)
    para(
        doc,
        "Figure 3 shows an excerpt of the detail view for the connected 5 GHz network. The view contains the "
        "identity and radio section, signal, security, capabilities, rates, the 802.11n/ac/ax capability "
        "summaries, BSS Load, Country, additional elements, passive observations when present, and a complete "
        "information-element table.",
    )
    figure(doc, FIGURES / "detail.png", 15.2, "Figure 3. Detail view excerpt for the connected network: identity, radio, signal and security information.")
    para(
        doc,
        "The captured data illustrates the depth of the decoder. The 5 GHz BSS reported 80 MHz width, centre "
        "5210 MHz, 802.11ax, a 100 TU beacon interval and a 5 GHz channel 36 primary channel. Its RSN element "
        "advertised both PSK and SAE (WPA2/WPA3 transition) with CCMP-128, PMF capable but not required, and a "
        "BIP-CMAC-128 group management cipher after a zero PMKID count. The WPS vendor element exposed the "
        "device name, manufacturer, model, serial, UUID-E, configuration methods and RF bands. The BSS Load "
        "element showed the station count, channel utilisation and admission capacity; the Country element "
        "identified the regulatory domain. HT, VHT and HE capabilities were decoded and summarised alongside "
        "the OS driver rate set. The same record was exported as JSON and CSV; the JSON file for the session is "
        "`docs/captures/survey.json` and parses cleanly.",
    )
    para(
        doc,
        "A shortened JSON excerpt shows the structure (the full document is generated field by field in "
        "`src/core/json_export.cpp`):",
    )
    code_block(
        doc,
        '{\n'
        '  "ssid": "HN-5G",\n'
        '  "bssid": "D4:01:68:00:00:A8",\n'
        '  "phy": "802.11ax",\n'
        '  "width_mhz": 80,\n'
        '  "center_freq_mhz": 5210,\n'
        '  "security": {\n'
        '    "class": "WPA2/WPA3-Personal",\n'
        '    "pmf_capable": true,\n'
        '    "akm_suites": [ {"name": "PSK"}, {"name": "SAE"} ]\n'
        '  },\n'
        '  "information_elements": [\n'
        '    { "id": 48, "name": "RSN", "length": 30, "hex": "0100000fac04..." }\n'
        '  ]\n'
        '}',
        size=8,
    )

    doc.add_heading("5.4 Windows Location service and the netsh fallback", level=2)
    para(
        doc,
        "On Windows 11 24H2 the WLAN APIs are gated by location consent. When the Location service or the "
        "desktop-app permissions are unavailable, `WlanScan` and `WlanGetNetworkBssList` return "
        "`ERROR_ACCESS_DENIED`. The application prints the settings path and falls back to the netsh path "
        "described in Section 4.1. The fallback was exercised with `WIFISCOPE_FORCE_NETSH=1`; the output "
        "demonstrates the trade-off: networks are still listed with SSID, BSSID, signal, band, channel, PHY, "
        "auth/cipher and BSS Load, but the width column is empty and PMF/WPS/HT/VHT/HE details are unavailable "
        "because the cache has no raw elements.",
    )
    fallback_lines = (CAPTURES / "scan-netsh-fallback.txt").read_text(encoding="utf-8").splitlines()
    code_block(doc, "\n".join(line.rstrip() for line in fallback_lines[:10]), size=6.9)
    para(
        doc,
        "The fallback's security label is based on the OS cache (for example, the cache reports the transition "
        "AP as WPA3-Personal, while the RSN element reveals both PSK and SAE). This is an honest difference in "
        "data source, not a decoder inconsistency. The netsh parser targets English output; other locales "
        "should use the native path. The native path was used for all full-detail results in this report.",
    )

    doc.add_heading("5.5 Footprint and performance", level=2)
    para(
        doc,
        "The release executable was measured with PowerShell's process APIs while running a scan. The "
        "measurements are shown in Table 5. The scan wall time is dominated by the operating system's scan "
        "interval, not by the application: the process consumed only 0.016 s of CPU time across the whole run "
        "and spent the rest of the time waiting for the scan-complete notification.",
    )
    caption(doc, "Table 5. Measured footprint and scan performance on the test machine.")
    table(
        doc,
        ["Metric", "Value"],
        [
            ["Windows release executable", "2,079,744 bytes (about 2.0 MB)"],
            ["Peak working set during scan", "6.69 MB"],
            ["Process CPU time for a full scan", "0.016 s (user 0.000 s + kernel 0.016 s)"],
            ["Scan wall time", "about 2.7 to 2.8 s (OS scan wait dominates)"],
            ["Automated checks", "206 of 206 passing"],
            ["OUI vendor prefixes embedded", "40,465"],
            ["Hand-written C++ (excluding generated OUI table)", "about 7,900 lines, plus 694 lines of tests"],
        ],
        [6.2, 10.8],
    )
    para(
        doc,
        "The measured memory footprint is consistent with the design: the process holds a few BSS records and "
        "some decoded elements, while the vendor table is a read-only section of the image. No database or "
        "configuration file is loaded. The live measurements are single-run observations on one system, so they "
        "should be treated as indicative rather than a rigorous benchmark; a more controlled evaluation with "
        "multiple adapters and scan sizes is listed under future work.",
    )

    doc.add_heading("5.6 Linux cross-build verification", level=2)
    para(
        doc,
        "No Linux machine was available for runtime tests, so the Linux sources were cross-compiled with Zig "
        "0.17.1 for `x86_64-linux-musl` using the bundled C++ compiler and libc. Compiling the core, platform, "
        "monitor, UI and entry point produced an ELF executable (magic `7F 45 4C 46`) with `-Wall -Wextra` and "
        "no warnings after the fixes described below. The test executable was also cross-compiled. This "
        "verifies that the Linux code is syntactically complete and links against a standard libc, but it does "
        "not prove runtime behaviour on a particular kernel, driver or adapter. Live nl80211 scans and monitor "
        "mode therefore remain the main untested risk in the project.",
    )
    para(
        doc,
        "Cross-compiling found two real Linux-only defects. The first was arithmetic on a `void *` when "
        "converting generic-netlink attribute pointers in the receive path; the code now casts to `uint8_t *`. "
        "The second was an include conflict between UAPI `<linux/if.h>` / `<netpacket/packet.h>` and libc "
        "`<net/if.h>` on musl and glibc; `monitor_linux.cpp` now uses the libc interfaces and defines the small "
        "set of ARPHRD and Ethernet protocol constants locally. Both fixes keep the Linux build clean.",
    )

    doc.add_heading("5.7 Monitor availability", level=2)
    para(
        doc,
        "Windows monitor mode could not be exercised because Npcap was not installed on the test machine. The "
        "application handles this gracefully and prints:",
    )
    code_block(
        doc,
        "Monitor mode unavailable: Npcap is not installed (wpcap.dll was not found). Install Npcap with \"Support raw 802.11 traffic (and monitor mode) for wireless adapters\" enabled.",
        size=8,
    )
    para(
        doc,
        "The Linux monitor path and the Windows Npcap path share the same radiotap and frame parsers that are "
        "covered by the unit tests, but the capture backends themselves were not run end to end. The monitor "
        "engine's hidden-SSID, probe-request and client behaviours were verified with synthetic frames in the "
        "test suite.",
    )

    doc.add_heading("5.8 Defects found and corrected", level=2)
    bullet(doc, "**RSN group management cipher offset.** An access point included an optional zero PMKID Count before the group management cipher in its RSN element, causing the parser to report an unknown cipher. The parser now handles the PMKID count/list fields and a regression test covers it.")
    bullet(doc, "**JSON one-octet fields.** `wps_rf_bands` was streamed as a character, producing an invalid control byte in JSON. Fields are now cast to integers and the test asserts the numeric form; the live document parses with `ConvertFrom-Json`.")
    bullet(doc, "**Windows rate-set decoding.** The display initially treated every rate-set value as a half-Mbps value without masking the basic-rate flag, producing impossible rates. The rate-set normaliser handles the documented and an alternate driver encoding, with tests for both.")
    bullet(doc, "**False hidden-SSID reveal.** The first beacon of a new BSS with a visible SSID was briefly treated as a reveal event. Reveal logic now requires a prior beacon/probe-response for the BSS, so the first frame only creates the record.")
    bullet(doc, "**Windows 11 24H2 access.** Native scan APIs returned `ERROR_ACCESS_DENIED` when Location was unavailable. The netsh fallback was added so the tool remains useful, with an explicit note about the reduced data set.")
    bullet(doc, "**Linux build issues.** The void-pointer arithmetic and header conflicts above were fixed after the cross-compile check.")

    doc.add_heading("5.9 Threats to validity", level=2)
    para(
        doc,
        "The results come from one Windows machine, one adapter and a small, changing set of nearby networks. "
        "Signal values, channel widths and the number of visible BSSs depend on the environment and on driver "
        "behaviour; the captured outputs should be read as examples, not as a controlled experiment. The unit "
        "tests use synthetic data and cannot cover every malformed frame, every vendor-specific element or "
        "every driver quirk. The Linux scan and monitor paths and the Windows Npcap backend were built but not "
        "run on hardware in this environment. The netsh fallback is English-specific and reflects the WLAN "
        "service cache, which may lag behind a fresh scan. Finally, the sample outputs contain real SSIDs, "
        "BSSIDs and vendor names from the author's test environment; they are included only as verification "
        "evidence.",
    )


def discussion(doc):
    doc.add_heading("6 Discussion", level=1)
    doc.add_heading("6.1 Design trade-offs", level=2)
    para(
        doc,
        "The central trade-off was between using the operating system's native WLAN interfaces and building "
        "one portable capture and control layer. Native interfaces give the deepest data and the smallest "
        "footprint, but they differ substantially between Windows and Linux and are subject to OS policy; the "
        "Windows 11 location restriction is a clear example. The project keeps platform code isolated behind "
        "one interface and normalises everything into a single BSS model. That made the decoder, exports and "
        "monitor engine testable without an adapter and kept the risk of platform-specific behaviour local. "
        "The cost is two provider implementations to maintain and a fallback path whose data quality is "
        "deliberately lower.",
    )
    para(
        doc,
        "Avoiding libnl was another deliberate trade-off. It removes a dependency that would otherwise need to "
        "be installed or vendored, and it makes the Linux provider self-contained, but it required roughly "
        "700 lines of netlink encoding, attribute parsing and family resolution code. The implementation uses "
        "only the UAPI headers and the standard library, which is consistent with the brief's emphasis on easy "
        "running and low resource use. The static MSVC runtime and the embedded 40,465-entry vendor table "
        "increase the executable to about 2.0 MB compared with a dynamically linked or lookup-free build, but "
        "they make the deliverable a single file that starts without setup.",
    )
    para(
        doc,
        "Monitor mode is intentionally optional and passive. Making it optional keeps the default scanning "
        "experience free of elevated privileges and extra drivers. Making it passive bounds the feature's "
        "purpose to observation and education, and avoids turning a network-survey project into an attack "
        "framework. The unavoidable limits, one radio and channel hopping, are reported in the banner and the "
        "documentation instead of being hidden.",
    )
    doc.add_heading("6.2 Ethical and privacy considerations", level=2)
    para(
        doc,
        "Wi-Fi measurements involve data that can identify people and places. BSSIDs can be associated with a "
        "location, and probe requests can reveal a client's device and, in some cases, the networks it has "
        "joined. The tool never asks for credentials and never decrypts traffic, but its exports can still "
        "contain personal data. The README and this report therefore recommend using the tool only on "
        "authorized networks, sharing aggregated or redacted results, and treating capture files and JSON "
        "exports as sensitive. Monitoring one's own laboratory or a network for which permission has been "
        "granted is the intended use.",
    )
    para(
        doc,
        "The tool also deliberately does not test WPS PINs, capture handshakes, inject deauthentication frames "
        "or attempt key recovery. Those activities raise legal and ethical issues and fall outside the brief. "
        "The passive monitor features that are present, hidden-SSID discovery, probe-request observation and "
        "client tracking, are standard capabilities of wireless survey tools and are documented as such.",
    )
    doc.add_heading("6.3 Future work", level=2)
    bullet(doc, "Decode Wi-Fi 7 EHT Capabilities, Operation and Multi-Link elements; today they are shown raw.")
    bullet(doc, "Validate and exercise the Linux scan and monitor paths on several adapters, kernels and distributions, and add automated platform integration tests.")
    bullet(doc, "Run Windows monitor captures with Npcap on multiple adapters and report the supported data link types and channel-control workflow.")
    bullet(doc, "Add optional PCAP/PCAPNG export for monitor captures, while keeping the default export privacy-conscious.")
    bullet(doc, "Extend the netsh fallback parser to localized outputs or prefer a native API when available.")
    bullet(doc, "Add retry/back-off and user-facing progress for scans that are denied or time out, and track signal history over time.")
    bullet(doc, "Measure multi-adapter and large-environment performance, and evaluate alternative vendor-data sources with clearer licensing.")


def conclusion(doc):
    doc.add_heading("7 Conclusion", level=1)
    para(
        doc,
        "WiFiScope meets the brief: it is a compact C++17 Wi-Fi scanner that runs as a console application on "
        "Windows and Linux, uses native operating-system interfaces to show detailed radio and security "
        "information, and decodes the underlying 802.11 information elements itself. It adds an optional "
        "passive monitor mode for hidden-SSID, probe-request and client observation without any frame injection "
        "or decryption. The Windows build is a single 2.0 MB executable; in the measured run a complete scan "
        "used 0.016 s of CPU time and peaked at 6.69 MB of working set. The 206 automated checks, live Windows "
        "captures (including the forced netsh fallback) and Linux cross-compilation provide evidence that the "
        "implementation is functional and robust within its tested scope.",
    )
    para(
        doc,
        "The main limitations are also clear. The Linux runtime paths and the Windows Npcap monitor backend "
        "were not exercised on hardware in this environment. EHT elements are not decoded. The Windows 11 24H2 "
        "Location requirement can reduce the result set to netsh-level data, and the fallback is English-only. "
        "These are documented rather than concealed, and they define a practical next set of improvements. "
        "Overall, the project demonstrates how much wireless detail can be obtained with native operating-system "
        "APIs, careful binary parsing and a small amount of well-structured C++, while keeping resource use and "
        "operational risk low.",
    )


def references(doc):
    doc.add_page_break()
    doc.add_heading("References", level=1)
    refs = [
        "Microsoft Learn. \"WlanGetNetworkBssList function (wlanapi.h).\" https://learn.microsoft.com/windows/win32/api/wlanapi/nf-wlanapi-wlangetnetworkbsslist (accessed December 2026).",
        "Microsoft Learn. \"WLAN_BSS_ENTRY structure (wlanapi.h).\" https://learn.microsoft.com/windows/win32/api/wlanapi/ns-wlanapi-wlan_bss_entry (accessed December 2026).",
        "Microsoft Learn. \"Changes to API behavior for Wi-Fi access and location.\" https://learn.microsoft.com/windows/win32/nativewifi/wi-fi-access-location-changes (accessed December 2026).",
        "Microsoft Learn. \"WLAN_RATE_SET structure (wlanapi.h).\" https://learn.microsoft.com/windows/win32/api/wlanapi/ns-wlanapi-wlan_rate_set (accessed December 2026).",
        "IEEE. IEEE Standard for Information Technology, Telecommunications and Information Exchange between Systems, Local and Metropolitan Area Networks, Specific Requirements, Part 11: Wireless LAN MAC and PHY Specifications, IEEE Std 802.11-2020.",
        "Linux kernel. UAPI header `linux/nl80211.h`. https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/include/uapi/linux/nl80211.h (accessed December 2026).",
        "hostap project. `src/common/ieee802_11_defs.h`. https://w1.fi/cgit/hostap/plain/src/common/ieee802_11_defs.h (accessed December 2026).",
        "Wireshark Foundation. `manuf` manufacturer database. https://www.wireshark.org/download/automated/data/manuf.gz (accessed December 2026). The generated table is attributed in NOTICE.md.",
        "Radiotap project. Radiotap documentation. https://www.radiotap.org/ (accessed December 2026).",
        "Nmap Project. Npcap Users' Guide. https://npcap.com/guide/npcap-users-guide.html (accessed December 2026).",
        "Zig Software Foundation. Zig 0.17.1 download and documentation. https://ziglang.org/download/ (accessed December 2026).",
        "Wi-Fi Alliance. WPA3 Specification (WPA3-Personal and WPA3-Enterprise), 2019 onwards. Referenced for the SAE and PMF terminology used in the decoded output.",
        "Wireshark Foundation. Wireshark license information (GPL-2.0-or-later). https://www.wireshark.org/ (accessed December 2026).",
    ]
    for i, ref in enumerate(refs, 1):
        paragraph = doc.add_paragraph()
        paragraph.paragraph_format.left_indent = Cm(0.75)
        paragraph.paragraph_format.first_line_indent = Cm(-0.75)
        paragraph.paragraph_format.space_after = Pt(4)
        add_markup(paragraph, f"[{i}]  {ref}")


def appendix_a(doc):
    doc.add_page_break()
    doc.add_heading("Appendix A: Build and run", level=1)
    para(doc, "Windows (x64, Visual Studio 2022 Build Tools or full Visual Studio):")
    code_block(
        doc,
        "cmake -S . -B build -G \"Visual Studio 17 2022\" -A x64\n"
        "cmake --build build --config Release\n"
        "build\\Release\\wifiscope_tests.exe\n"
        "build\\Release\\wifiscope.exe scan\n"
        "build\\Release\\wifiscope.exe --json scan > survey.json",
        size=8,
    )
    para(doc, "Linux (run scans and monitor mode with the required privileges):")
    code_block(
        doc,
        "cmake -S . -B build -DCMAKE_BUILD_TYPE=Release\n"
        "cmake --build build -j\n"
        "ctest --test-dir build --output-on-failure\n"
        "sudo ./build/wifiscope scan\n"
        "sudo ./build/wifiscope monitor --time 60 --hop",
        size=8,
    )
    para(
        doc,
        "The Linux source set was also cross-compiled from Windows with Zig 0.17.1 for `x86_64-linux-musl`; "
        "see the README for the explicit file list. Windows monitor capture additionally needs Npcap with raw "
        "802.11 support and Administrator rights. To force the Windows netsh fallback for a demonstration, set "
        "`WIFISCOPE_FORCE_NETSH=1` before running the scanner. The captured command transcripts, JSON/CSV "
        "exports and test output are in `docs/captures/`.",
    )


def appendix_b(doc):
    doc.add_page_break()
    doc.add_heading("Appendix B: Command reference", level=1)
    caption(doc, "Table 6. Command reference.")
    table(
        doc,
        ["Command", "Purpose"],
        [
            ["`scan`", "Trigger a fresh scan and print the network table."],
            ["`list`", "Reprint the current session results without scanning."],
            ["`show <n> [--raw]`", "Full details for network n; --raw also dumps the complete IE blob in hex."],
            ["`interfaces`", "List wireless interfaces, their state, GUID and connection details."],
            ["`interface <n|name>`", "Select the interface used by later commands."],
            ["`monitor [options]`", "Passive monitor-mode capture. Options: --time, --channel, --freq, --hop, --band, --device."],
            ["`watch [seconds]`", "Clear the screen and rescan in a loop (default 5 s)."],
            ["`export <file>`", "Write .json (everything) or .csv (summary)."],
            ["`clear`, `help`, `quit`, `exit`", "Shell utilities."],
        ],
        [5.0, 12.0],
    )
    para(
        doc,
        "Global options: `-i/--interface`, `--json` (status messages to stderr), `--no-color`, `--color`, "
        "`--ascii`, `-h/--help`, `-v/--version`. In the interactive shell, stdin is auto-scanned only when it is "
        "a terminal, so piped command lists do not start a scan unexpectedly.",
    )


def appendix_c(doc):
    doc.add_page_break()
    doc.add_heading("Appendix C: Captured output", level=1)
    para(
        doc,
        "The following excerpt is the information-element table from a live raw capture of a 2.4 GHz BSS (the "
        "raw blob itself is omitted here for space). It shows the per-element name, length, summary and hex "
        "bytes that the detail view prints.",
    )
    raw_lines = (CAPTURES / "show-raw.txt").read_text(encoding="utf-8").splitlines()
    header_index = next((i for i, line in enumerate(raw_lines) if "ID  Ext" in line), 118)
    raw_excerpt = "\n".join(line.rstrip() for line in raw_lines[header_index:header_index + 28])
    code_block(doc, raw_excerpt, size=6.9)
    para(
        doc,
        "The full transcripts and exports used for the figures and measurements are stored with the submission "
        "under `docs/captures/`: `scan.txt`, `console-detail.txt`, `show-raw.txt`, `survey.json`, "
        "`survey-export.json`, `survey-export.csv`, `scan-netsh-fallback.txt`, `interfaces.txt`, `help.txt`, "
        "`tests.txt` and `monitor-unavailable.txt`. For publication, the real BSSIDs, SSIDs and adapter GUID in "
        "these captures were replaced with placeholder values of the same length (the vendor OUI prefix of each "
        "MAC address is kept), so byte offsets and IE lengths in the raw dumps are unchanged.",
    )


def appendix_d(doc):
    doc.add_page_break()
    doc.add_heading("Appendix D: Project layout", level=1)
    code_block(
        doc,
        "wifiscope/\n"
        "  CMakeLists.txt\n"
        "  README.md\n"
        "  NOTICE.md\n"
        "  src/\n"
        "    main.cpp, app.h/.cpp, ui.h/.cpp\n"
        "    core/   util, model, ie_parser, frames, monitor_engine, json_export, oui_table\n"
        "    platform/ platform.h, platform_common, windows_platform, linux_netlink, linux_platform\n"
        "    monitor/ monitor.h, monitor_linux.cpp, monitor_windows.cpp\n"
        "  tests/\n"
        "    test_core.cpp\n"
        "  docs/\n"
        "    report-masked.docx, report-masked.pdf, make_report_assets.py, build_report.py\n"
        "    figures/ architecture.png, scan.png, detail.png\n"
        "    captures/ real console output, JSON and CSV exports",
        size=7.6,
    )
    para(
        doc,
        "The generated OUI table is a single large source file derived from Wireshark's manuf data and "
        "attributed in NOTICE.md. Build directories are excluded from the submitted source tree.",
    )


def main():
    pages = {}
    if TOC_PAGES.exists():
        try:
            pages = json.loads(TOC_PAGES.read_text(encoding="utf-8"))
        except Exception:
            pages = {}
    doc = setup_document()
    title_page(doc)
    contents_page(doc, pages)
    abstract(doc)
    introduction(doc)
    background(doc)
    requirements(doc)
    implementation(doc)
    testing(doc)
    discussion(doc)
    conclusion(doc)
    references(doc)
    appendix_a(doc)
    appendix_b(doc)
    appendix_c(doc)
    appendix_d(doc)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    doc.save(OUT)
    print(f"wrote {OUT} ({OUT.stat().st_size} bytes, {len(pages)} toc entries)")


if __name__ == "__main__":
    main()
