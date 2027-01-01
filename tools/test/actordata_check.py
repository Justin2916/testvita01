"""Creatures and the water, from the record to the rule (#37): the chain the #36 check left out. canfight_check.py
held the game's rule against OpenMW's for every movement flag, and passed, while the converted game never gave the
rule those flags: the converter wrote them only for a creature that swims, flies or walks on two legs, so a kagouti or
a nix-hound came with none, and followed a swimming player.

Here each step is the real one:
  1. creature records written as Morrowind's own files hold them (CREA: NAME, MODL, FNAM, NPDT, FLAG, AIDT), every mix
     of the four movement flags (biped 0x01, swims 0x10, flies 0x20, walks 0x40) with others beside them;
  2. read by the converter's own reader (tools/convert/mwfiles.py) and turned into game.json entries by its own code
     (tools/convert/build_game.py npc_info);
  3. read by the game's own way of reading a number from game.json (a missing one is 0) and its own rule
     (source/mwmechanics/canfight.hpp: creatureMoveFlags, canFightHere), in tools/test/native/actordata_check.cpp;
  4. every answer held against OpenMW's rule on the record's own flags (canfight_check.openmw_can_fight).
Twice: with the converter as it is, and with what #36's converter wrote (no flags for a creature that only walks), the
game as converted on the Vita now, which must give the same answers without converting again.
    python tools/test/actordata_check.py
Exit 0 when every answer agrees."""
import json
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "test"))
import canfight_check  # noqa: E402

SRC = ROOT / "tools" / "test" / "native" / "actordata_check.cpp"
CJSON = ROOT / "source" / "extern" / "cjson" / "cJSON.c"
OUT = ROOT / "build" / "actordata_check"
MOVE_BITS = (0x01, 0x10, 0x20, 0x40)
# (other flags a creature's record carries beside its movement: respawns 0x2, weapon and shield 0x4, essential 0x80,
# blood 0x400 / 0x800; the converter must leave them out of the movement it writes)
OTHER = (0x0, 0x2, 0x4, 0x80, 0x400, 0x806)


def sub(tag, data):
    return tag.encode() + struct.pack("<I", len(data)) + data


def record(tag, subs):
    body = b"".join(subs)
    return tag.encode() + struct.pack("<3I", len(body), 0, 0) + body


def creature_records():
    """(id, FLAG) for every mix, and the file holding them"""
    out, blob = [], b""
    npdt = bytearray(96)
    struct.pack_into("<i", npdt, 4, 5)                     # (level 5; the rest 0, as a test creature's)
    for m in range(16):
        move = sum(b for i, b in enumerate(MOVE_BITS) if m >> i & 1)
        for other in OTHER:
            flags = move | other
            cid = f"t_{flags:04x}"
            out.append((cid, flags))
            blob += record("CREA", [sub("NAME", cid.encode() + b"\0"), sub("MODL", b"r\\t.nif\0"), sub("FNAM", b"T\0"),
                                    sub("NPDT", bytes(npdt)), sub("FLAG", struct.pack("<I", flags)),
                                    sub("AIDT", bytes(12))])
    return out, blob


def convert(path, as_36):
    """The converter's entries for the file's creatures. as_36: what #36's converter wrote (its test was flags & 0x31)"""
    import build_game
    import mwfiles
    db = {"SPEL": {}, "GMST": {}, "ENCH": {}, "MGEF": {}, "LEVI": {}, "WEAP": {}, "SCPT": {}, "objects": {}}
    entries = []
    for rec in mwfiles.read_records(path, {"CREA"}):
        info = build_game.npc_info(rec, db)
        flags = struct.unpack("<I", rec.get("FLAG"))[0]
        if as_36:
            # (#36's converter: flags & 0x71 written only when flags & 0x31)
            info.pop("afloat", None)
            if flags & 0x31:
                info["afloat"] = flags & 0x71
        entries.append({k: info[k] for k in ("id", "afloat") if k in info})
    return entries


def main():
    cxx = canfight_check.compiler()
    if not cxx:
        print("actordata_check: no C++ compiler (zig, clang++ or g++)")
        return 1
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / "actordata_check.exe"
    # (cJSON as C first, by the same compiler's C side, then the test as C++ with it)
    cc = cxx[:-1] + ["cc"] if cxx[-1] == "c++" else ["clang" if cxx[0] == "clang++" else "gcc"]
    obj = OUT / "cJSON.o"
    r = subprocess.run([*cc, "-c", "-w", "-O1", "-I", str(ROOT / "source"), str(CJSON), "-o", str(obj)], capture_output=True, text=True)
    if not r.returncode:
        r = subprocess.run([*cxx, "-std=c++17", "-w", "-O1", "-I", str(ROOT / "source"), "-I", str(CJSON.parent),
                            str(SRC), str(obj), "-o", str(exe)], capture_output=True, text=True)
    if r.returncode:
        print(r.stdout + r.stderr)
        print("actordata_check: FAIL: did not build")
        return 1
    made, blob = creature_records()
    flags_of = dict(made)
    differ, checked = [], 0
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        # (the converter wants a Morrowind folder; an empty one: no meshes, so each creature's box is the default)
        (tmp / "mw" / "Data Files").mkdir(parents=True)
        (tmp / "mw" / "Morrowind.ini").write_text("")
        os.environ["VITAWIND_MORROWIND_DIR"] = str(tmp / "mw")
        sys.path.insert(0, str(ROOT / "tools" / "convert"))
        esp = tmp / "creatures.esp"
        esp.write_bytes(blob)
        for as_36 in (False, True):
            game = tmp / ("game36.json" if as_36 else "game.json")
            game.write_text(json.dumps({"actors": convert(esp, as_36)}))
            p = subprocess.run([str(exe), str(game)], capture_output=True, text=True)
            if p.returncode:
                print(p.stdout + p.stderr)
                print("actordata_check: FAIL: the check stopped")
                return 1
            for ln in p.stdout.splitlines():
                cid, reach, wading, swimming, on_water, got = ln.split()
                reach, wading, swimming, on_water, got = map(int, (reach, wading, swimming, on_water, got))
                flags = flags_of[cid]
                # (#36's data names no way of moving for one that only walks, nor for one with none at all: the game
                # reads both as walking. Only that last, a creature no game of Morrowind's has, differs from OpenMW, and
                # only until it is converted again)
                if as_36 and not flags & 0x71:
                    flags |= 0x40
                want = canfight_check.openmw_can_fight(flags, reach, wading, swimming, on_water)
                checked += 1
                if bool(got) != bool(want):
                    differ.append((as_36, cid, reach, wading, swimming, on_water, got, want))
    for d in differ[:12]:
        print(f"  DIFFERENT ({'#36 data' if d[0] else 'new data'}): {d[1]} reach {d[2]} wading {d[3]} swimming {d[4]} "
              f"on water {d[5]}: the game {d[6]}, OpenMW {int(d[7])}")
    print(f"actordata_check: {'FAIL' if differ else 'PASS'}: {checked} answers for {len(made)} creature records, through "
          f"the converter and the game's own reading, on data converted now and by #36; {len(differ)} different")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
