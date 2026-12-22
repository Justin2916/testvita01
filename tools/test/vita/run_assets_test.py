"""Builds and runs tools/test/vita/assets_test.cpp with the host's compiler: the engine's reading of Morrowind's own
files (components/vfs, components/resource/image) checked on the PC, no console or game data needed.
    python tools/test/vita/run_assets_test.py
    python tools/test/vita/run_assets_test.py --scan "<Morrowind>/Data Files"   # also: every picture of a real install
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).parent


def main():
    cxx = shutil.which("c++") or shutil.which("clang++") or shutil.which("g++")
    if not cxx:
        sys.exit("no C++ compiler on PATH")
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        subprocess.run([sys.executable, str(HERE / "make_assets.py"), str(tmp / "assets")], check=True)
        exe = tmp / "assets_test"
        src = [HERE / "assets_test.cpp", ROOT / "source/components/vfs/manager.cpp", ROOT / "source/components/vfs/iostats.cpp",
               ROOT / "source/components/resource/image.cpp",
               ROOT / "source/mwsound/decoder.cpp"]
        subprocess.run([cxx, "-std=c++20", "-O1", "-Wall", "-Wno-format", "-fsanitize=address,undefined",
                        "-I", str(ROOT / "source"), *map(str, src), "-o", str(exe)], check=True)
        code = subprocess.run([str(exe), str(tmp / "assets")]).returncode
        if "--scan" in sys.argv:
            data_files = sys.argv[sys.argv.index("--scan") + 1]
            code |= subprocess.run([str(exe), "--scan", data_files], cwd=tmp).returncode
            code |= check_lengths(tmp / "audio-lengths.txt", Path(data_files))
        sys.exit(code)


def check_lengths(listing, data_files, count=24):
    """Some decoded lengths against ffmpeg's decoding of the same loose files (every tenth MP3 or so, the WAVs too)."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg or not listing.exists():
        print("(no ffmpeg: lengths not compared)")
        return 0
    rows = [line.split("\t") for line in listing.read_text().splitlines()]
    pick = rows[:: max(1, len(rows) // count)][:count]
    bad = 0
    for name, frames, rate, channels in pick:
        path = next((p for p in data_files.rglob("*") if str(p.relative_to(data_files)).lower().replace("\\", "/") == name), None)
        if path is None:
            continue                       # (in an archive: ffmpeg can't read it there)
        raw = subprocess.run([ffmpeg, "-v", "error", "-i", str(path), "-f", "s16le", "-ac", channels, "-ar", rate, "-"],
                             capture_output=True).stdout
        theirs = len(raw) // (2 * int(channels))
        # (MP3 decoders differ by the encoder's delay and padding: a frame or two)
        ok = abs(theirs - int(frames)) <= 2304
        bad += not ok
        print(f"  {'ok' if ok else 'DIFFERS'} {name}: {frames} frames, ffmpeg {theirs}")
    return 1 if bad else 0


if __name__ == "__main__":
    main()
