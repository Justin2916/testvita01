"""The attack on sight's shortcut (#34, source/mwmechanics/fightterm.hpp) against the full sum, over every input:
builds tools/test/native/fightterm_check.cpp with zig's C++ (the PC test build's) and, where there is one, the host's
compiler, each with floating-point fusing off (the test build's and the console's rounding) and on, and runs each.
    python tools/test/fightterm_check.py
Exit 0 when every build passes."""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "tools" / "test" / "native" / "fightterm_check.cpp"
OUT = ROOT / "build" / "fightterm_check"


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
    variants = [("fusing off, -O1", ["-O1", "-ffp-contract=off"]), ("fusing on, -O3", ["-O3", "-ffp-contract=fast"])]
    ran = failed = 0
    for name, cxx in compilers():
        for label, flags in variants:
            exe = OUT / f"fightterm_check_{name.replace('+', 'x')}_{len(flags[0])}{flags[1][-3:]}.exe"
            build = [*cxx, "-std=c++17", "-w", *flags, "-I", str(ROOT / "source"), str(SRC), "-o", str(exe)]
            r = subprocess.run(build, capture_output=True, text=True)
            if r.returncode != 0:
                print(f"{name} ({label}): did not build\n{r.stderr[-2000:]}")
                failed += 1
                continue
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            ran += 1
            print(f"{name} ({label}):\n  " + r.stdout.strip().replace("\n", "\n  "))
            failed += r.returncode != 0
    if not ran:
        print("no C++ compiler found")
        return 1
    print("fightterm_check: " + ("FAIL" if failed else "all passed"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
