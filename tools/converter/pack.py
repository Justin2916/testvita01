"""Packs the converter for a release: one zip for Windows, macOS and Linux, with nothing of Bethesda's in it.

    python tools/converter/pack.py [--to build/release]       # Vita-Wind-Converter.zip
"""
import argparse
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOP = "Vita-Wind Converter"
LEFT_OUT = {"ess_export.py", "maprender.py", "loops.py", "movies.py"}      # (the PC's own, or the 3DS's)


def files():
    here = ROOT / "tools" / "converter"
    for name in ("Windows.bat", "Mac.command", "Linux.sh", "README.txt"):
        yield here / name, name
    for name in ("app.py", "requirements.txt"):
        yield here / name, f"tools/converter/{name}"
    for p in sorted((ROOT / "tools" / "convert").glob("*.py")):
        if p.name not in LEFT_OUT:
            yield p, f"tools/convert/{p.name}"
    yield ROOT / "tools" / "vita" / "convert.py", "tools/vita/convert.py"
    # (the script functions the game runs: the converter reads them from its source, mwscript.py)
    names = "source/components/interpreter/scriptfunctions.hpp"
    yield ROOT / names, names
    for p in sorted(ROOT.glob("LICENSE*")):
        yield p, p.name


def pack(to):
    to = Path(to)
    to.mkdir(parents=True, exist_ok=True)
    out = to / "Vita-Wind-Converter.zip"
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p, name in files():
            info = zipfile.ZipInfo(f"{TOP}/{name}", (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o100755 if p.suffix in (".command", ".sh") else 0o100644) << 16
            data = p.read_bytes()
            if p.suffix == ".bat":          # (however the checkout left it: Windows wants its own line ends here)
                data = data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
            z.writestr(info, data)
    print(f"{out}: {out.stat().st_size / 1024:.0f} KB, {sum(1 for _ in files())} files")
    return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--to", type=Path, default=ROOT / "build" / "release")
    pack(ap.parse_args().to)
