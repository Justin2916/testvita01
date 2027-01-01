"""The fight's AI frame by frame (#40), on the game's own code: tools/test/native/combatcheck_main.cpp linked with the PC
build's objects (python tools/test/native/build.py first) runs Session::combatUpdate and actorGravity over a made-up
shore, 31 actors (fish, dreugh, land creatures, fliers, a biped, people, a guard, a follower), the player going a set way
through it for 72 seconds: on land, wading, swimming, levitating over the sea and the land, walking on the water, up on a
ledge and behind a wall. Two bandits swing a fast dagger and a slow hammer (#40: the weapon's speed). A second run adds
two archers, one out of arrows (#40: a levitating player out of reach of all but the one with arrows); in a run of
their own, since more actors throw everyone's dice differently. A third (#41, #7) gives the bandits' blows their wind-up
marks: OpenMW's AI holds each wind-up by the blow's strength and lets it go toward the hit from a point the strength sets.
    python tools/test/combatcheck.py                    # the rules below
    python tools/test/combatcheck.py --write T.txt      # ... and the whole trace written to T.txt
    python tools/test/combatcheck.py --against T.txt    # ... and the trace compared with T.txt, line by line
A speed-up must leave the trace as it was: take it with --write from the code before the change, then --against after.
(A change to how they fight changes the trace: the rules say whether it is the change wanted.)
Exit 0 when every rule holds (and the trace matches, with --against)."""
import importlib.util
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)

LINE = re.compile(r"(\d+) (\S+) ai (\d) flee (\d) foe (-?\d+) at (\S+) (\S+) (\S+) rot \S+ hit (\S+) atk \S+ swung (\d) hp (\S+) anim (-?\d+) (\S+)")
FPS = 30


def build_and_run(*args):
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("combatcheck: no PC build objects: run python tools/test/native/build.py first")
        return None
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "combatcheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "combatcheck_main.o", out / "combatcheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "combatcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("combatcheck: did not build\n" + r.stderr[-3000:])
        return None
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("combatcheck: did not link\n" + r.stderr[-3000:])
        return None
    p = subprocess.run([str(exe), *args], capture_output=True, text=True)
    if p.returncode:
        print("combatcheck: the run failed\n" + p.stderr[-2000:])
        return None
    return p


BLOW = re.compile(r"blow (\d+) (\S+) windup (\S+) rate (\S+) next (\S+)")
STRENGTH = re.compile(r"blow (\d+) (\S+) windup (\S+) rate (\S+) next (\S+) strength (\S+) release (\S+)")
RELEASE = re.compile(r"release (\d+) (\S+) late (\S+) at (\S+) in (\S+)")
# (the "windup" run's marks into the 1.5 s blow: combatcheck_main.cpp's kMinAttack, kMaxAttack, kMinHit; the hit 0.5)
MIN_ATTACK, MAX_ATTACK, MIN_HIT = 0.1, 0.4, 0.45
# (the bandits' made-up skeleton: Attack1h, Attack1hSl, Attack1hTh, 1.5 s long, the blow landing at 0.5; combatcheck_main.cpp)
BANDITS = {"bandit_dagger": 2.5, "bandit_hammer": 0.9}
ATTACK_GROUPS, ATTACK_LEN, ATTACK_HIT = tuple(range(5, 14)), 1.5, 0.5   # (with their follow-throughs, M and S)


def states(stdout):
    """{(frame, id): (ai, flee, foe, x, y, z, hit, swung, hp, group, at)}"""
    got = {}
    for ln in stdout.splitlines():
        m = LINE.match(ln)
        if m:
            f, who, ai, flee, foe, x, y, z, hit, swung, hp, group, at = m.groups()
            got[(int(f), who)] = (int(ai), int(flee), int(foe), float(x), float(y), float(z), float(hit), int(swung), float(hp),
                                  int(group), float(at))
    return got


def blows(stdout):
    """[(frame, id, windup, rate, next)]: each blow as it began"""
    return [(int(m[1]), m[2], float(m[3]), float(m[4]), float(m[5])) for m in BLOW.finditer(stdout)]


def fighting(got, who, t0, t1):
    """The share of the frames from t0 to t1 s that `who` was in a fight with the player"""
    fr = [v[0] for (f, w), v in got.items() if w == who and t0 * FPS <= f < t1 * FPS]
    return sum(fr) / len(fr) if fr else -1.0


def fleeing(got, who, t0, t1):
    """The share of the frames from t0 to t1 s that `who` was fleeing from the player (backing off)"""
    fr = [v[1] for (f, w), v in got.items() if w == who and t0 * FPS <= f < t1 * FPS]
    return sum(fr) / len(fr) if fr else -1.0


def rules(got, blown):
    fish = [f"slaughterfish{k}" for k in range(12)]
    out = []

    def rule(ok, text):
        out.append((ok, text))

    # (OpenMW's canFight, the water: mwmechanics/canfight.hpp, as #36 and #37 made it)
    rule(all(fighting(got, f, 18, 24) == 1.0 for f in fish[:4]) or any(fighting(got, f, 18, 24) > 0.5 for f in fish),
         "fish fight the player swimming among them")
    rule(all(fighting(got, f, 28, 31) == 0.0 for f in fish), "fish give the player up once out of the water (levitating)")
    rule(all(fighting(got, f, 44, 48) == 0.0 for f in fish), "fish leave a player walking on the water alone")
    rule(fighting(got, "kagouti1", 44, 48) == 0.0 and fighting(got, "kagouti2", 44, 48) == 0.0,
         "land creatures don't fight a player walking on the water")
    # (sides: the kagouti's followers take up its fight once the player struck it)
    rule(fighting(got, "kagouti_follower0", 5, 8) == 1.0 and fighting(got, "kagouti_follower1", 5, 8) == 1.0,
         "the struck kagouti's followers join its fight")
    rule(fighting(got, "follower0", 0, 72) == 0.0, "the player's own follower never turns on them")
    rule(fighting(got, "commoner0", 0, 72) == 0.0 and fighting(got, "guard0", 0, 72) == 0.0,
         "the calm people stay out of it")
    rule(fighting(got, "guar0", 0, 72) == 0.0, "the calm guar stays out of it")
    # (#40) OpenMW's levitation rule: the player levitating from 26 s to 42 s, over the sea and then over the land, out of
    # reach of all but a flier. One that hasn't swung at the player gives the fight up, one that has backs off (flees);
    # both take it up again once the player is down; a cliff racer flies up after them
    rule(fighting(got, "kagouti3", 36, 42) == 0.0 and fighting(got, "dreugh_walks1", 28, 40) == 0.0,
         "a kagouti under a player levitating over the land, and a dreugh under one over the sea, give the fight up")
    rule(all(fleeing(got, w, 30, 42) == 1.0 for w in ("bandit_dagger", "bandit_hammer", "dreugh_walks0")),
         "the bandits and a dreugh that traded blows with the player back off from them instead")
    rule(all(fighting(got, w, 48, 72) == 1.0 and fleeing(got, w, 48, 72) == 0.0 for w in ("bandit_dagger", "bandit_hammer"))
         and fighting(got, "kagouti3", 54, 72) == 1.0, "... and come back to the fight once the player is down")
    rule(fighting(got, "cliffracer0", 36, 42) == 1.0, "a cliff racer flies after a levitating player")
    # (#40) A blow at its weapon's speed, as OpenMW's weapSpeed: the bandits' wind-up and swing are the group's over the
    # speed, their animation runs at it; then OpenMW's pause, 1 to 4 reactions of 0.25 s and part of one more
    for who, speed in BANDITS.items():
        mine = [b for b in blown if b[1] == who]
        windup, length = ATTACK_HIT / speed, ATTACK_LEN / speed
        ok = len(mine) >= 2 and all(abs(b[2] - windup) < 0.002 and abs(b[3] - speed) < 0.001
                                    and length + 0.25 - 0.002 <= b[4] <= length + 1.25 + 0.002 for b in mine)
        rule(ok, f"{who}'s {len(mine)} blows: wind-up {windup:.2f} s and swing {length:.2f} s at its weapon's speed "
                 f"{speed}, then 0.25 to 1.25 s before the next")
        # (and the animation's own clock: 3 frames apart, the group's time on by the speed x 0.1 s)
        seq = sorted((f, v[9], v[10]) for (f, w), v in got.items() if w == who)
        steps = [round((b[2] - a[2]) / (3 / FPS), 2) for a, b in zip(seq, seq[1:])
                 if a[1] == b[1] and a[1] in ATTACK_GROUPS and b[0] - a[0] == 3 and b[2] > a[2]]
        rule(len(steps) >= 4 and all(abs(x - speed) < 0.02 for x in steps),
             f"{who}'s attack animation plays at {speed}x ({len(steps)} steps measured: "
             f"{', '.join(sorted(set(map(str, steps))))})")
    # (everyone's pause after a blow, the swing taken off: OpenMW's 0.1 + 0.01 x 0..99 counted down 0.25 at a time, the
    # next blow at the reaction after: 0.25 to 1.25 s, about 0.82 on average)
    pauses = [b[4] - (ATTACK_LEN / b[3] if b[1] in BANDITS else 1.0) for b in blown if b[3] > 0 or b[1] not in BANDITS]
    pauses = [p for p in pauses if -0.01 < p < 2.0]
    mean = sum(pauses) / len(pauses) if pauses else 0
    rule(len(pauses) >= 20 and all(0.25 - 0.002 <= p <= 1.25 + 0.002 for p in pauses) and 0.6 < mean < 1.05,
         f"the pause after a blow: {len(pauses)} blows, {min(pauses or [0]):.2f} to {max(pauses or [0]):.2f} s, "
         f"{mean:.2f} on average (OpenMW's: 0.25 to 1.25, about 0.82)")
    return out


def windup_rules(stdout):
    """(#41, #7) The bandits' blows with their wind-up marks, against OpenMW's own rules worked out here: AiCombat rolls the
    strength s (0..1) and holds the attack till the wind-up, (time - min attack) / (max attack - min attack), reaches it;
    the character controller plays on from max attack + (1 - s) x (min hit - max attack) to the hit; all at the weapon's
    speed. A blow at full strength is let go at max attack and lands at the hit, a blow at 0 at min attack, landing a
    little after, the min hit's way to the hit"""
    out = []
    blown = [(int(m[1]), m[2], float(m[3]), float(m[4]), float(m[5]), float(m[6]), float(m[7]))
             for m in STRENGTH.finditer(stdout) if m[2] in BANDITS]
    released = [(int(m[1]), m[2], float(m[3]), float(m[4]), float(m[5])) for m in RELEASE.finditer(stdout)]
    bad = []
    for f, who, windup, rate, nxt, s, release in blown:
        speed = BANDITS[who]
        hold = MIN_ATTACK + s * (MAX_ATTACK - MIN_ATTACK)
        start = MAX_ATTACK + (1.0 - s) * (MIN_HIT - MAX_ATTACK)
        want = ((hold + ATTACK_HIT - start) / speed, hold / speed, (ATTACK_LEN - (start - hold)) / speed)
        if not (0.0 <= s <= 1.0 and abs(windup - want[0]) < 0.002 and abs(release - want[1]) < 0.002
                and abs(rate - speed) < 0.001 and want[2] + 0.25 - 0.002 <= nxt <= want[2] + 1.25 + 0.002):
            bad.append((f, who, s, windup, want[0], release, want[1]))
    out.append((len(blown) >= 6 and not bad,
                f"{len(blown)} blows held by their strength as OpenMW's: let go at (0.1 + 0.3 x s) / speed, landing at "
                f"(that + 0.5 - (0.4 + 0.05 x (1 - s))) / speed, the swing short by the part skipped"
                + (f"; {len(bad)} not, the first {bad[0]}" if bad else "")))
    ss = [b[5] for b in blown]
    out.append((len(ss) >= 6 and min(ss) < 0.4 and max(ss) > 0.6 and 0.25 < sum(ss) / len(ss) < 0.75,
                f"their strengths spread over 0..1 (OpenMW's roll): {min(ss or [0]):.2f} to {max(ss or [0]):.2f}, "
                f"{sum(ss) / max(1, len(ss)):.2f} on average"))
    # (let go on the frame the wind-up reaches the strength, the group on from the point the strength sets)
    late = [r for r in released if r[1] in BANDITS]
    by = {(b[1], b[0]): b for b in blown}
    ok = len(late) >= len(blown) - 2 and len(late) >= 6
    for f, who, lag, at, into in late:
        b = max((v for (w2, f0), v in by.items() if w2 == who and f0 <= f), key=lambda v: v[0], default=None)
        start = MAX_ATTACK + (1.0 - b[5]) * (MIN_HIT - MAX_ATTACK) if b else -1
        ok = ok and b is not None and -0.001 <= lag < 1 / FPS + 0.001 and start - 0.001 <= into <= start + BANDITS[who] / FPS + 0.002
    out.append((ok, f"{len(late)} wind-ups let go within a frame of their time, the animation on from the point its "
                    f"strength sets"))
    return out


ARROWS = re.compile(r"(\d+) arrows (\S+) (-?\d+)")


def archer_rules(got, stdout):
    """(#40) The archers' run: a bow with arrows reaches a player levitating out of every melee weapon's reach, as OpenMW's
    getMaxAttackDistance (fProjectileMaxSpeed x the arrow's speed), so it fights on and shoots; one out of arrows fights
    with its fists, so it backs off from them as the bandits do (it has swung), and comes back once they're down"""
    arrows = {}
    for m in ARROWS.finditer(stdout):
        arrows.setdefault(m[2], {})[int(m[1])] = int(m[3])
    a = arrows.get("archer", {})
    shot = a.get(30 * FPS, 0) - a.get(42 * FPS, 0)
    out = [(fighting(got, "archer", 30, 42) == 1.0 and fleeing(got, "archer", 30, 42) == 0.0 and shot > 0,
            f"an archer with arrows fights on against the levitating player, and shoots ({shot} arrows from 30 to 42 s)"),
           (fleeing(got, "archer_no_arrows", 30, 42) == 1.0 and fighting(got, "archer_no_arrows", 46, 52) == 1.0
            and fleeing(got, "archer_no_arrows", 46, 52) == 0.0 and max(arrows.get("archer_no_arrows", {0: 0}).values()) == 0,
            "an archer out of arrows backs off from them like the bandits, and comes back once they're down")]
    return out


def main():
    args = sys.argv[1:]
    p = build_and_run()
    if p is None:
        return 1
    got = states(p.stdout)
    bad = 0
    for ok, text in rules(got, blows(p.stdout)):
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {text}")
    # (#41: with no wind-up marks, data converted before #41, no blow is held: build 40's timing)
    held = [m for m in STRENGTH.finditer(p.stdout) if float(m[7]) >= 0.0]
    ok = not held and len(blows(p.stdout)) >= 20
    bad += not ok
    print(f"{'ok  ' if ok else 'FAIL'} with no wind-up marks (data converted before #41) no blow is held: "
          f"{len(held)} of {len(blows(p.stdout))}")
    m = re.search(r"rays (\d+)", p.stdout)
    print(f"     sight-line ray tests over the run: {m.group(1) if m else '?'}")
    trace = "\n".join(ln for ln in p.stdout.splitlines() if not ln.startswith(("rays ", "blow ")))
    m = re.search(r"rays passed by (\d+)", p.stdout)
    print(f"     ... of which passed a cell by, no triangle looked at: {m.group(1) if m else '?'}")
    # The same run with the fightcheck switch (as the Vita's ux0:data/vitawind/fightcheck): every shortcut also worked out
    # the long way and compared; none may disagree, and the run is the same
    q = build_and_run("fightcheck")
    if q is None:
        return 1
    m = re.search(r"fightcheck sides (\d+) disagreed (\d+) shortcuts (\d+) disagreed (\d+) rays (\d+) disagreed (\d+)", q.stdout)
    qtrace = "\n".join(ln for ln in q.stdout.splitlines() if not ln.startswith(("rays ", "fightcheck ", "blow ")))
    ok = bool(m) and m.group(2) == m.group(4) == m.group(6) == "0" and int(m.group(1)) > 0 and int(m.group(5)) > 0 \
        and qtrace == trace
    bad += not ok
    print(f"{'ok  ' if ok else 'FAIL'} with fightcheck: "
          + (f"{m.group(1)} side checks, {m.group(3)} attack-on-sight shortcuts and {m.group(5)} rays past a cell "
             f"worked out both ways, {int(m.group(2)) + int(m.group(4)) + int(m.group(6))} disagreed; the run "
             + ("the same" if qtrace == trace else "DIFFERENT")
             if m else "no counts"))
    # (#40) The archers' run, and the same with the fightcheck switch: the same run
    r = build_and_run("archers")
    rf = build_and_run("archers", "fightcheck")
    if r is None or rf is None:
        return 1
    for ok, text in archer_rules(states(r.stdout), r.stdout):
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {text}")
    keep = lambda out: "\n".join(ln for ln in out.splitlines() if not ln.startswith(("rays ", "fightcheck ", "blow ")))
    m = re.search(r"fightcheck sides (\d+) disagreed (\d+) shortcuts (\d+) disagreed (\d+) rays (\d+) disagreed (\d+)", rf.stdout)
    ok = bool(m) and m.group(2) == m.group(4) == m.group(6) == "0" and keep(rf.stdout) == keep(r.stdout)
    bad += not ok
    print(f"{'ok  ' if ok else 'FAIL'} the archers' run with fightcheck: "
          + (f"{int(m.group(1)) + int(m.group(3)) + int(m.group(5))} worked out both ways, "
             f"{int(m.group(2)) + int(m.group(4)) + int(m.group(6))} disagreed; the run "
             + ("the same" if keep(rf.stdout) == keep(r.stdout) else "DIFFERENT") if m else "no counts"))
    # (#41, #7) The bandits' blows with their wind-up marks, in a run of their own (and the same with fightcheck)
    v = build_and_run("windup")
    vf = build_and_run("windup", "fightcheck")
    if v is None or vf is None:
        return 1
    for ok, text in windup_rules(v.stdout):
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {text}")
    vg = states(v.stdout)
    ok = all(fleeing(vg, w, 30, 42) == 1.0 for w in BANDITS) and all(fighting(vg, w, 48, 72) == 1.0 for w in BANDITS)
    bad += not ok
    print(f"{'ok  ' if ok else 'FAIL'} with the wind-up the bandits still back off from the levitating player and come back")
    m = re.search(r"fightcheck sides (\d+) disagreed (\d+) shortcuts (\d+) disagreed (\d+) rays (\d+) disagreed (\d+)", vf.stdout)
    ok = bool(m) and m.group(2) == m.group(4) == m.group(6) == "0" and keep(vf.stdout) == keep(v.stdout)
    bad += not ok
    print(f"{'ok  ' if ok else 'FAIL'} the wind-up run with fightcheck: "
          + (f"{int(m.group(2)) + int(m.group(4)) + int(m.group(6))} disagreed; the run "
             + ("the same" if keep(vf.stdout) == keep(v.stdout) else "DIFFERENT") if m else "no counts"))
    if "--write" in args:
        Path(args[args.index("--write") + 1]).write_text(trace + "\n")
    if "--against" in args:
        old = Path(args[args.index("--against") + 1]).read_text().splitlines()
        new = trace.splitlines()
        diff = [(k, a, b) for k, (a, b) in enumerate(zip(old, new)) if a != b]
        same = not diff and len(old) == len(new)
        print(f"{'ok  ' if same else 'FAIL'} the trace as it was: {len(new)} lines, "
              + ("all the same" if same else f"{len(diff)} differ, {len(old)} before"))
        for k, a, b in diff[:5]:
            print(f"     line {k + 1}:\n       was {a}\n       now {b}")
        bad += not same
    print("combatcheck: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
