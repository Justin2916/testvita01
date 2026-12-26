"""The picture's dials (#36, source/platform/console.cpp): every setting #35's menu could hold put in #36's terms with
the same clutter reach, View moving Small things and People in proportion and back where they were, and the distances
they come to. Builds tools/test/native/picturecheck_main.cpp with source/platform/console.cpp, using zig's C++ (the PC
test build's) or the host's compiler, and runs it.
    python tools/test/picturecheck.py
Exit 0 when it passes."""
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build" / "picturecheck"


def compiler():
    try:
        subprocess.run([sys.executable, "-m", "ziglang", "version"], check=True, capture_output=True)
        return [sys.executable, "-m", "ziglang", "c++"]
    except (subprocess.CalledProcessError, FileNotFoundError):
        pass
    for cxx in ("clang++", "g++"):
        if shutil.which(cxx):
            return [cxx]
    return None


def main():
    cxx = compiler()
    if not cxx:
        print("picturecheck: no C++ compiler (zig, clang++ or g++)")
        return 1
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / "picturecheck.exe"
    src = [str(ROOT / "tools" / "test" / "native" / "picturecheck_main.cpp"), str(ROOT / "source" / "platform" / "console.cpp")]
    r = subprocess.run([*cxx, "-std=c++17", "-w", "-O1", "-I", str(ROOT / "source"), *src, "-o", str(exe)],
                       capture_output=True, text=True)
    if r.returncode:
        print("picturecheck: did not build\n" + r.stderr[-2000:])
        return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True)
    print(p.stdout, end="")
    return p.returncode


if __name__ == "__main__":
    sys.exit(main())
