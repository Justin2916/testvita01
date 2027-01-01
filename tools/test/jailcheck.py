"""(#44) A jail term as OpenMW 0.53 serves it, on the game's own code: tools/test/native/jailcheck_main.cpp linked with
the PC build's objects (python tools/test/native/build.py first). Each day of the term passes in a frame of its own
(OpenMW's #9449: "so that scripts see every day pass"; here they all passed at once), each a day's sleep (as OpenMW's
rest(24, true): a term here restored nothing), after a half-second fade, with the bar's 100 sixtieths of a second at
least; a GoToJail in a talk waits for the talk to close.
    python tools/test/jailcheck.py
Exit 0 when every fact is as it should be."""
import importlib.util
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)

# fact: (check, a word on why)
WANT = {
    "screen-open": (lambda v: v == 1, "the jail screen opens with no menu in the way"),
    "bounty-gone": (lambda v: v == 0, "the bounty goes at once"),
    "days": (lambda v: v == 5, "a day for each 100 gold (iDaysinPrisonMod)"),
    "closed": (lambda v: v == 1, "the screen closes at the end of the term"),
    "frames-with-a-day": (lambda v: v == 5, "each of the 5 days passes in a frame of its own"),
    "one-day-a-frame": (lambda v: v == 1, "... 24 hours each, one at a time"),
    "frames-before-the-first-day": (lambda v: 14 <= v <= 17, "after the half-second fade (15 frames at 30 a second)"),
    "frames-in-all": (lambda v: 60 <= v <= 70, "the fade and then the bar's 100 sixtieths of a second (50 frames)"),
    "in-jail-throughout": (lambda v: v == 1, "GetPCInJail is 1 all through the term"),
    "hours-passed": (lambda v: v == 120, "5 days went by"),
    "health-full": (lambda v: v == 1, "healed by the days' sleep (a tenth of Endurance an hour), from 10"),
    "health-was-low": (lambda v: v == 1, "... (the maximum well over the 10 it started at)"),
    "magicka-full": (lambda v: v == 1, "magicka back (fRestMagicMult x Intelligence an hour), from 5"),
    "fatigue-full": (lambda v: v == 1, "fatigue back, from 1"),
    "released-message": (lambda v: v == 1, "\"You have been released after 5 days.\""),
    "fading-in": (lambda v: v == 1, "the screen fades back in"),
    "small-bounty-days": (lambda v: v == 1, "a bounty under 100: a day at least"),
    "talk-waits": (lambda v: v == 1, "GoToJail in a talk: the term waits for the talk to close"),
    "talk-bounty-gone": (lambda v: v == 0, "... the bounty goes at once all the same"),
    "talk-then-jail": (lambda v: v == 1, "... and the term starts once it has closed"),
    "talk-days": (lambda v: v == 3, "... one term of 3 days, though GoToJail ran twice"),
}


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("jailcheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "jailcheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "jailcheck_main.o", out / "jailcheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "jailcheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("jailcheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("jailcheck: did not link\n" + r.stderr[-3000:])
        return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
    if p.returncode:
        print("jailcheck: the run failed\n" + p.stdout[-1500:] + p.stderr[-2000:])
        return 1
    got = {}
    for ln in p.stdout.splitlines():
        parts = ln.split()
        if len(parts) == 2 and parts[0] in WANT:
            got[parts[0]] = float(parts[1])
    bad = 0
    for name, (ok_of, why) in WANT.items():
        v = got.get(name)
        ok = v is not None and ok_of(v)
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {why}" + ("" if ok else f" (got {v})"))
    print("jailcheck: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
