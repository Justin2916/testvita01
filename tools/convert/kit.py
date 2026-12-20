"""What a cell process (crew.py) needs of the game, prepared once by the main one. Loading the game for itself took each 1.9 GB
before its first cell: all the records (600 MB), every skeleton with its animations (610) and the whole world's land (600), of
which a cell asks for its own record and its neighbours', the skeletons' bones and one corner of the land.

    write(folder, db, conv, terrain)      the main process, once
    conv, terrain = load(folder, textures)      each cell process
"""
import pickle
from collections import OrderedDict
from pathlib import Path

import numpy as np

# The records a cell asks for by type; the cells themselves are read one by one (Cells)
PARTS = ("objects", "SCPT", "GLOB", "GMST", "CLAS", "RACE", "SPEL", "SKIL", "FACT", "LTEX", "LEVC", "LEVI", "MGEF", "REGN", "BSGN",
         "SOUN")
LAND = ("h", "n", "c", "tiles", "has_land")
# How much of the models' files is kept parsed (Models; parsed they are some thirty times that), in a cell process and in the
# main one
MODELS_KEPT = 4 << 20
MODELS_KEPT_MAIN = 64 << 20


class Cells:
    """db["CELL"] from a file, a record at a time."""

    def __init__(self, path, where, keep=64):
        self.f, self.where, self.kept, self.keep = open(path, "rb"), where, OrderedDict(), keep

    def __contains__(self, key):
        return key in self.where

    def __iter__(self):
        return iter(self.where)

    def __getitem__(self, key):
        if key not in self.kept:
            at, size = self.where[key]
            self.f.seek(at)
            self.kept[key] = pickle.loads(self.f.read(size))
            while len(self.kept) > self.keep:
                self.kept.popitem(last=False)
        self.kept.move_to_end(key)
        return self.kept[key]

    def get(self, key, other=None):
        return self[key] if key in self.where else other


def write(folder, db, conv, terrain):
    import npc
    import particles
    from particles import animated_collision_objects, scripted_group_objects
    particles.know_effects(db["effects"])
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    where = {}
    with open(folder / "cells.bin", "wb") as f:
        for key, rec in db["CELL"].items():
            blob = pickle.dumps(rec, pickle.HIGHEST_PROTOCOL)
            where[key] = (f.tell(), len(blob))
            f.write(blob)
    for name in LAND:
        np.save(folder / f"land_{name}.npy", getattr(terrain, name))
    paths = sorted(conv.skel_index, key=conv.skel_index.get)
    kit = {"db": {k: db[k] for k in PARTS}, "where": where,
           "land": (terrain.x0, terrain.y0, terrain.nx, terrain.ny, terrain.origin),
           # (a mesh is tied to its bones by their names alone, and a person dressed on their pose: npc.py, actors.actor_mesh)
           "bones": [(path, conv.skeletons[k]["index"], conv.npcs.skeleton(path) if "base_anim" in path else None)
                     for k, path in enumerate(paths)],
           "found": {k: getattr(conv, k) for k in ("dynamic", "world_fx", "toggled", "anim_col", "water_scripts", "code_hash")},
           "played": (animated_collision_objects(db, conv.arch), scripted_group_objects(db)),
           "tables": (npc.glows(db["effects"]), particles._BOLTS, particles._SPELL_VFX)}
    (folder / "kit.bin").write_bytes(pickle.dumps(kit, pickle.HIGHEST_PROTOCOL))


def load(folder, arch, textures):
    import mwfiles
    import npc
    import particles
    from convert_cell import Converter
    from terrain import Terrain
    folder = Path(folder)
    kit = pickle.loads((folder / "kit.bin").read_bytes())
    db = dict(kit["db"], CELL=Cells(folder / "cells.bin", kit["where"]))
    particles._ANIMATED_COLLISION[id(db)], particles._SCRIPTED_GROUPS[id(db)] = kit["played"]
    npc._glows, particles._BOLTS, particles._SPELL_VFX = kit["tables"]
    # (a table missing here would have the process read the whole game for it, a gigabyte: it says so)
    read_game = mwfiles.read_game

    def told(wanted=None):
        print(f"  a cell process reads the whole game for {wanted}: kit.py should hold that", flush=True)
        return read_game(wanted)
    mwfiles.read_game = told
    conv = Converter(db, arch, textures, kit)
    terrain = Terrain.__new__(Terrain)
    terrain.x0, terrain.y0, terrain.nx, terrain.ny, terrain.origin = kit["land"]
    for name in LAND:
        # (mapped, not read: the pages the cells look at are in memory once, whatever the number of processes)
        setattr(terrain, name, np.load(folder / f"land_{name}.npy", mmap_mode="r"))
    return conv, terrain


def land_back(folder, terrain):
    """The land the main process let go of while the others worked (level.parallel_cells), in its memory again."""
    for name in LAND:
        setattr(terrain, name, np.load(Path(folder) / f"land_{name}.npy"))


def remove(folder):
    for p in Path(folder).glob("*"):
        try:
            p.unlink()
        except OSError:
            pass                           # (Windows: still mapped by a process on its way out; the next run writes over it)


class Models:
    """Parsed models by name, those asked for longest ago let go once their files come to `limit` bytes."""

    def __init__(self, limit):
        self.limit, self.size, self.kept = limit, 0, OrderedDict()

    def __contains__(self, key):
        return key in self.kept

    def __getitem__(self, key):
        self.kept.move_to_end(key)
        return self.kept[key][0]

    def clear(self):
        self.size, self.kept = 0, OrderedDict()

    def put(self, key, model, size):
        self.kept[key] = (model, size)
        self.size += size
        while self.size > self.limit and len(self.kept) > 1:
            self.size -= self.kept.popitem(last=False)[1][1]
        return model
