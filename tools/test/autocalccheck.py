"""The autocalc NPCs' spells worked out at launch (#42), against the way before #42. Two changes, each meant to pick
exactly the same: GameData::autoCalcSpells (source/mwmechanics/autocalcspell.cpp) tests the NPC's magicka before the
spell's school (both only pass a spell over), and gameLoad (source/mwworld/esmstore.cpp) works out NPCs alike in
attributes, skills and race once. Made-up game data (magic effects of every school, harmful and not, on skills and
attributes; spells autocalc and not, cheap and dear; races with spells of their own; 1600 autocalc NPCs, many alike as
class, race and level make them) is read by the game's own gameLoad, and every NPC's spells and combat spells must be
what the pick before #42 (tools/test/native/autocalc_before42.cpp) gives, added as the game adds them. The player's
pick too, for 3000 made-up stats. PC build objects first (python tools/test/native/build.py).
    python tools/test/autocalccheck.py"""
import importlib.util
import json
import os
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)

SKILL_EFFECTS, ATTR_EFFECTS = (21, 26, 78, 83, 89), (17, 22, 74, 79, 85)


def make(d: Path):
    rng = random.Random(5)
    effects = {}
    for e in range(0, 120):
        flags = rng.choice([0, 0x10, 0x10, 0x4, 0x8, 0x1000, 0x10 | 0x4])
        effects[str(e)] = {"school": e % 6, "cost": round(rng.uniform(0.5, 30), 2), "flags": flags, "name": f"effect {e}"}
    spells = {}
    for i in range(700):
        effs = []
        for _ in range(rng.randint(1, 3)):
            e = rng.choice([75, 75] + list(SKILL_EFFECTS) + list(ATTR_EFFECTS) + list(range(120)))
            mn = rng.randint(1, 30)
            effs.append({"effect": e, "skill": rng.randint(0, 26) if e in SKILL_EFFECTS else -1,
                         "attribute": rng.randint(0, 7) if e in ATTR_EFFECTS else -1, "min": mn, "max": mn + rng.randint(0, 40),
                         "duration": rng.randint(0, 60), "range": rng.randint(0, 2), "area": rng.choice([0, 0, 5, 20])})
        sid = f"Spell_{i}"            # (ids in capitals: the game keeps an NPC's in lower case)
        spells[sid] = {"id": sid, "name": f"spell {i}", "type": rng.choice([0, 0, 0, 0, 1, 2]),
                       "cost": rng.choice([rng.randint(1, 20), rng.randint(10, 80), rng.randint(40, 250)]), "flags": rng.choice([0, 1, 1, 2, 3, 4, 5, 7]),
                       "order": rng.randint(0, 3000), "effects": effs}
    races = []
    for r, name in enumerate(["Dark Elf", "Nord", "Breton", "High Elf"]):
        races.append({"id": name, "name": name, "desc": "", "skill_bonus": [], "attributes": [[40, 40]] * 8,
                      "playable": 1, "beast": 0, "spells": [f"Spell_{rng.randint(0, 699)}" for _ in range(4)]})
    kinds = [([rng.randint(20, 100) for _ in range(8)], [rng.randint(5, 100) for _ in range(27)],
              rng.choice(["Dark Elf", "Nord", "Breton", "High Elf", "nobody"])) for _ in range(250)]
    actors, base = [], {}
    for i in range(1700):
        at, sk, race = kinds[rng.randrange(len(kinds))] if rng.random() < 0.8 else (
            [rng.randint(20, 100) for _ in range(8)], [rng.randint(5, 100) for _ in range(27)], "Nord")
        own = [f"Spell_{rng.randint(0, 699)}".lower() for _ in range(rng.choice([0, 0, 0, 1, 2]))]
        a = {"id": f"npc_{i}", "name": f"npc {i}", "race": race, "class": "mage", "level": 10, "attributes": at,
             "skills": sk, "spells": own, "autocalc": 0 if i % 17 == 0 else 1, "creature": i % 53 == 0, "worn": [],
             "travel": []}
        actors.append(a)
        base[a["id"]] = own
    (d / "game_actors_0.json").write_text(json.dumps({"actors": actors[:900]}))
    (d / "game_actors_1.json").write_text(json.dumps({"actors": actors[900:]}))
    (d / "game_spells_0.json").write_text(json.dumps({"spells": spells}))
    (d / "game_objects_0.json").write_text(json.dumps({"objects": {}}))
    (d / "game_firstperson_0.json").write_text(json.dumps({"firstperson": {"races": {}, "items": {}}}))
    (d / "game.json").write_text(json.dumps({"cells": [], "globals": {}, "magic_effects": effects, "races": races}))
    return base


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("autocalccheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "autocalccheck"
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for src in ("autocalc_main.cpp", "autocalc_before42.cpp"):
        o = out / (src[:-4] + ".o")
        r = subprocess.run(nb.zig("c++", "-c", str(HERE / src), "-o", str(o), *nb.CXXFLAGS), capture_output=True, text=True)
        if r.returncode:
            print(f"autocalccheck: {src} did not build\n" + r.stderr[-3000:])
            return 1
        objs.append(o)
    exe = out / "autocalccheck.exe"
    r = subprocess.run(nb.zig("c++", *map(str, objs), *map(str, game), *map(str, others), "-o", str(exe)),
                       capture_output=True, text=True)
    if r.returncode:
        print("autocalccheck: did not link\n" + r.stderr[-3000:])
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "data").mkdir()
        base = make(tmp / "data")
        p = subprocess.run([str(exe), str(tmp / "data" / "game.json")], capture_output=True, text=True, timeout=900,
                           cwd=tmp, env={**os.environ, "NATIVE_SD": str(tmp / "sd")})
        log = next(iter(tmp.rglob("log.txt")), None)
        log = log.read_text(errors="replace") if log else ""
    if p.returncode:
        print("autocalccheck: the run failed\n" + p.stderr[-2000:] + p.stdout[-2000:])
        return 1
    wrong, picks, alike_npcs = [], 0, 0
    for line in p.stdout.splitlines():
        if not line.startswith("npc "):
            continue
        nid, spells, combat, old = line[4:].split("|")
        spells, combat, old = [x for x in spells.split(",") if x], [x for x in combat.split(",") if x], [x for x in old.split(",") if x]
        want = list(base.get(nid, []))
        for s in old:
            if s.lower() not in want:
                want.append(s.lower())
        picks += len(old)
        if spells != want:
            wrong.append((nid, spells, want))
    npcs = sum(1 for ln in p.stdout.splitlines() if ln.startswith("npc "))
    pl = re.search(r"player picks (\d+) differ (\d+)", p.stdout)
    tm = re.search(r"npcs (\d+) ms before ([\d.]+) now one by one ([\d.]+)", p.stdout)
    la = re.search(r"autocalc spells for (\d+) NPCs \((\d+) worked out, the rest alike\) in (\d+) ms", log)
    print(f"npcs {npcs}, picks {picks}, wrong {len(wrong)}" + (f": first {wrong[0]}" if wrong else ""))
    print(pl[0] if pl else "player: missing")
    if tm:
        print(f"time for every NPC, the way before #42 {tm[2]} ms, now one by one {tm[3]} ms")
    if la:
        print(f"the load: {la[1]} NPCs, {la[2]} worked out, {la[3]} ms (the log line)")
    rules = [
        ("every autocalc NPC read, with picks", npcs > 1400 and picks > 1000),
        ("... each NPC's spells those the pick before #42 gives, added as the game adds them", not wrong),
        ("... the player's pick the same for 3000 made-up stats", pl is not None and int(pl[1]) > 1000 and pl[2] == "0"),
        ("... NPCs alike worked out once (said in the log)", la is not None and int(la[2]) < int(la[1]) * 0.6),
    ]
    ok = True
    for name, good in rules:
        print(f"  {'ok  ' if good else 'FAIL'} {name}")
        ok &= bool(good)
    print("autocalccheck: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
