"""What an OpenMW save names that the converted data doesn't hold, for the game to read such saves itself
(source/mwstate/omwsave.cpp): the number each placed object has in its plugin, in the order the converted cells list them, and
the quest stage of every journal entry. Written as data/refnums.bin.

    python tools/convert/refnums.py --data out/vita/world

The file, zlib'd like the rest of the data ('MWZ1', its size): 'MWRN', u32 cells, then for each a u16 length and its file's
name, u32 objects, and a u32 for each: the plugin (0 Morrowind.esm, 1 Tribunal.esm, 2 Bloodmoon.esm, 3 on the plugins
converted with it, VITAWIND_PLUGINS) << 24 | its number, or ffffffff for one that isn't found; then u32 journal entries,
each a u8 length and its id, and an i32 stage; then 'PLUG', u32 plugins and for each a u8 length and its file name, the
names of places 3 on (a save names its plugins by file: this is how the game finds which place each is).
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ess
import esscells
import mwfiles


def write(data, esm=None):
    data = Path(data)
    esm = Path(esm) if esm else mwfiles.DATA_FILES / "Morrowind.esm"
    addons = esscells.data_addons(data, esm)
    # the plugins the data was converted with, so that their own objects (Siege at Firemoth's fort, its people and doors)
    # keep what a save says of them too
    plugins = [mwfiles.game_path(esm.parent, n).name for n in mwfiles.PLUGINS]
    plugins = [n for n in plugins if (esm.parent / n).is_file()]
    world = esscells.World(esm, data, addons + plugins)
    # (the plugins' places are fixed here, whichever of the add-ons this data has)
    place = {n.lower(): k for k, n in enumerate(("Morrowind.esm",) + esscells.ADDONS + tuple(plugins))}
    content = {k: place[n] for k, n in enumerate(world.contents)}
    out, found, missing = [], 0, 0
    for file in sorted(world.paths):
        _, to_mw = world.link(file)
        n = len(world.ours(file))
        name = file.encode()
        keys = []
        for i in range(n):
            key = to_mw.get(i)
            if key is None:
                keys.append(0xFFFFFFFF)
                missing += 1
            else:
                keys.append(content[key >> 24] << 24 | key & 0xFFFFFF)
                found += 1
        out.append(struct.pack("<H", len(name)) + name + struct.pack("<I", n) + struct.pack("<%dI" % n, *keys))
    infos = ess.journal_infos(esm, addons + plugins)
    ents = []
    for info, (_, stage) in sorted(infos.items()):
        b = info.encode("latin-1")
        ents.append(struct.pack("<B", len(b)) + b + struct.pack("<i", stage))
    names = [n.encode("latin-1")[:255] for n in plugins]
    raw = (b"MWRN" + struct.pack("<I", len(out)) + b"".join(out) + struct.pack("<I", len(ents)) + b"".join(ents)
           + b"PLUG" + struct.pack("<I", len(names)) + b"".join(struct.pack("<B", len(n)) + n for n in names))
    path = data / "refnums.bin"
    path.write_bytes(b"MWZ1" + struct.pack("<I", len(raw)) + zlib.compress(raw, 9))
    print(f"  refnums.bin: {found} objects in {len(out)} cells ({missing} without a number), {len(ents)} journal entries, "
          f"{len(plugins)} plugins, {path.stat().st_size / 1024:.0f} KB")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", type=Path, required=True)
    ap.add_argument("--esm", type=Path)
    a = ap.parse_args()
    write(a.data, a.esm)
