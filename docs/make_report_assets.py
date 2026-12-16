"""Render report figures from the real console captures (Pillow only)."""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

BASE = Path(__file__).resolve().parent.parent
CAPTURES = BASE / "docs" / "captures"
FIGURES = BASE / "docs" / "figures"
FIGURES.mkdir(parents=True, exist_ok=True)

FONT_DIR = Path(r"C:\Windows\Fonts")
SEGOE = str(FONT_DIR / "segoeui.ttf")
SEGOE_BOLD = str(FONT_DIR / "segoeuib.ttf")
SEGOE_SEMI = str(FONT_DIR / "seguisb.ttf")
CONSOLAS = str(FONT_DIR / "consola.ttf")
CONSOLAS_BOLD = str(FONT_DIR / "consolab.ttf")

INK = (15, 23, 42)
MUTED = (71, 85, 105)
WHITE = (255, 255, 255)
BG = (248, 250, 252)


def rounded(draw, box, radius, fill, outline, width=2):
    draw.rounded_rectangle(box, radius=radius, fill=fill, outline=outline, width=width)


def wrap_text(draw, text, font, max_width):
    words = text.split()
    lines, current = [], ""
    for word in words:
        trial = word if not current else current + " " + word
        if draw.textlength(trial, font=font) <= max_width:
            current = trial
        else:
            if current:
                lines.append(current)
            current = word
    if current:
        lines.append(current)
    return lines


def draw_bullets(draw, items, font, x, y, max_width, line_height, color=INK, bullet_color=(37, 99, 235)):
    for item in items:
        lines = wrap_text(draw, item, font, max_width - 26)
        draw.ellipse((x, y + 9, x + 7, y + 16), fill=bullet_color)
        for i, line in enumerate(lines):
            draw.text((x + 20, y + i * line_height), line, font=font, fill=color)
        y += line_height * len(lines) + 6
    return y


def arrow(draw, start, end, color=(100, 116, 139), width=4, head=13):
    draw.line([start, end], fill=color, width=width)
    (x1, y1), (x2, y2) = start, end
    if x1 == x2:
        direction = 1 if y2 > y1 else -1
        pts = [(x2, y2), (x2 - head // 2, y2 - direction * head), (x2 + head // 2, y2 - direction * head)]
    else:
        direction = 1 if x2 > x1 else -1
        pts = [(x2, y2), (x2 - direction * head, y2 - head // 2), (x2 - direction * head, y2 + head // 2)]
    draw.polygon(pts, fill=color)


def build_architecture():
    width, height = 1560, 985
    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)

    title = ImageFont.truetype(SEGOE_BOLD, 46)
    subtitle = ImageFont.truetype(SEGOE, 21)
    layer = ImageFont.truetype(SEGOE_BOLD, 17)
    box_title = ImageFont.truetype(SEGOE_SEMI, 25)
    body = ImageFont.truetype(SEGOE, 21)

    d.text((60, 32), "WiFiScope architecture", font=title, fill=INK)
    d.text((62, 90), "C++17 console application  ·  Windows and Linux  ·  no runtime libraries needed for scanning",
           font=subtitle, fill=MUTED)

    left = 250
    box_w = 1240

    # UI layer
    d.text((52, 174), "UI", font=layer, fill=(37, 99, 235))
    rounded(d, (left, 138, left + box_w, 252), 18, (239, 246, 255), (147, 197, 253))
    d.rectangle((left, 138, left + 8, 252), fill=(37, 99, 235))
    d.text((left + 28, 152), "commands, tables, detail view, exports", font=box_title, fill=INK)
    draw_bullets(d, ["REPL and one-shot commands: scan, list, show, interfaces, monitor, watch, export",
                     "Width-aware scan table, wrapped detail view, raw IE dump, JSON and CSV output"],
                 body, left + 28, 192, box_w - 48, 25)

    # Core layer
    d.text((52, 350), "CORE", font=layer, fill=(13, 148, 136))
    rounded(d, (left, 296, left + box_w, 446), 18, (240, 253, 250), (94, 234, 212))
    d.rectangle((left, 296, left + 8, 446), fill=(13, 148, 136))
    d.text((left + 28, 310), "platform-independent BSS model and decoders (wifiscope_core)", font=box_title, fill=INK)
    draw_bullets(d, ["BSS model, security classification, PHY/width derivation and OUI lookup (40,465 prefixes)",
                     "IE decoder (25 element types), radiotap parser, beacon/probe/data frame parsing",
                     "Passive aggregation: hidden-SSID reveal, probe requests, client tracking, events"],
                 body, left + 28, 350, box_w - 48, 24)

    # Provider layer
    d.text((52, 555), "PLATFORM", font=layer, fill=(180, 83, 9))
    win_box = (left, 494, left + 604, 660)
    linux_box = (left + 636, 494, left + box_w, 660)
    rounded(d, win_box, 18, WHITE, (203, 213, 225))
    d.rectangle((left, 494, left + 8, 660), fill=(245, 158, 11))
    rounded(d, linux_box, 18, WHITE, (203, 213, 225))
    d.rectangle((linux_box[0], 494, linux_box[0] + 8, 660), fill=(139, 92, 246))

    d.text((left + 28, 508), "Windows provider: Native Wifi (wlanapi.dll)", font=box_title, fill=INK)
    draw_bullets(d, ["WlanScan, WlanGetNetworkBssList, available networks",
                     "IE blobs + OS fields (PHY, channel, rates, connection)",
                     "netsh fallback if Location access is denied"],
                 body, left + 28, 548, 548, 24, bullet_color=(245, 158, 11))

    d.text((linux_box[0] + 28, 508), "Linux provider: raw generic netlink (nl80211)", font=box_title, fill=INK)
    draw_bullets(d, ["NETLINK_GENERIC / nl80211: scan + BSS dump",
                     "full IE blob, interface state, channel control",
                     "monitor via nl80211 + AF_PACKET; no libnl"],
                 body, linux_box[0] + 28, 548, 548, 24, bullet_color=(139, 92, 246))

    # Monitor pipeline
    d.text((52, 770), "MONITOR", font=layer, fill=(124, 58, 237))
    mon_box = (left, 712, left + box_w, 872)
    rounded(d, mon_box, 18, (245, 243, 255), (196, 181, 253))
    d.rectangle((left, 712, left + 8, 872), fill=(124, 58, 237))
    d.text((left + 28, 726), "passive monitor-mode pipeline (opt-in; never injects or decrypts)",
           font=box_title, fill=INK)
    draw_bullets(d, ["Windows: optional Npcap, wpcap.dll loaded dynamically, fixed channel via WlanHelper.exe",
                     "Linux: monitor interface and channel plan, restores the interface on every exit path",
                     "Radiotap and 802.11 frames: beacons, probe responses/requests, data, hidden SSID and clients"],
                 body, left + 28, 766, box_w - 48, 24, bullet_color=(124, 58, 237))

    # Connectors through the gaps between layers, double headed.
    gap_color = (148, 163, 184)
    center = left + box_w // 2
    arrow(d, (center, 256), (center, 292), gap_color)
    arrow(d, (center, 292), (center, 256), gap_color)
    d.text((center + 14, 260), "commands · results", font=subtitle, fill=MUTED)

    for x in (left + 300, left + 900):
        arrow(d, (x, 450), (x, 490), gap_color)
        arrow(d, (x, 490), (x, 450), gap_color)
    d.text((left + 318, 454), "scan / query", font=subtitle, fill=MUTED)
    d.text((left + 918, 454), "BSS + raw IEs", font=subtitle, fill=MUTED)

    # Frames from the monitor backends into the shared BSS model (through the provider gap).
    arrow(d, (center, 712), (center, 450), gap_color)
    d.text((center + 14, 682), "frames feed the BSS model", font=subtitle, fill=MUTED)

    d.text((56, 922),
           "All providers return the same BSS model; decoding, export and monitor aggregation are shared by both platforms.",
           font=subtitle, fill=MUTED)

    img.save(FIGURES / "architecture.png")


def render_terminal(lines, title, out_path, font_size=20, crop_width=None):
    font = ImageFont.truetype(CONSOLAS, font_size)
    title_font = ImageFont.truetype(SEGOE, 17)
    line_h = int(font_size * 1.42)
    measure = Image.new("RGB", (10, 10))
    md = ImageDraw.Draw(measure)
    char_w = md.textlength("M", font=font)
    max_cols = max((len(line) for line in lines), default=40)
    if crop_width:
        max_cols = min(max_cols, crop_width)
        lines = [line[:max_cols] for line in lines]
    pad_x, pad_top, pad_bottom = 26, 20, 22
    title_h = 42
    width = int(char_w * max_cols) + pad_x * 2 + 4
    width = max(width, 760)
    height = title_h + pad_top + len(lines) * line_h + pad_bottom
    img = Image.new("RGB", (width, height), (12, 12, 12))
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, width, title_h), fill=(31, 31, 31))
    for i, color in enumerate([(248, 113, 113), (251, 191, 36), (74, 222, 128)]):
        d.ellipse((18 + i * 22, 14, 30 + i * 22, 26), fill=color)
    d.text((96, 11), title, font=title_font, fill=(156, 163, 175))

    y = title_h + pad_top
    for line in lines:
        color = (229, 231, 235)
        if "●" in line:
            color = (134, 239, 172)
        elif line.startswith(("─", "┌", "│", "└")):
            color = (148, 163, 184)
        elif line and line[0].isupper() and "─" in line:
            color = (147, 197, 253)
        elif "SIGNAL" in line and "BSSID" in line:
            color = (147, 197, 253)
        d.text((pad_x, y), line, font=font, fill=color)
        y += line_h
    img.save(out_path)


def build_terminals():
    scan = (CAPTURES / "scan.txt").read_text(encoding="utf-8").splitlines()
    if scan and not scan[0].strip():
        scan = scan[1:]
    render_terminal(["$ wifiscope scan --no-color"] + scan, "wifiscope.exe scan --no-color",
                    FIGURES / "scan.png", font_size=20)

    detail = (CAPTURES / "console-detail.txt").read_text(encoding="utf-8").splitlines()
    # Header + identity/radio/signal/security section (lines 20..54 in the captured transcript).
    excerpt = detail[20:54]
    render_terminal(["$ wifiscope", "wifiscope> show 3"] + excerpt,
                    "wifiscope.exe (interactive)  ·  show 3",
                    FIGURES / "detail.png", font_size=19)


def main():
    build_architecture()
    build_terminals()
    for path in sorted(FIGURES.glob("*.png")):
        with Image.open(path) as im:
            print(f"{path.name}: {im.width}x{im.height}")


if __name__ == "__main__":
    main()
