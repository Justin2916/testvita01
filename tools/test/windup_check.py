"""(#41, #7) The converter keeps a weapon blow's wind-up marks for the game: tools/convert/actors.py's animation_groups
writes "Attack1hW" (and the slash's, the thrust's, ...) next to each blow: start = min attack, loop start = max attack,
loop stop = min hit (the hit when it has none), stop = hit, which Session::blowWindup holds an NPC's wind-up by and lets
it go from, as OpenMW's AI and character controller do. Made-up text keys in the form of base_anim.nif's; no game data.
Also animlayers.layered: a blow that the overlaid file does again keeps its own marks, none from base_anim.
    python tools/test/windup_check.py
Exit 0 when every rule holds."""
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "convert"))
# (the converter's modules want an install folder: an empty one, as the other converter checks give it)
_TMP_MW = tempfile.TemporaryDirectory()
(Path(_TMP_MW.name) / "Data Files").mkdir()
(Path(_TMP_MW.name) / "Morrowind.ini").write_text("")
os.environ["VITAWIND_MORROWIND_DIR"] = _TMP_MW.name
import actors      # noqa: E402
import animlayers  # noqa: E402


class Nif:
    def __init__(self, keys):
        self.blocks = [{"type": "NiTextKeyExtraData", "keys": keys}]


def blow(group, kind, t, minhit=True, marks=True):
    """A blow's text keys from t on, as base_anim.nif writes them (one key a line)"""
    k = [(t, f"{group}: {kind} Start")]
    if marks:
        k += [(t + 0.1, f"{group}: {kind} Min Attack"), (t + 0.4, f"{group}: {kind} Max Attack")]
    if minhit:
        k.append((t + 0.45, f"{group}: {kind} Min Hit"))
    k += [(t + 0.5, f"{group}: {kind} Hit"), (t + 0.6, f"{group}: {kind} Small Follow Start"),
          (t + 0.8, f"{group}: {kind} Small Follow Stop"), (t + 0.6, f"{group}: {kind} Medium Follow Start"),
          (t + 1.0, f"{group}: {kind} Medium Follow Stop"), (t + 0.6, f"{group}: {kind} Large Follow Start"),
          (t + 1.5, f"{group}: {kind} Large Follow Stop")]
    return k


def main():
    bad = 0

    def rule(ok, text):
        nonlocal bad
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {text}")

    keys = (blow("WeaponOneHand", "Chop", 10.0) + blow("WeaponOneHand", "Slash", 20.0, minhit=False)
            + blow("WeaponOneHand", "Thrust", 30.0, marks=False) + blow("WeaponTwoHand", "Chop", 40.0)
            + [(50.0, "Idle: Start"), (52.0, "Idle: Stop")])
    # (one key holding several lines, as some of the game's do)
    keys.append((60.0, "HandToHand: Chop Start\r\nHandToHand: Chop Min Attack"))
    keys += [(60.4, "HandToHand: Chop Max Attack"), (60.5, "HandToHand: Chop Hit"), (61.5, "HandToHand: Chop Large Follow Stop")]
    g = {x["name"]: x for x in actors.animation_groups(Nif(keys))}
    w = g.get("Attack1hW")
    rule(w is not None and (w["start"], w["loop_start"], w["loop_stop"], w["stop"]) == (10.1, 10.4, 10.45, 10.5),
         f"the chop's marks: min attack, max attack, min hit, hit ({w and (w['start'], w['loop_start'], w['loop_stop'], w['stop'])})")
    b = g.get("Attack1h")
    rule(b is not None and (b["start"], b["loop_start"], b["stop"]) == (10.0, 10.5, 11.5),
         "the blow itself as it was: its start, the hit as its loop, the large follow-through's stop")
    w = g.get("Attack1hSlW")
    rule(w is not None and w["loop_stop"] == w["stop"] == 20.5,
         "a blow with no min hit mark: the hit in its place (OpenMW then skips toward the hit itself)")
    rule("Attack1hThW" not in g and "Attack1hTh" in g, "a blow with no min / max attack marks: no wind-up group, the blow kept")
    rule("Attack2cW" in g and "AttackHHW" in g, "the two-handed blow's and the fists' (a key of several lines) too")
    rule(all(len(n) <= 15 for n in g), f"every name fits the game's 15 characters (longest {max(map(len, g))})")
    rule(all(x["start"] <= x["loop_start"] <= x["loop_stop"] <= x["stop"] for x in g.values() if x["name"].endswith("W")),
         "each wind-up group's marks in order")
    # (out of order: max attack before min attack, as a broken mod's file might have it)
    odd = [(0.0, "WeaponOneHand: Chop Start"), (0.4, "WeaponOneHand: Chop Min Attack"), (0.1, "WeaponOneHand: Chop Max Attack"),
           (0.5, "WeaponOneHand: Chop Hit"), (1.5, "WeaponOneHand: Chop Large Follow Stop")]
    g2 = {x["name"] for x in actors.animation_groups(Nif(odd))}
    rule("Attack1h" in g2 and "Attack1hW" not in g2, "marks out of order: no wind-up group (the game plays the blow through)")

    # animlayers.layered: base_anim's groups under a file of its own (a biped creature re-doing the chop)
    base = Nif(keys)
    over = Nif(blow("WeaponOneHand", "Chop", 5.0, marks=False) + [(1.0, "Idle: Start"), (2.0, "Idle: Stop")])
    real = animlayers.skeleton_export
    animlayers.skeleton_export = lambda nif, groups: {"bones": [], "tracks": [], "index": {}, "groups": list(groups)}
    try:
        names = [x["name"] for x in animlayers.layered(base, over)["groups"]]
    finally:
        animlayers.skeleton_export = real
    rule("Attack1h" in names and "Attack1hW" not in names and "Attack1hSlW" in names and "Attack2cW" in names,
         "layered: the overlaid file's own chop keeps no marks from base_anim; base_anim's other blows keep theirs")
    print("windup_check: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
