"""Writes a small stand-in Data Files for tools/test/vita/assets_test.cpp: a Morrowind .bsa, loose files over it, and
pictures in every format the engine reads (components/resource/image.cpp), with each one's texels as Pillow decodes them
(<name>.rgba: u32 width, u32 height, then RGBA8) to check the engine's decoding against.
    python tools/test/vita/make_assets.py <folder>
"""
import io
import struct
import sys
from pathlib import Path

from PIL import Image


def pattern(w, h, alpha):
    """A picture with something in every texel (gradients and a checker), so a misplaced block shows."""
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            a = 255 if not alpha else (0 if (x // 4 + y // 4) % 2 else 255)
            px[x, y] = ((x * 255) // max(1, w - 1), (y * 255) // max(1, h - 1), ((x ^ y) * 37) & 255, a)
    return im


def write_bsa(path, files):
    """Morrowind's archive (version 0x100): header, sizes and offsets, name offsets, names, hashes, data."""
    names = [n.encode("ascii") + b"\0" for n, _ in files]
    name_block = b"".join(names)
    n = len(files)
    hash_offset = n * 8 + n * 4 + len(name_block)
    out = io.BytesIO()
    out.write(struct.pack("<III", 0x100, hash_offset, n))
    offset = 0
    for _, data in files:
        out.write(struct.pack("<II", len(data), offset))
        offset += len(data)
    at = 0
    for nm in names:
        out.write(struct.pack("<I", at))
        at += len(nm)
    out.write(name_block)
    for i in range(n):
        out.write(struct.pack("<Q", i * 2654435761))       # (the engine looks files up by name: any hashes do)
    for _, data in files:
        out.write(data)
    Path(path).write_bytes(out.getvalue())


def dds_bgra(im):
    """An uncompressed 32-bit DDS (the masks the converter's tools and Morrowind's own files use: BGRA)."""
    w, h = im.size
    head = struct.pack("<4sIIIIIII", b"DDS ", 124, 0x100F, h, w, w * 4, 0, 1) + b"\0" * 44
    pf = struct.pack("<IIIIIIII", 32, 0x41, 0, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    caps = struct.pack("<IIIII", 0x1000, 0, 0, 0, 0)
    r, g, b, a = im.split()
    return head + pf + caps + Image.merge("RGBA", (b, g, r, a)).tobytes()


def save_expected(folder, name, im):
    w, h = im.size
    (folder / (name + ".rgba")).write_bytes(struct.pack("<II", w, h) + im.convert("RGBA").tobytes())


def main():
    root = Path(sys.argv[1])
    data = root / "Data Files"
    (data / "Textures").mkdir(parents=True, exist_ok=True)
    expect = root / "expected"
    expect.mkdir(exist_ok=True)

    pictures = {}
    for fmt, alpha in (("DXT1", False), ("DXT3", True), ("DXT5", True)):
        b = io.BytesIO()
        pattern(64, 32, alpha).save(b, "DDS", pixel_format=fmt)
        pictures[f"textures/t_{fmt.lower()}.dds"] = b.getvalue()
    pictures["textures/t_bgra.dds"] = dds_bgra(pattern(16, 8, True))
    for name, kw in (("t_rle.tga", {"compression": "tga_rle"}), ("t_raw.tga", {})):
        b = io.BytesIO()
        pattern(20, 12, True).save(b, "TGA", **kw)
        pictures["textures/" + name] = b.getvalue()
    b = io.BytesIO()
    pattern(13, 7, False).convert("RGB").save(b, "BMP")
    pictures["textures/t_rgb.bmp"] = b.getvalue()
    b = io.BytesIO()
    pattern(9, 5, False).convert("RGB").quantize(colors=16).save(b, "BMP")
    pictures["textures/t_pal.bmp"] = b.getvalue()
    for name, blob in pictures.items():
        save_expected(expect, name.split("/")[-1], Image.open(io.BytesIO(blob)))

    # The archive holds the DDS files and one file the loose copy replaces; Tribunal's replaces another of Morrowind's
    archive = [(k.replace("/", "\\"), v) for k, v in pictures.items() if k.endswith(".dds")]
    archive += [("Sound\\Fx\\override.wav", b"from the archive"), ("Icons\\only.txt", b"archive only")]
    write_bsa(data / "Morrowind.bsa", archive + [("Icons\\later.txt", b"morrowind")])
    write_bsa(data / "Tribunal.bsa", [("icons\\LATER.txt", b"tribunal")])
    (data / "Sound" / "Fx").mkdir(parents=True, exist_ok=True)
    (data / "Sound" / "Fx" / "Override.WAV").write_bytes(b"loose")
    for name, blob in pictures.items():
        if not name.endswith(".dds"):
            (data / "Textures" / name.split("/")[-1]).write_bytes(blob)
    (data / "Morrowind.esm").write_bytes(b"not a game file")

    # The converter's archive of Data Files' loose pictures (tools/convert/picturepack.py), made from a folder of its own
    # by its own code and put beside Data Files: assets_test.cpp moves it in for its last checks
    sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "convert"))
    import picturepack
    src = root / "pictures-source"
    (src / "Icons").mkdir(parents=True, exist_ok=True)
    (src / "Icons" / "Shadow.txt").write_bytes(b"from the pack")
    (src / "Icons" / "packonly.txt").write_bytes(b"pack only")
    (src / "Textures" / "deep").mkdir(parents=True, exist_ok=True)
    (src / "Textures" / "deep" / "inner.dds").write_bytes(b"deep in the pack")
    (src / "Sound").mkdir(exist_ok=True)
    (src / "Sound" / "not_a_picture.wav").write_bytes(b"left loose")
    files = picturepack.pictures(src)
    assert [r for r, _ in files] == ["Icons/Shadow.txt", "Icons/packonly.txt", "Textures/deep/inner.dds"], files
    out = root / "vitawind-pictures.bsa"
    assert picturepack.write(out, files)
    assert picturepack.index_of(out) == {"icons\\shadow.txt": 13, "icons\\packonly.txt": 9, "textures\\deep\\inner.dds": 16}
    assert picturepack.up_to_date(out, files)
    assert picturepack.bsa_hash("textures\\tx_a.dds") == picturepack.bsa_hash("Textures/TX_A.dds")
    print("wrote", root)


if __name__ == "__main__":
    main()
