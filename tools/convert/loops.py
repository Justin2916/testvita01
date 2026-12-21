"""Makes the loop sheets again (a chimney's smoke, a brazier's fire, a candle's flame: particles.loop_flipbook) in data already
converted, without converting its cells: their quads and the sheets' names stay as they are.

    python tools/convert/loops.py --data out/vita/world
"""
import argparse
import os
import sys
from pathlib import Path

os.environ.setdefault("VITAWIND_TARGET", "vita")
for addon in ("TRIBUNAL", "BLOODMOON"):              # (their models too: a sheet the data lacks is passed over)
    os.environ.setdefault("VITAWIND_" + addon, "1")
sys.path.insert(0, str(Path(__file__).resolve().parent))
import particles
import vita
from mwfiles import Archives, load_db
from nif import Nif


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", type=Path, required=True)
    ap.add_argument("--cache", type=Path, help="the cell cache's loops folder, kept in step (default: the data's)")
    a = ap.parse_args()
    folder = vita.files_dir(a.data) / "vitawind" / "tex"
    cache = a.cache or Path(__file__).resolve().parents[2] / "out/vita/cell_cache" / a.data.name / "loops"
    there = {p.stem: p for p in folder.glob("generated_loop_*.dds")}
    arch, done = Archives(), set()
    models = sorted({(o.zstr("MODL") or "").lower() for o in load_db()["objects"].values()} - {""})
    for m in models:
        path = "meshes\\" + m
        if not arch.exists(path):
            continue
        try:
            nif = Nif(arch.read(path))
        except Exception:
            continue                        # (not a model the converter reads either)
        for sp in particles.sprays(nif, vis_hidden=True):
            loop = particles.loop_flipbook(arch, nif, sp["block"])
            name = loop and "generated_" + loop[0][:-4]
            if not name or name in done or name not in there:
                continue
            done.add(name)
            there[name].write_bytes(vita.dds_bytes(loop[1]))
            if cache.exists():
                loop[1].save(cache / (name + ".t3x.png"))
    print(f"{len(done)} of {len(there)} loop sheets made again")
    for n in sorted(set(there) - done):
        print("  not found:", n)


if __name__ == "__main__":
    main()
