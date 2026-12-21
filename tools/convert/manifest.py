"""converted.txt, written last in the Vita's data: the layout's number, the add-ons it was made with and how many files each
folder holds. The game counts them once at its start and says so when a copy was cut short (source/mwgui/setupscreen.cpp).

    python tools/convert/manifest.py --data out/vita/world --tribunal --bloodmoon      # for data converted before there was one
"""
import argparse
from pathlib import Path

FORMAT = 1          # setupscreen.hpp kDataFormat


def write(data, addons):
    data = Path(data)
    (data / "converted.txt").unlink(missing_ok=True)
    counts = {}
    for p in data.rglob("*"):
        if p.is_file() and not p.name.startswith("."):
            folder = p.parent.relative_to(data).as_posix()
            counts[folder] = counts.get(folder, 0) + 1
    lines = [f"format {FORMAT}", "addons " + " ".join(addons)] + [f"{n}\t{f}" for f, n in sorted(counts.items())]
    with open(data / "converted.txt", "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"  converted.txt: {sum(counts.values())} files in {len(counts)} folders")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", type=Path, required=True)
    ap.add_argument("--tribunal", action="store_true")
    ap.add_argument("--bloodmoon", action="store_true")
    a = ap.parse_args()
    write(a.data, [n for n, on in (("Tribunal", a.tribunal), ("Bloodmoon", a.bloodmoon)) if on])
