"""Does a rebuilt game match a build that was played? (CI: a crash dump's addresses are looked up in the rebuilt program's
symbols only once its code is the same as the build that crashed.)

  self_compare.py <rebuilt eboot.bin> <earlier eboot.bin> <rebuilt .velf>

Each eboot.bin's segments unpacked (a SELF: the program's segments, each zlib-packed or not) and compared, segment by
segment; then the .velf's segments against the rebuilt eboot's, for the record. Prints
what matches and, where something differs, how much and where it starts. Exit 0 only when the code segments (the first,
executable one) all match: segment 1 of a crash dump is that one."""
import hashlib
import struct
import sys
import zlib


def elf_segments(data, base=0):
    """(flags, bytes) of each PT_LOAD in an ELF32 little-endian image starting at base"""
    if data[base:base + 4] != b"\x7fELF":
        raise ValueError("not an ELF")
    phoff, = struct.unpack_from("<I", data, base + 28)
    phentsize, phnum = struct.unpack_from("<HH", data, base + 42)
    out = []
    for i in range(phnum):
        p_type, p_off, p_vaddr, _, p_filesz, _, p_flags, _ = struct.unpack_from("<8I", data, base + phoff + i * phentsize)
        if p_type == 1:
            out.append((p_flags, p_vaddr, p_off, p_filesz))
    return out


def self_segments(path):
    """The program segments of a SELF, unpacked: its SCE header gives where the ELF header and program headers are and
    each segment's place, size and packing"""
    d = open(path, "rb").read()
    if d[:4] != b"SCE\0":
        raise ValueError(f"{path}: not a SELF")
    # (vita-toolchain's self.h: after magic, version, sdk type, header type, metadata offset come 64-bit fields)
    (header_len, elf_filesize, self_filesize, _unk, self_offset, appinfo_offset, elf_offset, phdr_offset, shdr_offset,
     section_info_offset) = struct.unpack_from("<10Q", d, 16)
    phnum, = struct.unpack_from("<H", d, elf_offset + 44)
    segs = []
    for i in range(phnum):
        p_type, _, p_vaddr, _, p_filesz, _, p_flags, _ = struct.unpack_from("<8I", d, phdr_offset + i * 32)
        off, length, compression, _encryption = struct.unpack_from("<4Q", d, section_info_offset + i * 32)
        raw = d[off:off + length]
        body = zlib.decompress(raw) if compression == 2 else raw
        if p_type == 1:
            segs.append((p_flags, p_filesz, body[:p_filesz]))
    return segs


def first_difference(a, b):
    n = min(len(a), len(b))
    for i in range(0, n, 4096):
        if a[i:i + 4096] != b[i:i + 4096]:
            for j in range(i, min(i + 4096, n)):
                if a[j] != b[j]:
                    return j
    return n if len(a) != len(b) else -1


def main():
    rebuilt, earlier, elf_path = sys.argv[1:4]
    ra, ea = self_segments(rebuilt), self_segments(earlier)
    ok = True
    print(f"eboot.bin rebuilt sha256 {hashlib.sha256(open(rebuilt, 'rb').read()).hexdigest()[:16]}, "
          f"earlier {hashlib.sha256(open(earlier, 'rb').read()).hexdigest()[:16]}")
    print(f"segments: rebuilt {len(ra)}, earlier {len(ea)}")
    for i, ((fa, _, a), (_, _, b)) in enumerate(zip(ra, ea)):
        code = bool(fa & 1)
        at = first_difference(a, b)
        if at < 0:
            print(f"segment {i + 1} ({'code' if code else 'data'}, {len(a)} bytes): the same")
        else:
            diff = sum(1 for x, y in zip(a, b) if x != y) + abs(len(a) - len(b))
            print(f"segment {i + 1} ({'code' if code else 'data'}): DIFFERS: rebuilt {len(a)} bytes, earlier {len(b)}; "
                  f"{diff} bytes differ, the first at 0x{at:x}")
            ok = ok and not code
    if len(ra) != len(ea):
        ok = False
    # The ELF the eboot was made from (the .velf: the ELF with the Vita's import stubs and relocations filled in by
    # vita-elf-create), for the record: the symbols come from the same link, so a few differing bytes in the stubs are
    # expected and don't move any function
    elf = open(elf_path, "rb").read()
    for i, (flags, vaddr, off, size) in enumerate(elf_segments(elf)):
        if i >= len(ra):
            break
        body = elf[off:off + size]
        diff = sum(1 for x, y in zip(body, ra[i][2]) if x != y) + abs(len(body) - len(ra[i][2]))
        print(f"{elf_path} segment {i + 1} (vaddr 0x{vaddr:x}, {size} bytes) against the rebuilt eboot's: "
              + ("the same" if not diff else f"{diff} bytes differ (sizes {size} and {len(ra[i][2])})"))
    print("RESULT: the code matches: the rebuilt symbols describe the build that crashed" if ok
          else "RESULT: the code differs: addresses from the earlier build's crash dumps can't be trusted to these symbols")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
