"""Converts your Morrowind for Vita-Wind (VITA.md): out/vita/data, to copy to ux0:data/vitawind/data beside Morrowind's own
Data Files (ux0:data/vitawind/Data Files).

The 3DS converter (tools/convert/level.py) with VITAWIND_TARGET=vita: the world's geometry, collision and records as before;
no textures and no sounds of its own (the Vita reads Morrowind's), so no tex3ds and no audio decoding. What the console
needs beyond Data Files goes in out/vita/data/files (tools/convert/vita.py).
    python tools/vita/convert.py                                   # Seyda Neen, Balmora and the land between
    python tools/vita/convert.py --world --tribunal --bloodmoon    # the whole game
    python tools/vita/convert.py --mods ...                        # with the optimization mods laid over Data Files
Any of level.py's options pass through. VITAWIND_MORROWIND_DIR (.env, or the environment) names your Morrowind folder.

--mods: the Morrowind Optimization Patch and Project Atlas (git submodules in mods/, fetched the first time: about
550 MB), laid over Data Files as the 3DS build lays them (tools/build/build_cia.py OVERLAYS). Atlas's sheets (many
objects drawn from one texture: fewer draws, which the Vita's CPU feels most) and its textures go in files/.
"""
import os
import runpy
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LEVEL = ROOT / "tools" / "convert" / "level.py"
MOD_OVERLAYS = ["mods/morrowind-optimization-patch/00 Core", "mods/project-atlas/00 Core",
                "mods/project-atlas/01 Textures - Vanilla"]

if "--mods" in sys.argv:
    sys.argv.remove("--mods")
    r = subprocess.run(["git", "submodule", "update", "--init", "--depth", "1", "mods/morrowind-optimization-patch",
                        "mods/project-atlas"], cwd=ROOT)
    if r.returncode != 0:
        raise SystemExit("git submodule update failed (network? see the message above)")
    missing = [o for o in MOD_OVERLAYS if not (ROOT / o).is_dir()]
    if missing:
        raise SystemExit(f"mod folders missing: {missing}")
    os.environ["VITAWIND_OVERLAY_DIRS"] = ";".join(str(ROOT / o) for o in MOD_OVERLAYS)

os.environ["VITAWIND_TARGET"] = "vita"
os.environ.setdefault("VITAWIND_OUT", str(ROOT / "out" / "vita" / "data"))
Path(os.environ["VITAWIND_OUT"]).mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(LEVEL.parent))
sys.argv = [str(LEVEL)] + sys.argv[1:]
runpy.run_path(str(LEVEL), run_name="__main__")
