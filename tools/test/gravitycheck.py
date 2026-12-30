"""People and the floor as their cells come in (#39), on the game's own code: tools/test/native/gravitycheck_main.cpp
linked with the PC build's objects (python tools/test/native/build.py first) runs Session::actorGravity on a made-up
Vivec bridge whose deck is the next cell's. #38's ordinator fell from the walkway as his cell came in before the deck's
and was caught 53 units under it by the floor inside the deck, for good; the saves keep him there.
    python tools/test/gravitycheck.py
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

# case: (feet z wanted, falling wanted, a word on why)
WANT = {
    "held-while-the-deck-is-out": (2048, 0, "held where he was placed while the deck's cell is still to come"),
    "on-the-walkway-when-it-comes": (2047, 0, "onto the walkway, not the floor inside the deck"),
    "out-of-the-deck": (2047, 0, "out of the deck, back on the walkway he was placed on"),
    "no-room-over-it": (1994, 0, "left: no room to stand over the walkway"),
    "behind-a-counter": (1994, 0, "a counter over a merchant's feet: not put on it (placed below it)"),
    "settled-then-the-floor-goes": (None, 1, "falls as ever once he has stood on a floor"),
    "interior-no-floor": (None, 1, "an interior: falls as ever"),
}


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("gravitycheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "gravitycheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "gravitycheck_main.o", out / "gravitycheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "gravitycheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("gravitycheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("gravitycheck: did not link\n" + r.stderr[-3000:])
        return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True)
    if p.returncode:
        print("gravitycheck: the run failed\n" + p.stderr[-2000:])
        return 1
    got, moved = {}, {}
    for ln in p.stdout.splitlines():
        parts = ln.split()
        if len(parts) == 3 and parts[0] in WANT:
            got[parts[0]] = (float(parts[1]), int(parts[2]))
    bad = 0
    for name, (z, falling, why) in WANT.items():
        g = got.get(name)
        ok = g is not None and g[1] == falling and (z is None or abs(g[0] - z) < 1.0)
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {why}" + ("" if ok else f" (got {g})"))
    log = [ln for ln in p.stderr.splitlines() + p.stdout.splitlines() if "world:" in ln]
    for ln in log[:8]:
        print("   ", ln.strip())
    print("gravitycheck: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
