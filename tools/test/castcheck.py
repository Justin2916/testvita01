"""Spells and the player (#45), on the game's own code: tools/test/native/castcheck_main.cpp linked with the PC build's
objects (python tools/test/native/build.py first). Each value is OpenMW's rule worked out by hand here.
    python tools/test/castcheck.py
Exit 0 when every case ends as it should."""
import importlib.util
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)


def lead(far, speed, spell=1200.0, hand=40.0):
    """OpenMW's predictHitPosition for a target going across, half a second past straight ahead (the spell leaves 40 in
    front of the creature, which faces it)"""
    gone = speed * 0.5
    away = (far ** 2 + gone ** 2) ** 0.5
    x, y = gone * (1 - hand / away), far * (1 - hand / away)
    off = 0.0
    for _ in range(2):
        off = speed * 1.25 * (y ** 2 + (x + off) ** 2) ** 0.5 / spell
    return off


# name: (wanted, give or take, a word on why)
WANT = {
    "lead-still": (0.0, 1.0, "a player standing still: aimed at them"),
    "lead-across": (lead(1200, 300), 3.0, "going across, 1200 away: aimed ahead, by 1.25 times their speed"),
    "lead-near": (0.0, 1.0, "within 512: not led"),
    "lead-teleported": (0.0, 1.0, "just put somewhere else: no speed, not led"),
    "lead-sum": (313.2, 0.2, "the flight's time worked out twice"),
    "lead-sum-jumping": (559.0, 0.2, "a jump's speed makes the lead longer ..."),
    "lead-sum-height": (0.0, 0.01, "... and no higher"),
    "cast-attack-wait": (0.0, 0.01, "a creature with no cast of its own: the spell leaves at once"),
    "cast-attack-group": ("Attack1", None, "... as it moves in its first attack"),
    "cast-own-wait": (0.5, 0.01, "one with its own cast: at the cast's mark"),
    "cast-own-group": ("CastTarget", None, "... in its cast"),
    "sound-none": (0.0, 0.001, "no Sound effect: silent"),
    "sound-40": (0.4, 0.001, "40 points: 0.4 of the noise"),
    "sound-130": (1.0, 0.001, "130 points: all of it, no louder"),
    "sound-ended": (0.0, 0.001, "ended: silent again"),
    "sound-script": (0.0, 0.001, "a script's ModCastPenalty: silent"),
    "free-sneaks": (1, 0, "free: Sneak is heard"),
    "free-acts": (1, 0, "free: Ready weapon and Ready magic are heard"),
    "held-stays-up": (1, 0, "paralyzed standing: Sneak doesn't crouch"),
    "held-acts": (0, 0, "paralyzed: no jump, blow, cast, readying or putting away"),
    "held-stays-down": (1, 0, "paralyzed crouching: stays down"),
}


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("castcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "castcheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "castcheck_main.o", out / "castcheck.exe"
    for what, cmd in (("build", ["c++", "-c", str(HERE / "castcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS]),
                      ("link", ["c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)])):
        r = subprocess.run(nb.zig(*cmd), capture_output=True, text=True)
        if r.returncode:
            print(f"castcheck: did not {what}\n" + r.stderr[-3000:])
            return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
    if p.returncode:
        print("castcheck: the run failed\n" + p.stderr[-2000:])
        return 1
    got = dict(ln.split() for ln in p.stdout.splitlines() if len(ln.split()) == 2)
    bad = 0
    for name, (want, within, why) in WANT.items():
        g = got.get(name)
        try:
            ok = g == want if within is None else g is not None and abs(float(g) - want) <= within
        except ValueError:
            ok = False
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {why}" + ("" if ok else f" (wanted {want}, got {g})"))
    print("castcheck: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
