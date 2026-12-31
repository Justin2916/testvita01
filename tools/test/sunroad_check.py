"""The sun road lies on the sea as drawn (#42): the converter lays the open sea SEA_DRAWN_UNDER under the water level
(tools/convert/convert_cell.py) and the game hands the sun road that surface (source/engine.cpp, kSeaDrawnUnder in
source/mwrender/renderingmanager.hpp). In #41 the road lay at the level itself, over shore ground between the two where
no water shows: light patches on Seyda Neen's beach that changed with the view. Reads both sources.
    python tools/test/sunroad_check.py
Exit 0 when the two depths agree and the game subtracts it outside only."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def main():
    py = (ROOT / "tools/convert/convert_cell.py").read_text(encoding="utf-8")
    hpp = (ROOT / "source/mwrender/renderingmanager.hpp").read_text(encoding="utf-8")
    eng = (ROOT / "source/engine.cpp").read_text(encoding="utf-8")
    conv = float(re.search(r"^SEA_DRAWN_UNDER = ([0-9.]+)", py, re.M).group(1))
    game = float(re.search(r"kSeaDrawnUnder = ([0-9.]+)f;", hpp).group(1))
    interior = re.search(r"def interior_water_shapes.*?\n(?=def )", py, re.S).group(0)
    rules = [
        ("the game's depth is the converter's", conv == game),
        ("the sun road gets the level less that depth, outside only",
         "here.waterZ - (here.flags & CELL_INTERIOR ? 0.0f : kSeaDrawnUnder)" in eng),
        ("an interior's water is drawn at the level itself", "SEA_DRAWN_UNDER" not in interior),
    ]
    ok = True
    for name, good in rules:
        print(f"  {'ok  ' if good else 'FAIL'} {name}")
        ok &= good
    print("sunroad_check: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
