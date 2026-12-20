"""The font Vita-Wind writes with before any of Morrowind's files are there (its setup screens: source/mwgui/setupscreen.cpp):
OpenMW's Mystic Cards (SIL Open Font License, source/extern/mysticcards/LICENSE.txt), its 95 plain characters drawn into a
sheet, 4 bits a pixel, as source/extern/mysticcards/mysticcards.hpp.

    python tools/vita/make_setupfont.py <MysticCards.ttf>
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

CW, CH, COLS, ROWS, LINE = 64, 40, 8, 12, 36      # a character's cell, the sheet, the line's height in it
OUT = Path(__file__).resolve().parents[2] / "source/extern/mysticcards/mysticcards.hpp"


def main(ttf):
    size = 40
    while sum(ImageFont.truetype(ttf, size).getmetrics()) > LINE:
        size -= 1
    font = ImageFont.truetype(ttf, size)
    sheet, widths = Image.new("L", (CW * COLS, CH * ROWS)), []
    for k in range(95):
        cell = Image.new("L", (CW, CH))
        ImageDraw.Draw(cell).text((3, 2), chr(32 + k), font=font, fill=255)       # (3 clear at the left: some lean out of theirs)
        sheet.paste(cell, (k % COLS * CW, k // COLS * CH))
        widths.append(round(font.getlength(chr(32 + k)) * 4))
    px = sheet.tobytes()
    packed = bytes(px[i] >> 4 | px[i + 1] >> 4 << 4 for i in range(0, len(px), 2))
    rows = [",".join(str(b) for b in packed[i:i + 64]) for i in range(0, len(packed), 64)]
    OUT.write_text(f"""#pragma once
// Made by tools/vita/make_setupfont.py from OpenMW's Mystic Cards (LICENSE.txt here): don't edit
namespace MysticCards
{{
static const int kCellW = {CW}, kCellH = {CH}, kCols = {COLS}, kRows = {ROWS}, kLine = {LINE}, kLeft = 3, kTop = 2;
// How far each character from the space on moves the pen, in quarters of a pixel
static const unsigned char kWidth[95] = {{ {", ".join(str(min(255, w)) for w in widths)} }};
// The sheet, 4 bits a pixel, the left one in the low bits
static const unsigned char kSheet[kCellW * kCols * kCellH * kRows / 2] = {{
{(","+chr(10)).join(rows)}
}};
}}
""")
    print(f"{OUT.name}: {size} px, {len(packed) // 1024} KB")
    return sheet


if __name__ == "__main__":
    main(sys.argv[1]).save(Path(__import__("os").environ.get("TMPDIR", "/tmp")) / "setupfont.png")
