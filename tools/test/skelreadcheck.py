"""Skeleton files read as the Vita reads them (#42): made-up skeletons written by the converter's own writer
(tools/convert/actors.py write_skeletons) and packed as it packs them (tools/convert/crew.py compress), then read by
skeletonsLoadInto (source/mwrender/animation.cpp: rotation keys 64 at a time now, one at a time before) through the
Vita's packed-file stream (source/components/files/zfile.cpp built with ZFILE_STREAMS_TEST). Every bone, key, group and
sound key must come back as written (rotations as the game keeps them: 16-bit parts of 32767). Tracks of 0, 1, 63, 64,
65 and thousands of keys; the PC build's objects first (python tools/test/native/build.py).
    python tools/test/skelreadcheck.py"""
import importlib.util
import os
import random
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
sys.path.insert(0, str(ROOT / "tools" / "convert"))
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)


def f32(v):
    return struct.unpack("<f", struct.pack("<f", v))[0]


def part(v):
    v = f32(max(-1.0, min(1.0, f32(v))) * 32767.0)                 # (in single precision, as the game multiplies)
    return int(v + 0.5) if v >= 0 else -int(-v + 0.5)         # (lroundf: halves away from zero)


def skeletons(rng):
    out = []
    for s in range(3):
        bones = [{"name": f"Bip01 Bone{b}", "parent": b - 1, "rest": [rng.uniform(-50, 50) for _ in range(12)]}
                 for b in range(40)]
        tracks = []
        for t, n in enumerate([0, 1, 63, 64, 65, 127, 128, 129, 5000, rng.randint(200, 3000), 7, 300]):
            rot = []
            for k in range(n):
                q = [rng.uniform(-1.2, 1.2) for _ in range(4)]          # (past 1: the game clamps them)
                rot.append((k / 30.0, q))
            trans = [(k / 15.0, [rng.uniform(-100, 100) for _ in range(3)]) for k in range(rng.randint(0, 90))]
            scale = [(k / 10.0, [rng.uniform(0.5, 2)]) for k in range(rng.randint(0, 5))]
            tracks.append({"bone": t, "rot": rot, "trans": trans, "scale": scale})
        groups = [{"name": nm, "start": i * 2.0, "loop_start": i * 2.0 + 0.1, "loop_stop": i * 2.0 + 1.9, "stop": i * 2.0 + 2}
                  for i, nm in enumerate(["Idle", "Idle2", "WalkForward", "Hit1"])]
        sounds = [(i * 0.5, f"FootLeft{i}") for i in range(s * 3)]
        out.append({"bones": bones, "tracks": tracks, "groups": groups, "sounds": sounds})
    return out


def expected(sks):
    lines = []
    g6 = lambda v: f"{f32(v):.6g}"
    for sk in sks:
        lines.append(f"skeleton {len(sk['bones'])} bones {len(sk['tracks'])} tracks {len(sk['groups'])} groups "
                     f"{len(sk['sounds'])} sounds")
        for b in sk["bones"]:
            lines.append(f"b {b['name']} {b['parent']} {g6(b['rest'][11])}")
        for t in sk["tracks"]:
            lines.append(f"t {t['bone']} {len(t['rot'])} {len(t['trans'])} {len(t['scale'])}")
            lines += [f"r {g6(tm)} {part(q[0])} {part(q[1])} {part(q[2])} {part(q[3])}" for tm, q in t["rot"]]
            lines += [f"v {g6(tm)} {g6(v[0])} {g6(v[1])} {g6(v[2])}" for tm, v in t["trans"]]
            lines += [f"s {g6(tm)} {g6(v[0])}" for tm, v in t["scale"]]
        lines += [f"g {g['name']} {g6(g['start'])} {g6(g['stop'])}" for g in sk["groups"]]
        lines += [f"k {g6(tm)} {snd}" for tm, snd in sk["sounds"]]
    return lines


def main():
    # (the converter's modules look for a Morrowind folder when imported: an empty made-up one, as seafloor_check)
    tmp_mw = tempfile.TemporaryDirectory()
    (Path(tmp_mw.name) / "Data Files").mkdir()
    (Path(tmp_mw.name) / "Morrowind.ini").write_text("")
    os.environ["VITAWIND_MORROWIND_DIR"] = tmp_mw.name
    from actors import write_skeletons
    from crew import compress
    objdir = nb.BUILD / "obj"
    game = [p for p in sorted((objdir / "game").rglob("*.o")) if p.name != "zfile.o"]
    if not game:
        print("skelreadcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "skelreadcheck"
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for src, name, extra in ((HERE / "skelread_main.cpp", "main.o", []),
                             (ROOT / "source/components/files/zfile.cpp", "zfile_streams.o", ["-DZFILE_STREAMS_TEST"])):
        o = out / name
        r = subprocess.run(nb.zig("c++", "-c", str(src), "-o", str(o), *extra, *nb.CXXFLAGS), capture_output=True, text=True)
        if r.returncode:
            print(f"skelreadcheck: {src.name} did not build\n" + r.stderr[-3000:])
            return 1
        objs.append(o)
    exe = out / "skelreadcheck.exe"
    r = subprocess.run(nb.zig("c++", *map(str, objs), *map(str, game), *map(str, others), "-o", str(exe)),
                       capture_output=True, text=True)
    if r.returncode:
        print("skelreadcheck: did not link\n" + r.stderr[-3000:])
        return 1
    sks = skeletons(random.Random(7))
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "skel_0.skl"
        write_skeletons(path, sks)
        compress(path)
        packed = path.read_bytes()[:4] == b"MWZ1"
        p = subprocess.run([str(exe), str(path)], capture_output=True, text=True, timeout=600)
    got = p.stdout.strip().split("\n")
    want = expected(sks)
    differ = [(i, a, b) for i, (a, b) in enumerate(zip(got, want)) if a != b]
    print(f"lines {len(got)} of {len(want)}, differ {len(differ)}" + (f": first {differ[0]}" if differ else ""))
    keys = sum(len(t["rot"]) for sk in sks for t in sk["tracks"])
    rules = [
        ("the file packed as the converter packs it", packed),
        (f"read through the Vita's stream: {len(sks)} skeletons, {keys} rotation keys", p.returncode == 0),
        ("... every bone, key, group and sound key as written", p.returncode == 0 and len(got) == len(want) and not differ),
    ]
    ok = True
    for name, good in rules:
        print(f"  {'ok  ' if good else 'FAIL'} {name}")
        ok &= bool(good)
    print("skelreadcheck: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
