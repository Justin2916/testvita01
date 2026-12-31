"""The levitating player and a cave's roof (#41), on the game's own code: tools/test/native/ceilingcheck_main.cpp linked
with the PC build's objects (python tools/test/native/build.py first) runs playerUpdate in a made-up cave. #40's player
flew up to a roof in Ebonheart, Underground Caves and saw through it. From #42 the view starts 1 ahead, as OpenMW's
(renderingmanager.cpp kNear, read from there): its corners, 1.54 from the eye, stay short of every roof and wall the body
stops at; passages and walking are as they were.
    python tools/test/ceilingcheck.py
Exit 0 when every case ends as it should."""
import importlib.util
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)


def near_corner():
    """The near plane's corners from the eye (nearer than this, a surface can be cut through): kNear in the game's own
    source, 60 degrees high, 960 x 544."""
    import math
    import re
    src = (ROOT / "source" / "mwrender" / "renderingmanager.cpp").read_text(encoding="utf-8")
    near = float(re.search(r"static const float kNear = ([0-9.]+)f;", src).group(1))
    half_h = near * math.tan(math.radians(30.0))
    return math.sqrt(near * near + half_h * half_h + (half_h * 960 / 544) ** 2)


NEAR_CORNER = near_corner()

# case: (test, a word on why)
WANT = {
    "flat-roof-eye-room": (lambda v: v >= NEAR_CORNER + 1.0, "levitating up into a flat roof: the eye kept clear of it"),
    "flat-roof-feet": (lambda v: v >= 255.0, "... and the body still goes up to it"),
    "sloped-roof-eye-room": (lambda v: v >= NEAR_CORNER + 1.0, "up into a roof sloping 45 degrees: the eye kept clear"),
    "sloped-roof-flying-along-least-room": (lambda v: v >= NEAR_CORNER, "flying on under the slope: kept clear all along"),
    "low-passage-flying-distance": (lambda v: v >= 400.0, "levitating along a passage 150 high: goes along it"),
    "tight-passage-flying-distance": (lambda v: v >= 400.0, "levitating along a passage 130 high: still goes along it"),
    "low-passage-walking-distance": (lambda v: v >= 400.0, "walking along a passage 132 high: as before"),
    "jump-under-roof-least-room": (lambda v: v >= NEAR_CORNER, "a jump under a roof 200 up: the eye kept clear"),
    "jump-lands": (lambda v: v == 1, "... and lands"),
}


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("ceilingcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "ceilingcheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "ceilingcheck_main.o", out / "ceilingcheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "ceilingcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("ceilingcheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("ceilingcheck: did not link\n" + r.stderr[-3000:])
        return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True)
    if p.returncode:
        print("ceilingcheck: the run failed\n" + p.stderr[-2000:])
        return 1
    got = {}
    for ln in p.stdout.splitlines():
        parts = ln.split()
        if len(parts) == 2 and parts[0] in WANT:
            got[parts[0]] = float(parts[1])
        elif ln.startswith("FAIL"):
            print(ln)
    bad = 0
    for name, (test, why) in WANT.items():
        v = got.get(name)
        ok = v is not None and test(v)
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {why} ({v})")
    print("ceilingcheck: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
