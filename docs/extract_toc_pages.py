"""Extract page numbers of report headings from the exported PDF."""
from pathlib import Path
import json
import sys

import fitz

BASE = Path(__file__).resolve().parent.parent
# Usage: python extract_toc_pages.py [report.pdf] [toc_pages.json]
PDF = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else BASE / "docs" / "report-masked.pdf"
OUT = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else BASE / "docs" / "toc_pages-masked.json"

HEADINGS = [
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


def main():
    doc = fitz.open(PDF)
    print("pages:", doc.page_count)
    pages = {}
    for heading in HEADINGS:
        for index, page in enumerate(doc):
            lines = [line.strip() for line in page.get_text("text").splitlines()]
            if heading in lines:
                pages[heading] = index + 1
                break
        else:
            print("heading not found:", heading)
    print(pages)
    OUT.write_text(json.dumps(pages, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
