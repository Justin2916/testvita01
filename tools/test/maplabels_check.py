"""The world map's marker sizes (#35, source/mwgui/maplabels.hpp): the count made once against the count before #35,
over made-up worlds with awkward cell names and mods' cells. Builds tools/test/native/maplabels_check.cpp with zig's
C++ (the PC test build's) and, where there is one, the host's compiler, and runs each.
    python tools/test/maplabels_check.py
Exit 0 when every build passes."""
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "tools" / "test" / "native" / "maplabels_check.cpp"
OUT = ROOT / "build" / "maplabels_check"


def compilers():
    try:
        subprocess.run([sys.executable, "-m", "ziglang", "version"], check=True, capture_output=True)
        yield "zig", [sys.executable, "-m", "ziglang", "c++"]
    except (subprocess.CalledProcessError, FileNotFoundError):
        pass
    for cxx in ("clang++", "g++"):
        if shutil.which(cxx):
            yield cxx, [cxx]


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    ran = failed = 0
    for name, cxx in compilers():
        exe = OUT / f"maplabels_check_{name.replace('+', 'x')}.exe"
        build = [*cxx, "-std=c++17", "-w", "-O2", "-I", str(ROOT / "source"), str(SRC), "-o", str(exe)]
        r = subprocess.run(build, capture_output=True, text=True)
        if r.returncode != 0:
            print(f"{name}: did not build\n{r.stderr[-2000:]}")
            failed += 1
            continue
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        ran += 1
        print(f"{name}:\n  " + r.stdout.strip().replace("\n", "\n  "))
        failed += r.returncode != 0
    if not ran:
        print("no C++ compiler found")
        return 1
    print("maplabels_check: " + ("FAIL" if failed else "all passed"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
