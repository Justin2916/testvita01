"""The lookup of the object a script or an AI package names (#42), on the game's own code: tools/test/native/
findrefcheck_main.cpp linked with the PC build's objects (python tools/test/native/build.py first) runs World::findRef
against a plain scan of every slot. Objects added since the index was built were looked through one by one at every
lookup (up to 6000), 0.13 ms on the Vita for each object a script named: ScrollSales asked two every frame, boneScript's
frames reached 26 ms. They are now taken into a table once.
    python tools/test/findrefcheck.py
Exit 0 when every lookup agrees and one is quick."""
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
        print("findrefcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "findrefcheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "findrefcheck_main.o", out / "findrefcheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "findrefcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("findrefcheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("findrefcheck: did not link\n" + r.stderr[-3000:])
        return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True)
    if p.returncode:
        print("findrefcheck: the run failed\n" + p.stderr[-2000:])
        return 1
    out_text = p.stdout
    print(out_text.strip())
    import re
    m = re.search(r"asked (\d+) differ (\d+) slots (\d+)", out_text)
    us = re.search(r"lookup-us ([0-9.]+) old-scan-us ([0-9.]+)", out_text)
    rules = [
        ("thousands of lookups through cells coming in, spawns, id changes, stale marks, cells loading and unloading",
         m is not None and int(m.group(1)) > 10000),
        ("... every one the same object a plain scan of every slot picks", m is not None and int(m.group(2)) == 0),
        ("a lookup with 5000 slots filled since the index was built: at least 5 times quicker than the scan of them all it was",
         us is not None and float(us.group(1)) * 5.0 < float(us.group(2))),
    ]
    ok = True
    for name, good in rules:
        print(f"  {'ok  ' if good else 'FAIL'} {name}")
        ok &= bool(good)
    print("findrefcheck: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
