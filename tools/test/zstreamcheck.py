"""The console's compressed-file stream (#42), on the PC: components/files/zfile.cpp built with ZFILE_STREAMS_TEST
(the Vita's fopencookie stream; glibc has one too) and tools/test/native/zstreamcheck_main.cpp, the PC build's other
objects beside them (python tools/test/native/build.py first). A made-up packed file ("MWZ1", as the converter packs
.cel, .act, skeletons and libraries) is read as the game reads them: 4-byte numbers, 20-byte rotation keys, names,
blocks of vertices, skips forward, the place asked. Every byte must be the file's, and small reads must no longer each
be a call to inflate (they were: the stream is unbuffered for stdio).
    python tools/test/zstreamcheck.py
Exit 0 when it reads true and the calls to inflate are a small part of the reads."""
import importlib.util
import random
import re
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)


def make(d: Path):
    rng = random.Random(42)
    data = bytearray()
    ops = []
    pos = 0
    while len(ops) < 40000:
        kind = rng.random()
        if kind < 0.9:
            n = rng.choice([1, 2, 4, 4, 4, 8, 20, 20, 32, 48])          # fields, keys, names
        elif kind < 0.995:
            n = rng.randint(50, 3000)
        else:
            n = rng.randint(16 << 10, 300 << 10)                          # vertices, a picture
        chunk = bytes(rng.getrandbits(8) if rng.random() < 0.3 else (len(data) + i) & 0x3F for i in range(n))
        data += chunk
        r = rng.random()
        if r < 0.08:
            ops.append(f"c {n}")
        elif r < 0.1:
            ops.append(f"s {pos + n}")
        else:
            ops.append(f"r {n}")
        pos += n
        if rng.random() < 0.05:
            ops.append("t 0")
    ops.append("r 100")         # (past the end: what is left, then nothing)
    (d / "plain.bin").write_bytes(bytes(data))
    (d / "packed.bin").write_bytes(b"MWZ1" + len(data).to_bytes(4, "little") + zlib.compress(bytes(data)))
    (d / "ops.txt").write_text("\n".join(ops) + "\n")
    return sum(1 for o in ops if o.startswith("r "))


def main():
    objdir = nb.BUILD / "obj"
    game = [p for p in sorted((objdir / "game").rglob("*.o")) if p.name != "zfile.o"]
    if not game:
        print("zstreamcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "zstreamcheck"
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for src, name in ((HERE / "zstreamcheck_main.cpp", "main.o"), (ROOT / "source/components/files/zfile.cpp", "zfile_streams.o")):
        o = out / name
        r = subprocess.run(nb.zig("c++", "-c", str(src), "-o", str(o), "-DZFILE_STREAMS_TEST", *nb.CXXFLAGS),
                           capture_output=True, text=True)
        if r.returncode:
            print(f"zstreamcheck: {src.name} did not build\n" + r.stderr[-3000:])
            return 1
        objs.append(o)
    exe = out / "zstreamcheck.exe"
    r = subprocess.run(nb.zig("c++", *map(str, objs), *map(str, game), *map(str, others), "-o", str(exe)),
                       capture_output=True, text=True)
    if r.returncode:
        print("zstreamcheck: did not link\n" + r.stderr[-3000:])
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        n_reads = make(tmp)
        p = subprocess.run([str(exe), str(tmp / "packed.bin"), str(tmp / "plain.bin"), str(tmp / "ops.txt")],
                           capture_output=True, text=True, timeout=600)
    print(p.stdout.strip())
    if p.returncode:
        print("zstreamcheck: the run failed\n" + p.stderr[-2000:])
        return 1
    m = re.search(r"reads (\d+) bytes (\d+) differ (\d+) inflates (\d+)", p.stdout)
    rules = [
        ("thousands of reads, small and big, with skips forward and the place asked", m is not None and int(m[1]) > 5000),
        ("... every byte the file's, every place right, nothing past its end", m is not None and int(m[3]) == 0),
        ("... a call to inflate for a small part of the reads (it was one or more each)",
         m is not None and int(m[4]) * 4 < int(m[1])),
    ]
    ok = True
    for name, good in rules:
        print(f"  {'ok  ' if good else 'FAIL'} {name}")
        ok &= bool(good)
    print("zstreamcheck: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
