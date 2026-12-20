"""The Vita's own data (tools/vita/convert.py sets VITAWIND_TARGET=vita): what the converter makes for Vita-Wind instead of
the 3DS's.

The Vita reads Morrowind's own Data Files (its archives and loose files: source/components/vfs). Its GPU samples DXT as
the game ships it, and it plays the WAVs and MP3s itself. So the converter writes no textures and no sounds of its own:
a cell, a sound record or a voice line names the picture or the sound by its path in Data Files ("textures/tx_wood.dds",
"sound/vo/a/f/hlo_af117.mp3"), and the converter's work is what only a PC does quickly (the batched geometry, its baked
light, the collision, the game's records).

What the Vita needs beyond Data Files goes in <data>/files, which the console lays over Data Files like a mod folder:
  - a picture the converter made: a spell strip drawn whiter, a particle sheet, the water's frames, the world map, the
    UI's sheets (mw3ds/...), as DDS
  - a texture from a mod folder laid over Data Files (VITAWIND_OVERLAY_DIRS: Project Atlas, the Optimization Patch), at its
    own path: the console has only Data Files
  - a texture Morrowind ships without mip levels (271 of them), again at its own path, with its levels added: drawn far
    off, a texture with none shimmers and reads its whole size for a few pixels
"""
import io
import os
import struct
from pathlib import Path

import numpy as np
from PIL import Image

VITA = os.environ.get("VITAWIND_TARGET", "").lower() == "vita"

# The GPU's largest texture side worth keeping (its own limit is 4096; the screen is 960 x 544)
MAX_SIDE = 2048

_DDSD = 0x1 | 0x2 | 0x4 | 0x1000          # caps, height, width, pixel format
_DDSD_MIPMAPCOUNT, _DDSD_LINEARSIZE, _DDSD_PITCH = 0x20000, 0x80000, 0x8
_DDPF_FOURCC, _DDPF_RGB, _DDPF_ALPHAPIXELS = 0x4, 0x40, 0x1
_CAPS_TEXTURE, _CAPS_COMPLEX, _CAPS_MIPMAP = 0x1000, 0x8, 0x400000


def files_dir(out):
    """<data>/files: laid over Data Files on the console."""
    return Path(out) / "files"


def key(path):
    """A Data Files path as the console looks it up (components/vfs/manager.cpp normalize): lower case, '/'."""
    return str(path).replace("\\", "/").lower().lstrip("/")


def made_key(rel):
    """Where a picture the converter made lives in files/: mw3ds/<its 3DS name's path, the shard folder dropped>.dds.
    The engine finds it from the .t3x name a cell or game.json gives (source/mwrender/objects.cpp vitaTextureKey)."""
    parts = key(rel).split("/")
    if len(parts) >= 3 and parts[0] == "tex" and len(parts[1]) == 2:
        parts = [parts[0]] + parts[2:]            # tex/<shard>/<name> -> tex/<name>
    stem = "/".join(parts)
    if stem.endswith(".t3x"):
        stem = stem[:-4]
    return "vitawind/" + stem + ".dds"


def _header(w, h, levels, fourcc=None, linear_size=0, rgba=False):
    flags = _DDSD | (_DDSD_MIPMAPCOUNT if levels > 1 else 0) | (_DDSD_PITCH if rgba else _DDSD_LINEARSIZE)
    head = struct.pack("<4sIIIIIII", b"DDS ", 124, flags, h, w, w * 4 if rgba else linear_size, 0, levels) + b"\0" * 44
    if rgba:
        pf = struct.pack("<IIIIIIII", 32, _DDPF_RGB | _DDPF_ALPHAPIXELS, 0, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    else:
        pf = struct.pack("<II4sIIIII", 32, _DDPF_FOURCC, fourcc, 0, 0, 0, 0, 0)
    caps = _CAPS_TEXTURE | ((_CAPS_COMPLEX | _CAPS_MIPMAP) if levels > 1 else 0)
    return head + pf + struct.pack("<IIIII", caps, 0, 0, 0, 0)


def _dxt(img, fmt):
    """One level's blocks, as Pillow encodes them (the 128-byte header dropped)."""
    b = io.BytesIO()
    img.save(b, "DDS", pixel_format=fmt)
    return b.getvalue()[128:]


def _levels(img):
    """The picture and each smaller copy down to 1 x 1, every one shrunk from the full picture (the sharpest)."""
    out = [img]
    w, h = img.size
    while w > 1 or h > 1:
        w, h = max(1, w // 2), max(1, h // 2)
        out.append(img.resize((w, h), Image.LANCZOS))
    return out


def has_alpha(img):
    return img.mode == "RGBA" and img.getextrema()[3][0] < 255


def pot_size(w, h, cap=MAX_SIDE):
    """The nearest power of two on each side (the GPU takes DXT swizzled at those), at most cap."""
    p = lambda v: min(cap, 1 << max(0, round(np.log2(max(v, 1)))))
    return p(w), p(h)


def dds_bytes(img, mips=True, compress=True):
    """A DDS of the picture: DXT1, or DXT5 when it has alpha (compress); else 32-bit BGRA (the UI's sheets, kept exact).
    Compressed pictures are made power-of-two first."""
    img = img.convert("RGBA")
    if not compress:
        r, g, b, a = img.split()
        return _header(img.size[0], img.size[1], 1, rgba=True) + Image.merge("RGBA", (b, g, r, a)).tobytes()
    if pot_size(*img.size) != img.size:
        img = img.resize(pot_size(*img.size), Image.LANCZOS)
    fmt = "DXT5" if has_alpha(img) else "DXT1"
    levels = _levels(img) if mips else [img]
    data = [_dxt(lv, fmt) for lv in levels]
    return _header(img.size[0], img.size[1], len(levels), fmt.encode(), len(data[0])) + b"".join(data)


def dds_info(data):
    """(width, height, fourcc or None, levels) of a DDS, or None."""
    if len(data) < 128 or data[:4] != b"DDS " or struct.unpack_from("<I", data, 4)[0] != 124:
        return None
    flags, h, w = struct.unpack_from("<III", data, 8)
    mips = struct.unpack_from("<I", data, 28)[0]
    pf_flags, fourcc = struct.unpack_from("<I4s", data, 80)
    return w, h, fourcc if pf_flags & _DDPF_FOURCC else None, mips if flags & _DDSD_MIPMAPCOUNT and mips else 1


def with_mips(data):
    """A DXT1 / 3 / 5 DDS of power-of-two sides that has no mip levels, with them added: its own full level kept as
    it is, the smaller ones decoded from it, shrunk and encoded again. None when it needs none (or isn't one)."""
    info = dds_info(data)
    if not info:
        return None
    w, h, fourcc, levels = info
    if fourcc not in (b"DXT1", b"DXT3", b"DXT5") or levels > 1 or w < 8 or h < 8 or (w & (w - 1)) or (h & (h - 1)):
        return None
    block = 8 if fourcc == b"DXT1" else 16
    first = ((w + 3) // 4) * ((h + 3) // 4) * block
    if len(data) < 128 + first:
        return None
    img = Image.open(io.BytesIO(data))
    img.load()
    img = img.convert("RGBA")
    smaller = [_dxt(lv, fourcc.decode()) for lv in _levels(img)[1:]]
    return _header(w, h, 1 + len(smaller), fourcc, first) + data[128:128 + first] + b"".join(smaller)


def write(out_dir, rel_key, data):
    """data at files/<rel_key>, written whole or not at all (a cut-short file never left behind)."""
    path = files_dir(out_dir) / rel_key
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".part")
    tmp.write_bytes(data)
    tmp.replace(path)
    return path


# ---- movies: Morrowind's .bik as H.264 and AAC in an MP4, which the Vita's own player decodes in hardware
# (source/platform/vita/movie.cpp)

def movies(data_files, out_dir):
    """data/movies/<name>.mp4 for each of Data Files/Video's movies; one already there is kept. Returns how many are there."""
    import re
    import shutil
    import subprocess

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        try:
            import imageio_ffmpeg
            ffmpeg = imageio_ffmpeg.get_ffmpeg_exe()
        except ImportError:
            print("  movies: no ffmpeg (install it, or pip install imageio-ffmpeg): left out, the game goes on without them")
            return 0
    video = next((d for d in Path(data_files).iterdir() if d.is_dir() and d.name.lower() == "video"), None)
    if not video:
        print("  movies: no Video folder in Data Files")
        return 0
    out = Path(out_dir) / "movies"
    out.mkdir(parents=True, exist_ok=True)
    done = 0
    films = [src for src in sorted(video.iterdir()) if src.suffix.lower() == ".bik"]
    sizes = [src.stat().st_size for src in films]
    for k, src in enumerate(films):
        print(f"  movie {k + 1}/{len(films)}, {100 * sum(sizes[:k]) / sum(sizes):.0f}% done", flush=True)
        dst = out / (re.sub(r"[^a-z0-9_]", "_", src.stem.lower()) + ".mp4")
        if not dst.exists():
            tmp = dst.with_suffix(".part")
            # (silence for those without sound: the player paces itself by it)
            heard = "Audio:" in subprocess.run([ffmpeg, "-hide_banner", "-i", str(src)], capture_output=True, text=True).stderr
            r = subprocess.run([ffmpeg, "-v", "error", "-y", "-i", str(src), "-f", "lavfi", "-i", "anullsrc=r=48000:cl=stereo",
                                "-map", "0:v:0", "-map", "0:a:0" if heard else "1:a:0", "-shortest", "-vf", "fps=30,setsar=1",
                                "-c:v", "libx264", "-profile:v", "main", "-level", "3.1", "-pix_fmt", "yuv420p", "-crf", "19",
                                "-preset", "slow", "-g", "60", "-c:a", "aac", "-b:a", "160k", "-ar", "48000", "-ac", "2",
                                "-movflags", "+faststart", "-f", "mp4", str(tmp)], capture_output=True, text=True)
            if r.returncode != 0:
                print(f"  movie {src.name}: {r.stderr.strip()[:200]}")
                tmp.unlink(missing_ok=True)
                continue
            tmp.rename(dst)
        done += 1
    return done
