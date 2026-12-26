"""offscreenposes (#35's test, the normal way from #36; ux0:data/vitawind/nooffscreenposes turns it off) against posing as
before, on the game's
own animation code: tools/test/native/posecheck_main.cpp linked with the PC build's objects (python
tools/test/native/build.py first), run twice, once posing as before #35 and once leaving the bones behind their clock as
offscreenposes does, bringing them up to it wherever they are read. Every actor's clock after every posing, and its
bones wherever they are read, must come out the same, bit for bit. Run at every rate a People's movement setting poses
at (60, 30, 15 and 10 a second: Light, Smooth and Smoothest all use some of them, platform/console.cpp) and with the
frames' time mixed (16 to 120 ms).
    python tools/test/posecheck.py
Exit 0 when they do."""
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
        print("posecheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "posecheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "posecheck_main.o", out / "posecheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "posecheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("posecheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("posecheck: did not link\n" + r.stderr[-3000:])
        return 1
    differ, clocks, bones = [], 0, 0
    for rate in ("0", "60", "30", "15", "10"):
        runs = {}
        for mode in ("full", "lazy"):
            p = subprocess.run([str(exe), mode, rate], capture_output=True, text=True)
            if p.returncode:
                print(f"posecheck: the {mode} run at {rate} failed\n{p.stderr[-2000:]}")
                return 1
            print("  " + p.stderr.strip())
            runs[mode] = p.stdout.splitlines()
        full, lazy = runs["full"], runs["lazy"]
        clocks += sum(" clock " in ln for ln in full)
        bones += sum(" bones " in ln for ln in full)
        differ += [(rate, a, b) for a, b in zip(full, lazy) if a != b]
        if len(full) != len(lazy):
            differ.append((rate, f"{len(full)} lines", f"{len(lazy)} lines"))
    print(f"  {clocks} clocks and {bones} reads of the bones compared, at every posing rate")
    for rate, a, b in differ[:10]:
        print(f"  DIFFERENT at {rate} a second: as before #35 '{a}', offscreenposes '{b}'")
    print("posecheck: " + ("FAIL" if differ else "PASS: the clocks and the bones read the same either way"))
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
