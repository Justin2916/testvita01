"""(#41) The converter's model report (tools/convert/modelreport.py), on a made-up sword: a blade and a see-through plane
that adds its light, turned to the eye and scrolled, under a node; each part's lines say what the model holds. And the
report never stops a conversion: an item with no model, a model not in the files, a model that can't be read, no item
of that name. No game data.
    python tools/test/modelreport_check.py
Exit 0 when every rule holds."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "convert"))
import modelreport  # noqa: E402


class FakeNif:
    def __init__(self, blocks, roots):
        self.blocks, self.roots = blocks, roots

    def get(self, i):
        return self.blocks[i] if 0 <= i < len(self.blocks) else None


def sword():
    B = []

    def add(b):
        b["index"] = len(B)
        B.append(b)
        return b["index"]
    pic = add({"type": "NiSourceTexture", "file": "textures\\tx_hopesfire.dds"})
    glow = add({"type": "NiSourceTexture", "file": "textures\\tx_flame_glow.dds"})
    blade_tex = add({"type": "NiTexturingProperty", "apply": 2, "controller": -1,
                     "textures": [{"source": pic, "clamp": 3, "uv_set": 0}]})
    blade_mat = add({"type": "NiMaterialProperty", "controller": -1, "ambient": [1, 1, 1], "diffuse": [1, 1, 1],
                     "emissive": [0, 0, 0], "alpha": 1.0})
    blade_data = add({"type": "NiTriShapeData", "num_vertices": 4, "vertices": [0, 0, 0, 2, 0, 0, 2, 0, 60, 0, 0, 60],
                      "colors": None, "triangles": [0, 1, 2, 0, 2, 3]})
    blade = add({"type": "NiTriShape", "name": "Blade", "flags": 0, "controller": -1, "properties": [blade_tex, blade_mat],
                 "data": blade_data, "skin": -1})
    uv = add({"type": "NiUVController", "next_controller": -1, "frequency": 1.0, "start_time": 0.0, "stop_time": 2.0})
    flip = add({"type": "NiFlipController", "next_controller": -1, "frequency": 1.0, "start_time": 0.0, "stop_time": 1.0,
                "sources": [glow, pic]})
    plane_tex = add({"type": "NiTexturingProperty", "apply": 2, "controller": flip,
                     "textures": [{"source": glow, "clamp": 0, "uv_set": 0}, None, None, None,
                                  {"source": pic, "clamp": 3, "uv_set": 1}]})
    # (blended: source alpha + one, additive; tested greater 10)
    plane_alpha = add({"type": "NiAlphaProperty", "controller": -1, "flags": 1 | (6 << 1) | (0 << 5) | 0x200 | (4 << 10),
                       "threshold": 10})
    zbuf = add({"type": "NiZBufferProperty", "controller": -1, "flags": 1})
    stencil = add({"type": "NiStencilProperty", "controller": -1, "draw_mode": 3})
    plane_data = add({"type": "NiTriStripsData", "num_vertices": 4, "vertices": [-30, 0, 0, 30, 0, 0, 30, 0, 80, -30, 0, 80],
                      "colors": [1, 0.9, 0.7, 0.0] * 2 + [1, 0.9, 0.7, 0.6] * 2, "strips": [[0, 1, 3, 2]]})
    plane = add({"type": "NiTriStrips", "name": "FlamePlane", "flags": 0, "controller": uv,
                 "properties": [plane_tex, plane_alpha, zbuf, stencil], "data": plane_data, "skin": -1})
    bill = add({"type": "NiBillboardNode", "name": "Glow", "flags": 0, "controller": -1, "properties": [],
                "children": [plane], "effects": []})
    hidden = add({"type": "NiTriShape", "name": "Shadow", "flags": 1, "controller": -1, "properties": [],
                  "data": blade_data, "skin": -1})
    root = add({"type": "NiNode", "name": "W_Art_Sword", "flags": 0, "controller": -1, "properties": [],
                "children": [blade, bill, hidden], "effects": []})
    return FakeNif(B, [root])


class Rec:
    def __init__(self, tag, rid, name, model, ench=None):
        self.tag, self.id, self.f = tag, rid, {"FNAM": name, "MODL": model, "ENAM": ench}

    def zstr(self, k):
        return self.f.get(k)


class Arch:
    def __init__(self, files):
        self.files = files

    def exists(self, p):
        return p in self.files

    def read(self, p):
        return self.files[p]

    def loose_path(self, p):        # (the sword as a mod's loose file, as the Vita's converter lays mods over the game)
        return Path("/x/mods/morrowind-optimization-patch/00 Core/Meshes/w/w_art_sword.nif") if "w_art_sword" in p else None


def main():
    bad = 0

    def rule(ok, text, lines=None):
        nonlocal bad
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {text}")
        if not ok and lines:
            print("\n".join("       " + ln for ln in lines))

    lines = modelreport.describe(sword())
    text = "\n".join(lines)
    rule('NiTriShape "Blade": 4 vertices, 2 triangles, 2 x 0 x 60 across' in text, "the blade: its size and triangles",
         lines)
    rule("pictures (apply 2): base=textures\\tx_hopesfire.dds" in text, "the blade's picture", lines)
    rule("material: diffuse [1.0, 1.0, 1.0] ambient [1.0, 1.0, 1.0] emissive [0.0, 0.0, 0.0] alpha 1.0" in text,
         "the blade's colours", lines)
    rule('NiBillboardNode "Glow": 1 children' in text and '  NiTriStrips "FlamePlane": 4 vertices, 2 triangles, '
         '60 x 0 x 80 across, vertex colours (alpha 0.0..0.6)' in text,
         "the plane under its billboard node: size, triangles from its strip, vertex colours' see-through range", lines)
    rule("alpha: blended src alpha + one, tested greater 10" in text, "how the plane is blended (adds its light)", lines)
    rule("glow=textures\\tx_hopesfire.dds uv1" in text and "base=textures\\tx_flame_glow.dds clamped" in text,
         "the plane's pictures by slot, its second texture coordinates and clamping", lines)
    rule("moved by NiUVController (freq 1.0, 0.0..2.0 s)" in text and "changed by NiFlipController (freq 1.0, 0.0..1.0 s) "
         "2 pictures, first textures\\tx_flame_glow.dds" in text, "what moves the plane and flips its pictures", lines)
    rule("depth: test, no writes" in text and "stencil: both sides" in text, "depth and both sides", lines)
    rule('NiTriShape "Shadow" hidden' in text, "a hidden part is listed, marked hidden", lines)
    out = []
    db = {"objects": {1: Rec("WEAP", "almalexia_sword", "Hopesfire", "w\\w_art_sword.nif", "ench_hopesfire"),
                      2: Rec("WEAP", "other_sword", "Some Sword", "w\\w_other.nif"),
                      3: Rec("WEAP", "hopes_copy", "HOPESFIRE ", "w\\missing.nif"),
                      4: Rec("WEAP", "hopes_bad", "hopesfire", "w\\bad.nif"),
                      5: Rec("WEAP", "hopes_none", "Hopesfire", None)}}
    real = modelreport.Nif
    modelreport.Nif = lambda data: sword() if data == b"ok" else real(data)
    try:
        modelreport.report_items(db, Arch({"meshes\\w\\w_art_sword.nif": b"ok", "meshes\\w\\bad.nif": b"not a model"}),
                                 out=out.append)
        none = []
        modelreport.report_items(db, Arch({}), names=("no such sword",), out=none.append)
        broken = []
        modelreport.report_items({"objects": None}, Arch({}), out=broken.append)
    finally:
        modelreport.Nif = real
    text = "\n".join(out)
    rule("model report: Hopesfire (almalexia_sword, WEAP), model w\\w_art_sword.nif, enchantment ench_hopesfire" in text
         and "model report:   read from the mod morrowind-optimization-patch" in text
         and 'model report:     NiTriShape "Blade"' in text, "the item found by its name, any case, where its model came from, the model described",
         out)
    rule("Some Sword" not in text, "other items left out", out)
    rule("model report:   meshes\\w\\missing.nif isn't in Data Files or its archives" in text
         and "model report:   meshes\\w\\bad.nif couldn't be read (" in text
         and "model none" in text, "a model missing, one that can't be read, an item with none: said, no stop", out)
    rule(none == ["model report: no item named no such sword"], "no item of that name: said", none)
    rule(len(broken) == 1 and broken[0].startswith("model report: the items couldn't be looked up"),
         "records that can't be looked at: said, no stop", broken)
    print("modelreport_check: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
