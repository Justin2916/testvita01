"""Data Files' loose pictures (its Textures, Icons and BookArt folders) in archives of their own, Morrowind's .bsa
(version 0x100), for the Vita: vitawind-pictures.bsa, vitawind-pictures-2.bsa and on, at most 1 GB each.

The Vita's card scans a whole folder to open a file in it: a loose texture of the 4,731 in Data Files/Textures took 178 ms
to open (#38's benchmark), one of a few hundred about 12. An archive is opened once at the start and read from by its
place. The game reads a picture from these before a loose file of the same path in Data Files (the copies the converter
made before, left on the card), and a loose file put there after the archive was made, or anything in data/files, before
them (source/components/vfs/manager.cpp init).

    python tools/convert/picturepack.py --data-files "<Morrowind>/Data Files" --out "<vitawind>/Data Files"
"""
import argparse
import struct
from pathlib import Path

FOLDERS = ("textures", "icons", "bookart")   # (top folders of Data Files, any case)
NAME = "vitawind-pictures"
PART_LIMIT = 1 << 30                          # (the Vita's file offsets are 32-bit and signed: well under 2 GB a file)


def bsa_hash(name):
    """Morrowind's hash of an archive's file name (lower case, backslashes): two 32-bit halves (OpenMW bsa_file.cpp
    getHash). The game finds files by name; Morrowind and the tools that open archives want the records sorted by it."""
    name = name.lower().replace("/", "\\").encode("latin-1", "replace")
    half = len(name) // 2
    low = 0
    for i, c in enumerate(name[:half]):
        low ^= c << ((i * 8) & 31)
    high = 0
    for i, c in enumerate(name[half:]):
        t = (c << ((i * 8) & 31)) & 0xFFFFFFFF
        high ^= t
        n = t & 31
        high = ((high >> n) | (high << (32 - n))) & 0xFFFFFFFF
    return low & 0xFFFFFFFF, high


def pictures(data_files):
    """[(path below Data Files as cased, the file)] of every file under its picture folders, by path."""
    data_files = Path(data_files)
    out = []
    for top in sorted(data_files.iterdir()) if data_files.is_dir() else []:
        if top.is_dir() and top.name.lower() in FOLDERS:
            for p in sorted(top.rglob("*")):
                if p.is_file() and not p.name.startswith("."):
                    out.append((p.relative_to(data_files).as_posix(), p))
    return out


def parts(files):
    """files in groups of at most PART_LIMIT bytes (a file larger than that alone)."""
    groups, cur, size = [], [], 0
    for rel, p in files:
        n = p.stat().st_size
        if cur and size + n > PART_LIMIT:
            groups.append(cur)
            cur, size = [], 0
        cur.append((rel, p))
        size += n
    if cur:
        groups.append(cur)
    return groups


def part_path(out_dir, k):
    return Path(out_dir) / (f"{NAME}.bsa" if k == 0 else f"{NAME}-{k + 1}.bsa")


def index_of(path):
    """{name: size} of an archive's files, None when it can't be read as one."""
    try:
        with open(path, "rb") as f:
            version, hash_offset, count = struct.unpack("<III", f.read(12))
            if version != 0x100 or hash_offset < count * 12:
                return None
            table = f.read(hash_offset)
        sizes = struct.unpack_from(f"<{count * 2}I", table, 0)[0::2]
        offsets = struct.unpack_from(f"<{count}I", table, count * 8)
        names = table[count * 12:]
        out = {}
        for i in range(count):
            end = names.index(b"\0", offsets[i])
            out[names[offsets[i]:end].decode("latin-1")] = sizes[i]
        return out
    except (OSError, ValueError, struct.error):
        return None


def up_to_date(path, group):
    """The archive at path holds exactly group's files, each as large and none changed since it was written."""
    if not path.is_file():
        return False
    have = index_of(path)
    want = {rel.lower().replace("/", "\\"): p.stat().st_size for rel, p in group}
    made = path.stat().st_mtime
    return have == want and all(p.stat().st_mtime <= made for _, p in group)


def write(path, group, progress=None, stop=None):
    """One archive of group's files, written to a .tmp and renamed over the old one. progress(bytes) as it goes; stop()
    true: left unfinished (the .tmp removed), False returned."""
    names = [rel.lower().replace("/", "\\") for rel, _ in group]
    order = sorted(range(len(group)), key=lambda i: bsa_hash(names[i]))
    count = len(group)
    name_bytes = [names[i].encode("latin-1", "replace") + b"\0" for i in order]
    name_offsets, at = [], 0
    for b in name_bytes:
        name_offsets.append(at)
        at += len(b)
    hash_offset = count * 12 + at
    records, at = [], 0
    for i in order:
        n = group[i][1].stat().st_size
        records.append((n, at))
        at += n
    tmp = path.with_name(path.name + ".tmp")
    try:
        with open(tmp, "wb") as f:
            f.write(struct.pack("<III", 0x100, hash_offset, count))
            for n, off in records:
                f.write(struct.pack("<II", n, off))
            f.write(struct.pack(f"<{count}I", *name_offsets))
            f.write(b"".join(name_bytes))
            for i in order:
                f.write(struct.pack("<II", *bsa_hash(names[i])))
            for k, i in enumerate(order):
                with open(group[i][1], "rb") as g:
                    left = records[k][0]
                    while left > 0:
                        if stop and stop():
                            raise InterruptedError
                        block = g.read(min(left, 4 << 20))
                        if not block:
                            raise OSError(f"{group[i][1]} got shorter while it was packed")
                        f.write(block)
                        left -= len(block)
                        if progress:
                            progress(len(block))
        tmp.replace(path)
        return True
    except InterruptedError:
        tmp.unlink(missing_ok=True)
        return False
    except BaseException:
        tmp.unlink(missing_ok=True)
        raise


def pack(data_files, out_dir, progress=None, stop=None):
    """Data Files' loose pictures into out_dir's archives; one already up to date is kept, one of a part no longer needed
    removed. Returns the paths (below Data Files) of the files packed: what isn't to be copied loose."""
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    files = pictures(data_files)
    groups = parts(files)
    for k, group in enumerate(groups):
        path = part_path(out_dir, k)
        if up_to_date(path, group):
            if progress:
                progress(sum(p.stat().st_size for _, p in group))
            continue
        if not write(path, group, progress, stop):
            return None
    k = len(groups)
    while part_path(out_dir, k).exists():
        part_path(out_dir, k).unlink()
        k += 1
    return [rel for rel, _ in files]


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data-files", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True, help="the Data Files folder that goes to the Vita")
    a = ap.parse_args()
    done = pack(a.data_files, a.out)
    print(f"{len(done)} pictures in {NAME}*.bsa in {a.out}")
