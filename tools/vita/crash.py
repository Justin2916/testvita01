#!/usr/bin/env python3
"""Read a Vita crash dump (.psp2dmp): which thread stopped, why, its registers, and the source lines on its stack.

    python tools/vita/crash.py <dump> [build-vita/vitawind]

The ELF must be the build that crashed. addr2line comes from VitaSDK (VITASDK).
"""
import gzip
import os
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STOPS = {0: "no reason", 0x30002: "undefined instruction", 0x30003: "prefetch abort", 0x30004: "data abort",
         0x60080: "division by zero"}


def u32(d, o):
    return struct.unpack_from("<I", d, o)[0]


def text(d, o):
    return d[o:d.index(b"\0", o)].decode("utf-8", "replace")


def main(dump, elf):
    raw = Path(dump).read_bytes()
    core = gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw
    phoff, (phsize, phnum) = u32(core, 28), struct.unpack_from("<HH", core, 42)
    notes, loads = {}, []
    for i in range(phnum):
        kind, off, va, _, size = struct.unpack_from("<5I", core, phoff + i * phsize)
        if kind == 1:
            loads.append((va, off, size))
        elif kind == 4:
            end = off + size
            while off < end:
                namesz, descsz, ntype = struct.unpack_from("<3I", core, off)
                off += 12 + (namesz + 3 & ~3)
                notes[ntype] = core[off:off + descsz]
                off += descsz + 3 & ~3
    mods, off = [], 8
    d = notes[0x1005]
    for _ in range(u32(d, 4)):
        n = u32(d, off + 0x4C)
        for s in range(n):
            at = off + 0x50 + s * 0x14
            mods.append((text(d, off + 0x24), s, u32(d, at + 8), u32(d, at + 12)))
        off += 0x50 + n * 0x14 + 0x10
    regs, off = {}, 8
    d = notes[0x1004]
    for _ in range(u32(d, 4)):
        regs[u32(d, off + 4)] = struct.unpack_from("<16I", d, off + 8)
        off += u32(d, off)

    ours = subprocess.run([os.environ["VITASDK"] + "/bin/arm-vita-eabi-readelf", "-lW", elf], capture_output=True,
                          text=True, check=True).stdout
    base = next(int(line.split()[2], 16) for line in ours.splitlines() if line.split()[:1] == ["LOAD"])

    def where(a):
        for name, seg, start, size in mods:
            if start <= a < start + size:
                return name, seg, a - start
        return None

    def line_of(a):
        w = where(a)
        if not w:
            return f"{a:08x}"
        if w[0] != "vitawind" and not w[0].startswith("vitawind"):
            return f"{a:08x}  {w[0]}@{w[1]} + {w[2]:x}"
        out = subprocess.run([os.environ["VITASDK"] + "/bin/arm-vita-eabi-addr2line", "-Cfpe", elf,
                              hex(base + w[2] & ~1)], capture_output=True, text=True).stdout.strip()
        return f"{a:08x}  {out.replace(str(ROOT) + '/', '')}"

    def read(a, n):
        for va, off, size in loads:
            if va <= a and a + n <= va + size:
                return core[off + a - va:off + a - va + n]
        return None

    off, d = 8, notes[0x1003]
    for _ in range(u32(d, 4)):
        uid, name, stop = u32(d, off + 4), text(d, off + 8), u32(d, off + 0x74)
        off += u32(d, off)
        if not stop:
            continue
        print(f"thread {name} ({uid:x}): {STOPS.get(stop, 'stopped')} ({stop:x})")
        r = regs[uid]
        for i in range(0, 16, 4):
            print("  " + "  ".join(f"{'R%d' % j if j < 13 else ('SP', 'LR', 'PC')[j - 13]:>3} {r[j]:08x}" for j in range(i, i + 4)))
        print("PC", line_of(r[15]))
        print("LR", line_of(r[14]))
        print("stack (every code address on it, so some are old):")
        shown = 0
        for a in range(r[13], r[13] + 0x1000, 4):
            w = read(a, 4)
            if not w or shown > 40:
                break
            v = u32(w, 0)
            at = where(v)
            if at and at[1] == 0 and v & 1:
                print(f"  +{a - r[13]:03x}", line_of(v))
                shown += 1


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else str(ROOT / "build-vita/vitawind"))
