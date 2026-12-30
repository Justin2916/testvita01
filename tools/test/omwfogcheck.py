"""OpenMW saves' interior maps (#39), on the game's own code: tools/test/native/omwfogcheck_main.cpp linked with the PC build's
objects (python tools/test/native/build.py first). Made-up fog pictures, written the way OpenMW writes them (PNG, every row
filter, RGBA and grey with alpha, and ones the game must turn down), read by the importer's reader; made-up interiors, turned
by their north marker as OpenMW turns them, laid onto the game's map the first time the player is in them; and the rule
that a map the game already has of an interior is never laid over.
    python tools/test/omwfogcheck.py [an .omwsave]
With an OpenMW save, also every interior map in it is read by the game's reader and checked against this script's own, and
the place the player stands in it must show explored. The save is only read. Exit 0 when every case ends as it should."""
import importlib.util
import io
import json
import math
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)
SEG, N = 8192.0, 32


def chunk(t, c):
    return struct.pack(">I", len(c)) + t + c + struct.pack(">I", zlib.crc32(t + c) & 0xFFFFFFFF)


def png(alpha, w, h, kind=6, filters=(0,), depth=8, interlace=0):
    """alpha: w*h values, top row first; kind 6 RGBA (a grey colour), 4 grey and alpha; row r uses filters[r % len]"""
    bpp = 4 if kind == 6 else 2
    rows, prev = b"", bytes(w * bpp)
    for y in range(h):
        line = bytearray()
        for x in range(w):
            a = alpha[y * w + x]
            line += bytes((40, 40, 40, a)) if kind == 6 else bytes((40, a))
        f = filters[y % len(filters)]
        out = bytearray([f])
        for i, v in enumerate(line):
            left = line[i - bpp] if i >= bpp else 0
            up, ul = prev[i], prev[i - bpp] if i >= bpp else 0
            if f == 1: v -= left
            elif f == 2: v -= up
            elif f == 3: v -= (left + up) // 2
            elif f == 4:
                p = left + up - ul
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - ul)
                v -= left if pa <= pb and pa <= pc else up if pb <= pc else ul
            out.append(v & 255)
        rows += out
        prev = bytes(line)
    head = struct.pack(">IIBBBBB", w, h, depth, kind, 0, 0, interlace)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


def read_png(b):
    """This script's own reader (for the real save's pictures): alpha, top row first"""
    i, idat = 8, b""
    while i < len(b):
        n = struct.unpack(">I", b[i:i + 4])[0]
        t, c = b[i + 4:i + 8], b[i + 8:i + 8 + n]
        i += 12 + n
        if t == b"IHDR":
            w, h, _, kind = struct.unpack(">IIBB", c[:10])
        elif t == b"IDAT":
            idat += c
    try:
        from PIL import Image
        im = Image.open(io.BytesIO(b)).convert("RGBA")
        return w, h, [p[3] for p in im.getdata()]
    except ImportError:
        return None


def turn(px, py, f):
    """LocalMap::worldToInteriorMapPosition, from OpenMW's source: the segment and where in it, 0..1, rows from the top"""
    cx, cy = f["c"]
    a = f["a"]
    rx = math.cos(a) * (px - cx) - math.sin(a) * (py - cy) + cx
    ry = math.sin(a) * (px - cx) + math.cos(a) * (py - cy) + cy
    x = math.ceil((rx - f["b"][0]) / SEG) - 1
    y = math.ceil((ry - f["b"][1]) / SEG) - 1
    return x, y, (rx - f["b"][0] - SEG * x) / SEG, 1.0 - (ry - f["b"][1] - SEG * y) / SEG


def explored_at(f, res, spots):
    """OpenMW's LocalMap::updatePlayer reveal round each spot, as its pictures would hold it after a walk past them"""
    tex = {}
    for px, py in spots:
        x, y, u, v = turn(px, py, f)
        r = 0.17 * (res - 1)
        for mx in (-1, 0, 1):
            for my in (-1, 0, 1):
                key = (x + mx, y - my)
                t = tex.setdefault(key, [255] * (res * res))
                for tv in range(res):
                    for tu in range(res):
                        d2 = ((tu + mx * (res - 1)) - u * (res - 1)) ** 2 + ((tv + my * (res - 1)) - v * (res - 1)) ** 2
                        t[tv * res + tu] = min(t[tv * res + tu], int(min(1.0, max(0.0, d2 / (r * r))) * 255))
    return {k: t for k, t in tex.items() if min(t) < 255}


def fog_json(f, res, tex):
    return {"b": f["b"], "a": f["a"], "c": f["c"], "r": res,
            "t": [[x, y, "".join("0123456789abcdef"[(a * 15 + 127) // 255] for a in t)] for (x, y), t in tex.items()]}


def square_of(minx, miny, size, px, py):
    sq = size / N
    return int((py - miny) // sq) * 0 + int((miny + size - py) // sq), int((px - minx) // sq)


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("omwfogcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "omwfogcheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "omwfogcheck_main.o", out / "omwfogcheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "omwfogcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("omwfogcheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("omwfogcheck: did not link\n" + r.stderr[-3000:])
        return 1

    cases, want_png, rooms = [], {}, {}
    # ---- the pictures
    ramp = [(x * 7 + y * 13) % 256 for y in range(32) for x in range(32)]
    pics = {
        "rgba-no-filter": (png(ramp, 32, 32), ramp),
        "rgba-every-filter": (png(ramp, 32, 32, filters=(0, 1, 2, 3, 4)), ramp),
        "grey-alpha-paeth": (png(ramp, 32, 32, kind=4, filters=(4, 3)), ramp),
        "rgba-16-wide": (png(ramp[:16 * 32], 16, 32, filters=(1, 2)), ramp[:16 * 32]),
        "sixteen-bit": (png(ramp, 32, 32, depth=16), None),
        "interlaced": (png(ramp, 32, 32, interlace=1), None),
        "cut-short": (png(ramp, 32, 32)[:120], None),
        "not-a-png": (b"TRUEVISION-XFILE" * 8, None),
    }
    try:
        from PIL import Image
        im = Image.new("RGBA", (32, 32))
        im.putdata([(0, 0, 0, a) for a in ramp])
        b = io.BytesIO()
        im.save(b, "PNG", optimize=True)
        pics["made-by-pil"] = (b.getvalue(), ramp)
    except ImportError:
        pass
    for name, (data, alpha) in pics.items():
        p = out / f"{name}.png"
        p.write_bytes(data)
        cases.append(f"png {p}")
        want_png[str(p)] = (name, alpha)

    # ---- the interiors: a 6000-wide room round (1000, -2000), the player in one corner, explored spots elsewhere
    minx, miny, size = 1000 - 3000.0, -2000 - 3000.0, 6000.0
    feet = (minx + 300, miny + 300)
    spot = (1000 + 1500, -2000 + 1000)
    def room(name, angle, bounds, spots, ours="-", res=32):
        f = {"b": bounds, "a": angle, "c": [(bounds[0] + bounds[2]) / 2, (bounds[1] + bounds[3]) / 2]}
        tex = explored_at(f, res, spots)
        p = out / f"{name}.json"
        p.write_text(json.dumps(fog_json(f, res, tex)))
        cases.append(f"room {name} {p} {minx} {miny} {size} {feet[0]} {feet[1]} {ours}")
    b1 = [1000 - 4100.0, -2000 - 4100.0, 1000 + 4100.0, -2000 + 4100.0]       # one segment and a little
    room("unturned", 0.0, b1, [spot])
    room("turned", 0.7, b1, [spot])
    room("turned-back", -1.8, b1, [spot])
    room("two-segments", 0.4, [1000 - 9000.0, -2000 - 4100.0, 1000 + 9000.0, -2000 + 4100.0], [spot, (1000 - 2500, -2000 + 2000)])
    room("finer-pictures", 0.7, b1, [spot], res=64)
    ours = ["f"] * (N * N)
    ours[5 * N + 20] = "3"                    # a square the game's own map already has explored
    room("ours-stands", 0.7, b1, [spot], ours="".join(ours))

    cf = out / "cases.txt"
    real = []
    if len(sys.argv) > 1:
        real = real_save(Path(sys.argv[1]), out, cases)
    cf.write_text("\n".join(cases) + "\n")
    p = subprocess.run([str(exe), str(cf)], capture_output=True, text=True)
    if p.returncode:
        print("omwfogcheck: the run failed\n" + p.stderr[-2000:])
        return 1
    bad = 0
    def check(ok, what):
        nonlocal bad
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {what}")
    got_room = {}
    real_png = {}
    for ln in p.stdout.splitlines():
        parts = ln.split()
        if parts[0] == "png" and parts[1] in want_png:
            name, alpha = want_png[parts[1]]
            if alpha is None:
                check(parts[2] == "fail", f"picture {name}: turned down")
            else:
                got = [int(parts[4][i:i + 2], 16) for i in range(0, len(parts[4]), 2)] if parts[2] != "fail" else None
                check(got == alpha, f"picture {name}: read square for square")
        elif parts[0] == "png":
            real_png[parts[1]] = parts
        elif parts[0] == "room":
            got_room[parts[1]] = parts
    def fog_of(name):
        parts = got_room.get(name)
        return (parts[2], int(parts[3]), int(parts[4])) if parts and len(parts) == 5 else (None, 1, 0)
    sr, sc = square_of(minx, miny, size, *spot)
    fr, fc = square_of(minx, miny, size, *feet)
    mirror = square_of(minx, miny, size, 1000 - 1500, -2000 - 1000)
    for name, why in [("unturned", "no north turn"), ("turned", "turned 0.7 (as Abanabi)"), ("turned-back", "turned -1.8 (as Abernanit)"),
                      ("two-segments", "two segments wide"), ("finer-pictures", "64-square pictures")]:
        fog, left, trip = fog_of(name)
        if fog is None:
            check(False, f"{name}: no answer")
            continue
        level = lambda r, c: int(fog[r * N + c], 16)
        check(level(sr, sc) <= 2, f"{name} ({why}): explored where OpenMW's map was explored")
        check(level(*mirror) == 15, f"{name}: still fogged across the room, where nobody went")
        clear = sum(int(ch, 16) < 12 for ch in fog)
        check(10 <= clear <= 300, f"{name}: a patch the size OpenMW reveals ({clear} squares)")
        check(level(fr, fc) <= 2, f"{name}: the player's own corner revealed as ever")
        check(left == 0 and trip == 1, f"{name}: the waiting map used up, and saved and read back the same")
    fog, left, trip = fog_of("two-segments")
    if fog:
        r2, c2 = square_of(minx, miny, size, 1000 - 2500, -2000 + 2000)
        check(int(fog[r2 * N + c2], 16) <= 2, "two-segments: the second segment's spot explored too")
    fog, left, trip = fog_of("ours-stands")
    if fog:
        check(int(fog[sr * N + sc], 16) == 15, "ours-stands: OpenMW's map isn't laid over a map the game already has")
        check(int(fog[5 * N + 20], 16) == 3, "ours-stands: the game's own explored square kept")
        check(left == 0, "ours-stands: OpenMW's map of it dropped (never laid over it later)")
    for what in real:
        bad += real_check(what, real_png, got_room, check)
    print("omwfogcheck: PASS" if bad == 0 else f"omwfogcheck: FAIL ({bad})")
    return 0 if bad == 0 else 1


def recs(d):
    o = 0
    while o + 16 <= len(d):
        t, n = struct.unpack_from("<4sI", d, o)
        yield t, d[o + 16:o + 16 + n]
        o += 16 + n


def subs(b):
    o, out = 0, []
    while o + 8 <= len(b):
        t, n = struct.unpack_from("<4sI", b, o)
        out.append((t, b[o + 8:o + 8 + n]))
        o += 8 + n
    return out


def real_save(path, out, cases):
    """Every interior's map pictures in the save, and the player's interior laid onto a room round where they stand"""
    d = path.read_bytes()
    pics, player, here, theirs = [], None, None, {}
    for t, body in recs(d):
        s = subs(body)
        if t == b"PLAY":
            for st, b in s:
                if st == b"POS_" and player is None:
                    player = struct.unpack("<2f", b[:8])
                if st == b"SPAC":
                    here = b.split(b"\0")[0].decode("latin1").lower()
        if t == b"CSTA" and any(st == b"BOUN" for st, _ in s):
            name = s[0][1].split(b"\0")[0].decode("latin1").lower()
            k = dict((st, b) for st, b in s if st in (b"BOUN", b"ANGL", b"CNTR"))
            bounds = list(struct.unpack("<4f", k[b"BOUN"]))
            f = {"b": bounds, "a": struct.unpack("<f", k[b"ANGL"])[0],
                 "c": list(struct.unpack("<2f", k[b"CNTR"])) if b"CNTR" in k else [(bounds[0] + bounds[2]) / 2, (bounds[1] + bounds[3]) / 2]}
            tex = {}
            for st, b in s:
                if st == b"FTEX":
                    p = out / f"real-{len(pics)}.png"
                    p.write_bytes(b[8:])
                    cases.append(f"png {p}")
                    pics.append((str(p), b[8:]))
                    r = read_png(b[8:])
                    if r:
                        tex[struct.unpack("<2i", b[:8])] = r[2]
                        res = r[0]
            theirs[name] = (f, res, tex)
    what = [("pictures", pics)]
    if here in theirs and player:
        f, res, tex = theirs[here]
        p = out / "real-room.json"
        p.write_text(json.dumps(fog_json(f, res, tex)))
        x, y = player
        cases.append(f"room real {p} {x - 3000} {y - 3000} 6000 {x + 2900} {y + 2900} -")
        what.append(("room", (x - 3000, y - 3000, x, y, here)))
    return what


def real_check(what, real_png, got_room, check):
    kind, v = what
    bad = 0
    if kind == "pictures":
        same = sum(1 for p, data in v if p in real_png and real_png[p][2] != "fail" and
                   read_png(data) and [int(real_png[p][4][i:i + 2], 16) for i in range(0, len(real_png[p][4]), 2)] == read_png(data)[2])
        ok = same == len(v)
        check(ok, f"the save's {len(v)} interior map pictures: {same} read the same as PIL reads them")
        bad += not ok
    else:
        minx, miny, x, y, here = v
        fog = got_room.get("real")
        r, c = square_of(minx, miny, 6000.0, x, y)
        ok = bool(fog) and int(fog[2][r * N + c], 16) <= 4
        check(ok, f"the save's player's place in {here}: explored on the game's map (an opposite corner revealed by the test's player)")
        bad += not ok
    return bad


if __name__ == "__main__":
    sys.exit(main())
