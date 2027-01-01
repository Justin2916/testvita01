"""The shared skeletons counted at launch (#42): skeletonsLoad (source/mwrender/animation.cpp) looks for skel_<k>.skl
by doubling, then halving, in place of one look a file (each ~12 ms on the Vita's card: 1.2 s of every launch in #41).
Run on the PC against the PC build's objects (python tools/test/native/build.py first) for folders of 0 to 300 files,
as the converter writes them (skel_0 .. skel_<n-1>, tools/convert/level.py): the count must be the folder's, and the
looks a few for each (the log line says them).
    python tools/test/skelcountcheck.py"""
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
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
        print("skelcountcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "skelcountcheck"
    out.mkdir(parents=True, exist_ok=True)
    main_o = out / "main.o"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "skelcount_main.cpp"), "-o", str(main_o), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("skelcountcheck: did not build\n" + r.stderr[-3000:])
        return 1
    exe = out / "skelcountcheck.exe"
    r = subprocess.run(nb.zig("c++", str(main_o), *map(str, game), *map(str, others), "-o", str(exe)),
                       capture_output=True, text=True)
    if r.returncode:
        print("skelcountcheck: did not link\n" + r.stderr[-3000:])
        return 1
    counts = list(range(0, 130)) + [255, 256, 257, 300]
    with tempfile.TemporaryDirectory() as tmp, tempfile.TemporaryDirectory() as run:
        p = subprocess.run([str(exe), tmp, *map(str, counts)], capture_output=True, text=True, timeout=600,
                           env={**os.environ, "NATIVE_SD": run})
        log = Path(run, "data", "vitawind", "log.txt")
        log = log.read_text(errors="replace") if log.exists() else ""
    found = [(int(a), int(b)) for a, b in re.findall(r"files (\d+) counted (\d+)", p.stdout)]
    looks = [int(x) for x in re.findall(r"counted in (\d+) looks", log)]
    wrong = [(a, b) for a, b in found if a != b]
    print(f"folders {len(found)}, wrong {len(wrong)} {wrong[:5]}, looks at most {max(looks) if looks else '?'}")
    if p.returncode:
        print("skelcountcheck: the run failed\n" + p.stderr[-2000:])
    rules = [
        ("every folder counted (0 to 300 files)", p.returncode == 0 and len(found) == len(counts)),
        ("... each count the folder's", not wrong),
        ("... in a few looks (at most 2 log2 n + 2, it was n + 1), said in the log",
         len(looks) == len(counts) - 1 and max(looks) <= 20),
    ]
    ok = True
    for name, good in rules:
        print(f"  {'ok  ' if good else 'FAIL'} {name}")
        ok &= bool(good)
    print("skelcountcheck: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
