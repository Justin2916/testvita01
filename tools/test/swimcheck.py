"""People in the water (#37), on the game's own code: tools/test/native/swimcheck_main.cpp linked with the PC build's
objects (python tools/test/native/build.py first) asks for each movement the way a fight does (with the weapon out:
RunForward1h, WalkBack2c ...) and checks what the animation code plays. Swimming: always a swimming group (the weapon's
own swimming version when the skeleton has one, else the plain one); out of the water: the land group asked for. #36
played the land run in deep water whenever a weapon was out.
    python tools/test/swimcheck.py
Exit 0 when every answer is right."""
import importlib.util
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("swimcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "swimcheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "swimcheck_main.o", out / "swimcheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "swimcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("swimcheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("swimcheck: did not link\n" + r.stderr[-3000:])
        return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True)
    if p.returncode:
        print("swimcheck: the run failed\n" + p.stderr[-2000:])
        return 1
    bad, n = [], 0
    for ln in p.stdout.splitlines():
        left, played = ln.split(" -> ")
        sk, weapon, swim, asked = left.split()
        base = asked[:-2] if asked[-2:].lower() in ("1h", "2c", "2w", "hh") else asked
        tag = asked[len(base):]
        if swim == "1":
            water = "IdleSwim" if base == "Idle" else "Swim" + base
            # (the weapon's own swimming version where skeleton 1 has it: the 1h movements)
            # (names are at most 16 characters: a longer one is in no skeleton)
            want = water + tag if sk == "1" and tag == "1h" and base != "Idle" and len(water + tag) <= 16 else water
        else:
            want = asked
        n += 1
        if played != want:
            bad.append(f"skeleton {sk}, {weapon}, {'swimming' if swim == '1' else 'on land'}: asked {asked}, played {played}, "
                       f"wanted {want}")
    for b in bad[:12]:
        print("  WRONG: " + b)
    print(f"swimcheck: {'FAIL' if bad else 'PASS'}: {n} movements asked for as a fight asks, every weapon, in the water and "
          f"out; {len(bad)} wrong")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
