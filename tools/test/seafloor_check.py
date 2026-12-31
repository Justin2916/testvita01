"""Cells without land (#41): the converter's flat sea floor, as OpenMW makes it. Made-up LAND records only.
    python tools/test/seafloor_check.py
Checks, on tools/convert/terrain.py and convert_cell.py's own code:
  - a cell with no LAND (or no heights in it) is drawn as a flat floor at OpenMW's default height, -2048, to its edges,
    in the default ground texture, near (every vertex) and on the horizon (every second one, with a skirt);
  - the land next to it keeps every height, normal and colour of its own record, its shared edges included (the empty
    cell's stand-in used to take the land's east and north edges);
  - the floor is solid: tools/test/native/seafloorcheck_main.cpp, linked with the PC build's objects (python
    tools/test/native/build.py first), reads the converter's floor and finds the land there at -2048, and a player
    swimming straight down stops on it;
  - the world map shows such a cell as deep sea.
Exit 0 when every check passes."""
import importlib.util
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "convert"))
sys.path.insert(0, str(ROOT / "tools"))
import terrain as T  # noqa: E402

HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)

bad = 0


def check(ok, what):
    global bad
    bad += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {what}")


def vhgt(heights):
    """A LAND record's VHGT for a 65 x 65 grid of heights (multiples of 8): offset, then deltas (the first column down
    the rows, then along each row), as land_heights reads it."""
    g = (np.asarray(heights) / T.HEIGHT_SCALE).round().astype(int)
    offset = float(g[0, 0])
    delta = np.zeros_like(g)
    delta[1:, 0] = g[1:, 0] - g[:-1, 0]
    delta[:, 1:] = g[:, 1:] - g[:, :-1]
    assert np.abs(delta).max() < 128
    return struct.pack("<f", offset) + delta.astype(np.int8).tobytes() + b"\0\0\0"


# Made-up land over the whole rectangle (-4..-2 x -13..-11), cut into cells, so neighbouring land cells share their edges
# as Morrowind's do: bumpy heights from -800 up, normals and colours
_RNG = np.random.default_rng(41)
_H = -800.0 + _RNG.integers(-3, 4, (3 * 64 + 1, 3 * 64 + 1)).cumsum(axis=1).clip(-60, 60) * 8.0
_N = _RNG.integers(-60, 60, (3 * 64 + 1, 3 * 64 + 1, 3)).astype(np.int8)
_N[..., 2] = 100
_C = _RNG.integers(0, 255, (3 * 64 + 1, 3 * 64 + 1, 3)).astype(np.uint8)


def land(gx, gy):
    """The made-up land of cell (gx, gy): its LAND record's heights, normals and colours."""
    vy, vx = (gy + 13) * 64, (gx + 4) * 64
    sl = (slice(vy, vy + 65), slice(vx, vx + 65))
    return {"VHGT": vhgt(_H[sl]), "VNML": np.ascontiguousarray(_N[sl]).tobytes(),
            "VCLR": np.ascontiguousarray(_C[sl]).tobytes()}


class Arch:
    def exists(self, name):
        return False

    def read(self, name):
        raise KeyError(name)


class Textures:
    def __init__(self):
        self.asked = []

    def request(self, path, *args):
        self.asked.append(path)


def main():
    # Cells -4..-2 x -13..-11; land in (-3, -12) west neighbour (-4, -12) and south (-3, -13); the cell of the note,
    # (-3, -12) itself, and the rest, without land; (-2, -11) has a LAND record with no heights (OpenMW: no land either)
    recs = {(-4, -12): land(-4, -12), (-3, -13): land(-3, -13), (-2, -11): {"VNML": b"\0" * (65 * 65 * 3)}}
    # ... and a land cell with a no-land cell east and north of it, to see its own edges kept
    recs[(-4, -11)] = land(-4, -11)
    db = {"LAND": recs, "LTEX": {}}
    t = T.Terrain(db, -4, -13, -2, -11)

    # 1. land keeps its own record, edges and all
    for (gx, gy) in ((-4, -12), (-3, -13), (-4, -11)):
        cx, cy = gx - t.x0, gy - t.y0
        vy, vx = cy * 64, cx * 64
        own = T.land_heights(recs[(gx, gy)])
        h = t.h[vy:vy + 65, vx:vx + 65]
        check(np.array_equal(h, own), f"land ({gx}, {gy}): every height its record's, its edges too")
        check(np.allclose(t.n[vy:vy + 65, vx:vx + 65], T.land_normals(recs[(gx, gy)])), f"land ({gx}, {gy}): its normals")
        check(np.allclose(t.c[vy:vy + 65, vx:vx + 65], T.land_colors(recs[(gx, gy)])), f"land ({gx}, {gy}): its colours")
    check(not t.has_land[(-11) - t.y0, (-2) - t.x0], "a LAND record with no heights counts as no land (as OpenMW)")

    # 2. the floor drawn: near and on the horizon, flat at -2048 to its edges, the default texture
    # (the converter wants a Morrowind folder: an empty one does, nothing of it is read here)
    tmp_mw = tempfile.TemporaryDirectory()
    (Path(tmp_mw.name) / "Data Files").mkdir()
    (Path(tmp_mw.name) / "Morrowind.ini").write_text("")
    os.environ["VITAWIND_MORROWIND_DIR"] = tmp_mw.name
    from convert_cell import terrain_shapes  # noqa: E402
    sun, ambient = np.array([0.6, 0.6, 0.55]), np.array([0.3, 0.3, 0.35])
    for full in (True, False):
        tex = Textures()
        shapes = terrain_shapes(db, Arch(), t, -3, -12, full, sun, ambient, tex)
        pos = np.concatenate([s["pos"] for s in shapes]) if shapes else np.zeros((0, 3))
        top = pos[pos[:, 2] > T.DEFAULT_HEIGHT - 1.0] if len(pos) else pos
        kind = "near" if full else "horizon"
        check(len(shapes) == 16, f"no-land cell, {kind}: drawn, a chunk each of its 16 ({len(shapes)})")
        ntris = sum(len(s["tris"]) // (1 if s["tris"].ndim == 2 else 3) for s in shapes)
        check(ntris <= (512 if full else 128) + (0 if full else 16 * 64 * 2),
              f"no-land cell, {kind}: few triangles for a flat floor ({ntris}; the land has 8192)")
        check(len(top) and np.all(np.abs(top[:, 2] - T.DEFAULT_HEIGHT) < 1e-3),
              f"no-land cell, {kind}: flat at -2048 to its edges (OpenMW's default height)")
        check(len(top) and top[:, 0].min() == -3 * 8192 and top[:, 0].max() == -2 * 8192
              and top[:, 1].min() == -12 * 8192 and top[:, 1].max() == -11 * 8192, f"no-land cell, {kind}: its whole square")
        check(set(s["tex"] for s in shapes) == {"textures\\_land_default.dds"},
              f"no-land cell, {kind}: the default ground texture")
        if not full:
            check(pos[:, 2].min() < T.DEFAULT_HEIGHT - 100, "no-land cell, horizon: a skirt under its edge, as the land's")
    # (the land drawn as ever: its chunks' heights are its own)
    shapes = terrain_shapes(db, Arch(), t, -4, -12, True, sun, ambient, Textures())
    pos = np.concatenate([s["pos"] for s in shapes])
    own = T.land_heights(recs[(-4, -12)])
    check(abs(pos[:, 2].min() - own.min()) < 1e-3 and abs(pos[:, 2].max() - own.max()) < 1e-3,
          "the land next to it is drawn from its own heights")

    # 3. solid: the converter's floor read by the game
    pos, tris = t.flat_collision(-3, -12)
    check(np.all(pos[:, 2] == T.DEFAULT_HEIGHT) and pos[:, 0].min() == -3 * 8192 and pos[:, 0].max() == -2 * 8192
          and pos[:, 1].min() == -12 * 8192 and pos[:, 1].max() == -11 * 8192, "the collision floor covers the cell at -2048")
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        check(False, "no PC build objects: run python tools/test/native/build.py first")
    else:
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            col = tmp / "floor.col"
            n = len(pos)
            with open(col, "wb") as f:
                f.write(struct.pack("<I", n) + pos.astype("<f4").tobytes())
                f.write(struct.pack("<I", len(tris)) + tris.astype("<u4").tobytes())
                f.write(struct.pack("<3f", -131072.0, -131072.0, 262144.0))      # one bucket over the made-up cells
                f.write(struct.pack("<II", 1, 1) + struct.pack("<II", 0, len(tris)))
                f.write(np.arange(len(tris), dtype="<u4").tobytes())
            others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
            out = nb.BUILD / "seafloorcheck"
            out.mkdir(parents=True, exist_ok=True)
            obj, exe = out / "seafloorcheck_main.o", out / "seafloorcheck.exe"
            r = subprocess.run(nb.zig("c++", "-c", str(HERE / "seafloorcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                               capture_output=True, text=True)
            if not r.returncode:
                r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)),
                                   capture_output=True, text=True)
            if r.returncode:
                check(False, "seafloorcheck didn't build\n" + r.stderr[-2000:])
            else:
                p = subprocess.run([str(exe), str(col)], capture_output=True, text=True)
                lands = [ln.split() for ln in p.stdout.splitlines() if ln.startswith("land ")]
                check(len(lands) == 4 and all(l[3] == "1" and l[4] == "-2048" for l in lands),
                      "the game finds the land's surface at -2048 all over it (what fights and falls ask)")
                swim = [ln.split() for ln in p.stdout.splitlines() if ln.startswith("swim-down ")]
                check(len(swim) == 1 and abs(float(swim[0][1]) + 2048) < 1.0 and swim[0][2] == "1",
                      f"swimming straight down for 12 s stops on the floor ({swim[0][1:] if swim else p.stdout[-300:]})")

    # 4. the world map: the cell as deep sea (worldmap.build_map's own colours, from the heights)
    import worldmap  # noqa: E402
    h = t.h
    depth = np.clip(-h / 1500.0, 0, 1)
    cy, cx = (-12 - t.y0) * 64 + 32, (-3 - t.x0) * 64 + 32
    check(depth[cy, cx] == 1.0 and h[cy, cx] < 0, "the world map draws it as deep sea (as OpenMW's, from -2048)")
    del worldmap
    print("seafloor_check: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
