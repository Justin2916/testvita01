"""The game data read through the game's own gameLoad (#42), on made-up data: people, objects, dialogue and journal
split into parts as the converter writes them (game_<name>_0.json ...), a part of an object section too (the first
person pieces, gathered into one object). tools/test/native/gameloadcheck_main.cpp, linked with the PC build's objects
(python tools/test/native/build.py first), reads it twice: its JSON parsed in blocks (components/misc/jsonarena.hpp)
as the game does from #42, and as before, every node a malloc. Both must read the same, and every made-up record must
be there. The PC build scribbles over released blocks, so a node used after its section is done with reads wrong.
    python tools/test/gameloadcheck.py
Exit 0 when they agree."""
import importlib.util
import json
import random
import re
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nb", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)

N_ACTORS, N_OBJECTS, N_TOPICS, N_JOURNALS = 900, 1500, 300, 60


def words(rng, n):
    return " ".join(rng.choice(["the", "ash", "Vivec", "guar", "netch", "Hla Oad", "ruins", "\u00e9", "dark", "\"quoted\"",
                                "elf", "path\\to", "Balmora"]) for _ in range(n))


def make(d: Path):
    rng = random.Random(7)
    actors = []
    for i in range(N_ACTORS):
        actors.append({"id": f"npc_{i}", "name": words(rng, 2), "race": rng.choice(["dark elf", "nord", "breton"]),
                       "class": "warrior", "faction": rng.choice(["", "hlaalu", "telvanni"]), "script": "",
                       "rank": rng.randint(0, 9), "female": i % 2, "level": rng.randint(1, 40), "disposition": 50,
                       "attributes": [rng.randint(20, 90) for _ in range(8)],
                       "skills": [rng.randint(5, 70) for _ in range(27)], "health": 100, "fatigue": 200,
                       "gold": rng.randint(0, 500), "fight": 30, "weapon": "", "head": f"b_n_head_{i % 7}",
                       "hair": f"b_n_hair_{i % 5}", "worn": [f"shirt_{i % 3}", "pants_1"], "skel": -1,
                       "spells": [f"spell_{rng.randint(0, 40)}" for _ in range(rng.randint(0, 4))],
                       "travel": [{"cell": "Balmora", "pos": [1.5, 2.5, 3.5], "rot": [0, 0, 1]}] if i % 11 == 0 else []})
    objects = []
    for i in range(N_OBJECTS):
        o = {"id": f"obj_{i}", "type": rng.choice(["weapon", "armor", "misc", "book", "container"]), "name": words(rng, 3),
             "script": "" if i % 9 else f"script_{i}", "weight": round(rng.random() * 30, 2), "value": rng.randint(0, 900),
             "icon": f"m\\tx_{i}.tga"}
        if o["type"] == "book":
            o["text"] = words(rng, 40)
        if o["type"] == "container":
            o["items"] = [[rng.randint(1, 5), f"obj_{rng.randint(0, N_OBJECTS - 1)}"] for _ in range(3)]
        objects.append(o)
    topics = []
    for i in range(N_TOPICS):
        infos = [{"text": words(rng, rng.randint(3, 30)), "disp": rng.randint(0, 100), "actors": [rng.randint(0, 50)],
                  "who": {"id": f"npc_{rng.randint(0, N_ACTORS - 1)}"} if rng.random() < 0.3 else {},
                  "conds": [["2", "some_global", "=", 1.0]] if rng.random() < 0.3 else []} for _ in range(rng.randint(1, 8))]
        topics.append({"name": f"topic {i} {words(rng, 1)}", "type": i % 5, "infos": infos})
    journals = {f"quest_{i}": {"name": f"quest_{i}", "title": words(rng, 2),
                               "entries": [{"index": k * 10, "text": words(rng, 12), "finished": k == 3} for k in range(4)]}
                for i in range(N_JOURNALS)}

    def write(name, data, packed):
        raw = json.dumps(data, separators=(",", ":")).encode()
        if packed:     # (the converter's MWZ1: "MWZ1", the size, zlib)
            raw = b"MWZ1" + len(raw).to_bytes(4, "little") + zlib.compress(raw)
        (d / name).write_bytes(raw)

    def parts(name, items, n):
        k = (len(items) + n - 1) // n
        for p in range(n):
            write(f"game_{name}_{p}.json", {name: items[p * k:(p + 1) * k]}, p % 2 == 0)

    parts("actors", actors, 4)
    k = (len(objects) + 4) // 5
    for p in range(5):     # (objects by id, as the converter writes them)
        write(f"game_objects_{p}.json", {"objects": {o["id"]: o for o in objects[p * k:(p + 1) * k]}}, p % 2 == 1)
    parts("dialogue", topics, 6)
    keys = sorted(journals)
    for p in range(2):
        write(f"game_journal_{p}.json", {"journal": {k: journals[k] for k in keys[p::2]}}, p == 1)
    write("game_gmst.json", {"gmst": {"sWord": "word", "fNumber": 2.5, "iCount": 3}}, False)
    # an object section in parts: gathered into one object again (section's own path)
    write("game_firstperson_0.json", {"firstperson": {"races": {}, "items": {}}}, False)
    write("game_firstperson_1.json", {"firstperson": {"hands": {}}}, True)
    write("game.json", {"cells": [], "globals": {"some_global": {"type": "short", "value": 1}}}, False)
    return {"actors": N_ACTORS, "objects": N_OBJECTS, "topics": N_TOPICS, "journals": N_JOURNALS}


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("gameloadcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "gameloadcheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "gameloadcheck_main.o", out / "gameloadcheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "gameloadcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("gameloadcheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("gameloadcheck: did not link\n" + r.stderr[-3000:])
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        data = tmp / "data"
        data.mkdir()
        want = make(data)
        p = subprocess.run([str(exe), str(data / "game.json")], capture_output=True, text=True, cwd=tmp, timeout=600)
        text = p.stdout
        print("\n".join(ln for ln in text.splitlines() if ln.startswith(("counts", "same", "blocks", "load-ms", "FAIL"))))
        if p.returncode:
            print("gameloadcheck: the run failed\n" + p.stderr[-2000:] + text[-2000:])
            return 1
        dig = (tmp / "digest.txt").read_text(errors="replace") if (tmp / "digest.txt").exists() else ""
    m = re.search(r"counts actors (\d+) objects (\d+) topics (\d+) journals (\d+)", text)
    same = re.search(r"same (\d) bytes (\d+)", text)
    blocks = re.search(r"blocks (\d+) KB as the game does, (\d+) KB as before", text)
    got = dict(zip(("actors", "objects", "topics", "journals"), map(int, m.groups()))) if m else {}
    rules = [
        ("every made-up person, object, topic and journal read (from parts, packed and not)", got == want),
        ("the JSON parsed in blocks as the game does (and not when switched off)",
         blocks is not None and int(blocks.group(1)) > 1000 and int(blocks.group(2)) == 0),
        ("... read the same with the JSON parsed in blocks as with every node a malloc", same is not None and same.group(1) == "1"),
        ("... no text scribbled over (a node used after its section was done with)", "\u00dd" not in dig and "\\xdd" not in dig
         and dig.count("Balmora") > 0),
    ]
    ok = True
    for name, good in rules:
        print(f"  {'ok  ' if good else 'FAIL'} {name}")
        ok &= bool(good)
    print("gameloadcheck: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
