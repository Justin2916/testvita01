"""(#41) An item's model described in the converter's log, part by part: informational only, nothing converted changes.

#40's play notes found Hopesfire (Almalexia's sword, Tribunal) drawn with wide beige see-through planes round its blade
that OpenMW doesn't show. Its model isn't to hand away from the game's files, so the converter, which has them, writes
what the model holds: each part's size, picture, how it is blended (the NiAlphaProperty's factors and test), its colours
and see-through amount, whether it is drawn on both sides or writes depth, the controllers that move or change it
(scrolling, flipping pictures, fading, hiding), and the nodes it hangs from (a billboard turns to the eye). Its lines in
the log begin "model report:".

level.py calls report_items(db, arch) once a conversion, for the items named in REPORT_NAMES (a weapon's name as the
game shows it, any case).
"""
from pathlib import Path

from nif import Nif

REPORT_NAMES = ("hopesfire",)
MAX_LINES = 200                  # (a model of a thousand parts doesn't fill the log)

# The NiAlphaProperty's blend factors (bits 1-4 source, 5-8 destination) and test functions (bits 10-12), by number
BLEND = ("one", "zero", "src colour", "1-src colour", "dst colour", "1-dst colour", "src alpha", "1-src alpha",
         "dst alpha", "1-dst alpha", "src alpha saturate")
TEST = ("always", "less", "equal", "less or equal", "greater", "not equal", "greater or equal", "never")
# The NiTexturingProperty's pictures, by slot
SLOTS = ("base", "dark", "detail", "gloss", "glow", "bump", "decal")


def _r(v, n=2):
    return [round(float(x), n) for x in v]


def _controllers(nif, b):
    out, c, seen = [], nif.get(b.get("controller", -1)), set()
    while c is not None and c["index"] not in seen:
        seen.add(c["index"])
        t = c["type"]
        extra = ""
        if t == "NiFlipController":
            files = [nif.get(s) for s in c.get("sources", [])]
            extra = f" {len(files)} pictures, first {next((f.get('file') for f in files if f and f.get('file')), '?')}"
        out.append(f"{t} (freq {round(c.get('frequency', 1.0), 2)}, {round(c.get('start_time', 0.0), 2)}.."
                   f"{round(c.get('stop_time', 0.0), 2)} s){extra}")
        c = nif.get(c.get("next_controller", -1))
    return out


def _property(nif, p):
    t = p["type"]
    if t == "NiAlphaProperty":
        f = p["flags"]
        parts = []
        if f & 1:
            parts.append(f"blended {BLEND[(f >> 1) & 15] if ((f >> 1) & 15) < len(BLEND) else (f >> 1) & 15} + "
                         f"{BLEND[(f >> 5) & 15] if ((f >> 5) & 15) < len(BLEND) else (f >> 5) & 15}")
        if f & 0x200:
            parts.append(f"tested {TEST[(f >> 10) & 7]} {p['threshold']}")
        if f & 0x2000:
            parts.append("no sorting")
        return "alpha: " + (", ".join(parts) or "off") + f" (flags {f:#06x})"
    if t == "NiMaterialProperty":
        return (f"material: diffuse {_r(p['diffuse'])} ambient {_r(p['ambient'])} emissive {_r(p['emissive'])} "
                f"alpha {round(p['alpha'], 3)}")
    if t == "NiTexturingProperty":
        pics = []
        for k, d in enumerate(p["textures"]):
            if d:
                src = nif.get(d["source"])
                name = src.get("file") if src else None
                pics.append(f"{SLOTS[k] if k < len(SLOTS) else k}={name or 'inside the model'}"
                            f"{' uv' + str(d['uv_set']) if d['uv_set'] else ''}{' clamped' if d['clamp'] != 3 else ''}")
        return f"pictures (apply {p['apply']}): " + (", ".join(pics) or "none")
    if t == "NiVertexColorProperty":
        return f"vertex colours: mode {p['vertex_mode']}, lighting {p['lighting_mode']}"
    if t == "NiStencilProperty":
        return f"stencil: {'both sides' if p['draw_mode'] == 3 else 'draw mode ' + str(p['draw_mode'])}"
    if t == "NiZBufferProperty":
        return f"depth: {'test' if p['flags'] & 1 else 'no test'}, {'writes' if p['flags'] & 2 else 'no writes'}"
    if t == "NiWireframeProperty":
        return "wireframe"
    if t in ("NiSpecularProperty", "NiDitherProperty", "NiShadeProperty"):
        return f"{t[2:-8].lower()}: {'on' if p.get('flags', 0) & 1 else 'off'}"
    return t


def describe(nif):
    """The model's parts, one line each and its properties' lines after it: [str]"""
    lines = []

    def walk(idx, depth, path, seen):
        b = nif.get(idx)
        if b is None or idx in seen or len(lines) >= MAX_LINES:
            return
        seen = seen | {idx}
        t = b["type"]
        name = b.get("name") or "-"
        hidden = " hidden" if b.get("flags", 0) & 1 else ""
        ctrls = _controllers(nif, b)
        pad = "  " * depth
        if "data" in b and t not in ("NiNode",) and b.get("data", -1) >= 0 and nif.get(b["data"]) is not None \
                and "num_vertices" in nif.get(b["data"]):
            d = nif.get(b["data"])
            if d.get("triangles") is not None:
                tris = len(d["triangles"]) // 3
            elif d.get("strips") is not None:
                tris = sum(max(0, len(st) - 2) for st in d["strips"])
            else:
                tris = "-"                      # (particles: their quads are made as they're drawn)
            cols = d.get("colors")
            col = ""
            if cols:
                alphas = cols[3::4]
                col = f", vertex colours (alpha {round(min(alphas), 2)}..{round(max(alphas), 2)})"
            verts = d.get("vertices") or []
            size = ""
            if verts:
                xs, ys, zs = verts[0::3], verts[1::3], verts[2::3]
                size = f", {round(max(xs) - min(xs))} x {round(max(ys) - min(ys))} x {round(max(zs) - min(zs))} across"
            lines.append(f"{pad}{t} \"{name}\"{hidden}: {d['num_vertices']} vertices, {tris} triangles{size}{col}"
                         f"{', skinned' if b.get('skin', -1) >= 0 else ''}")
        else:
            lines.append(f"{pad}{t} \"{name}\"{hidden}" + (f": {len(b.get('children', []))} children"
                                                           if "children" in b else ""))
        for c in ctrls:
            lines.append(f"{pad}  moved by {c}")
        for pi in b.get("properties", []):
            p = nif.get(pi)
            if p is not None:
                lines.append(f"{pad}  {_property(nif, p)}")
                for c in _controllers(nif, p):
                    lines.append(f"{pad}    changed by {c}")
        for e in b.get("effects", []):
            eb = nif.get(e)
            if eb is not None:
                lines.append(f"{pad}  effect {eb['type']} \"{eb.get('name') or '-'}\"")
        for c in b.get("children", []):
            walk(c, depth + 1, path + [name], seen)

    for r in nif.roots:
        walk(r, 0, [], frozenset())
    if len(lines) >= MAX_LINES:
        lines.append(f"(the first {MAX_LINES} lines only)")
    return lines


def _source(arch, path):
    """Where the model was read from: a mod laid over the game (its folder's name), Data Files' loose files, or an
    archive (the converter's lookup order: mwfiles.Archives.read)"""
    try:
        loose = arch.loose_path(path) if hasattr(arch, "loose_path") else None
        if loose is not None:
            parts = [x.lower() for x in Path(loose).parts]
            mod = next((Path(loose).parts[k + 1] for k, x in enumerate(parts[:-1]) if x == "mods"), None)
            return f"the mod {mod}" if mod else "a loose file in Data Files"
        name = path.lower().replace("/", "\\")
        for b in reversed(getattr(arch, "bsas", [])):
            if name in b.files:
                return Path(getattr(b, "path", "an archive")).name
    except Exception:
        pass
    return "the game's files"


def report_items(db, arch, names=REPORT_NAMES, out=print):
    """The models of the items whose names are in names, described in the log. Never stops a conversion"""
    want = {n.lower() for n in names}
    try:
        found = [r for r in db["objects"].values() if r.tag in ("WEAP", "ARMO", "CLOT", "MISC")
                 and (r.zstr("FNAM") or "").strip().lower() in want]
    except Exception as e:                      # (a record that can't be read: no report, the conversion goes on)
        out(f"model report: the items couldn't be looked up ({e})")
        return
    if not found:
        out(f"model report: no item named {', '.join(sorted(want))}")
    for rec in found:
        model = (rec.zstr("MODL") or "").strip()
        path = ("meshes\\" + model).lower() if model else ""
        out(f"model report: {rec.zstr('FNAM')} ({rec.id}, {rec.tag}), model {model or 'none'}, "
            f"enchantment {rec.zstr('ENAM') or 'none'}")
        if not path:
            continue
        try:
            if not arch.exists(path):
                out(f"model report:   {path} isn't in Data Files or its archives")
                continue
            out(f"model report:   read from {_source(arch, path)}")
            for ln in describe(Nif(arch.read(path))):
                out(f"model report:   {ln}")
        except Exception as e:
            out(f"model report:   {path} couldn't be read ({type(e).__name__}: {e})")
