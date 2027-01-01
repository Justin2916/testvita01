"""People and the floor as their cells come in (#39), on the game's own code: tools/test/native/gravitycheck_main.cpp
linked with the PC build's objects (python tools/test/native/build.py first) runs Session::actorGravity on a made-up
Vivec bridge whose deck is the next cell's. #38's ordinator fell from the walkway as his cell came in before the deck's
and was caught 53 units under it by the floor inside the deck, for good; the saves keep him there.
    python tools/test/gravitycheck.py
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

# case: (feet z wanted, falling wanted, a word on why)
WANT = {
    "held-while-the-deck-is-out": (2048, 0, "held where he was placed while the deck's cell is still to come"),
    "on-the-walkway-when-it-comes": (2047, 0, "onto the walkway, not the floor inside the deck"),
    "out-of-the-deck": (2047, 0, "out of the deck, back on the walkway he was placed on"),
    "no-room-over-it": (1994, 0, "left: no room to stand over the walkway"),
    "behind-a-counter": (1994, 0, "a counter over a merchant's feet: not put on it (placed below it)"),
    "settled-then-the-floor-goes": (None, 1, "falls as ever once he has stood on a floor"),
    "interior-no-floor": (None, 1, "an interior: falls as ever"),
    # (#41) cells not coming in, and the cell an actor stands in
    "guar-far-side-not-coming": (826, 0, "a cell past its far side that isn't coming in: not held, falls onto its floor"),
    "guar-held-while-a-cell-comes": (1139, 0, "a cell round it on its way in: held"),
    "guar-falls-when-it-came": (826, 0, "... and onto its floor once it came"),
    "held-no-longer-than-15s": (1139, 0, "a cell on its way in that never comes: still held at 14 s"),
    "falls-after-15s": (826, 0, "... and falls after 15 s"),
    "stands-on-the-walkway": (2047, 0, "the ordinator on the walkway of the cell he stands in"),
    "held-while-his-cell-is-out": (2047, 0, "the cell he stands in goes: held still, as OpenMW leaves him out of the scene"),
    "on-the-walkway-when-it-is-back": (2047, 0, "... and on the walkway when it's back"),
    "off-a-ledge-falls": (None, 1, "off a ledge in the middle of the loaded cells: falls at once"),
}
# (#44) the fall speed: wanted (units a second, within 20), a word on why
FALLS = {
    "fallspeed-after-3s": (1902.0, "still gathering speed after 3 s (627 a second each second; 91 thirtieths run)"),
    "fallspeed-after-10s": (4005.5, "no faster than Morrowind's 4005.5 (OpenMW's MaxFallSpeed; it was 3000)"),
}
# (#39) creatures and the water, one step each: moved wanted, a word on why
STEPS = {
    "fish-along-deep-water": (1, "a fish swims on through deep water"),
    "fish-into-the-shallows": (0, "a fish doesn't swim up into water shallower than its depth"),
    "fish-on-land-down-to-the-water": (1, "a fish left on land goes down toward the water"),
    "fish-on-land-further-up": (0, "... and no further onto the land"),
    "guar-wading-in": (1, "a guar wades into the shallows"),
    "guar-into-deep-water": (0, "a guar doesn't go into water it would swim in"),
    "guar-under-water-back-out": (1, "a guar left under the water walks back out"),
    "swims-and-walks-into-deep-water": (1, "a creature that swims and walks goes into deep water"),
}
# (#39) a run cycle's pace after 2 s: wanted rate, a word on why
PACES = {
    "pace-running": (1.0, "running as fast as its cycle: full pace"),
    "pace-held-up": (1.0, "held up while it runs (a racer against the player): full pace, as OpenMW"),
    "pace-diving": (1.0, "diving straight down (a racer's dive): full pace"),
    "pace-standing": (0.5, "nothing asked and nothing moved: the slowest, as before"),
    "pace-slow-crawl": (0.5, "a slow crawl: its cycle slowed to match, as before"),
}


def main():
    objdir = nb.BUILD / "obj"
    game = sorted((objdir / "game").rglob("*.o"))
    if not game:
        print("gravitycheck: no PC build objects: run python tools/test/native/build.py first")
        return 1
    others = [objdir / "native_stubs.o", objdir / "native_gpu.o", *sorted(objdir.glob("z_*.o"))]
    out = nb.BUILD / "gravitycheck"
    out.mkdir(parents=True, exist_ok=True)
    obj, exe = out / "gravitycheck_main.o", out / "gravitycheck.exe"
    r = subprocess.run(nb.zig("c++", "-c", str(HERE / "gravitycheck_main.cpp"), "-o", str(obj), *nb.CXXFLAGS),
                       capture_output=True, text=True)
    if r.returncode:
        print("gravitycheck: did not build\n" + r.stderr[-3000:])
        return 1
    r = subprocess.run(nb.zig("c++", str(obj), *map(str, game), *map(str, others), "-o", str(exe)), capture_output=True, text=True)
    if r.returncode:
        print("gravitycheck: did not link\n" + r.stderr[-3000:])
        return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True)
    if p.returncode:
        print("gravitycheck: the run failed\n" + p.stderr[-2000:])
        return 1
    got, moved = {}, {}
    for ln in p.stdout.splitlines():
        parts = ln.split()
        if len(parts) == 3 and parts[0] in WANT:
            got[parts[0]] = (float(parts[1]), int(parts[2]))
        if len(parts) == 3 and parts[0] in STEPS:
            moved[parts[0]] = int(parts[1])
        if len(parts) == 3 and parts[0] in FALLS:
            moved[parts[0]] = float(parts[1])
        if len(parts) == 3 and parts[0] == "pace":
            moved[parts[1]] = float(parts[2])
    bad = 0
    for name, (z, falling, why) in WANT.items():
        g = got.get(name)
        ok = g is not None and g[1] == falling and (z is None or abs(g[0] - z) < 1.0)
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {why}" + ("" if ok else f" (got {g})"))
    for name, (want, why) in STEPS.items():
        ok = moved.get(name) == want
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {why}" + ("" if ok else f" (moved: {moved.get(name)})"))
    for name, (want, why) in FALLS.items():
        ok = moved.get(name) is not None and abs(moved[name] - want) < 20.0
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {why}" + ("" if ok else f" (speed {moved.get(name)})"))
    for name, (want, why) in PACES.items():
        ok = moved.get(name) is not None and abs(moved[name] - want) < 0.06
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {why}" + ("" if ok else f" (rate {moved.get(name)})"))
    log = [ln for ln in p.stderr.splitlines() + p.stdout.splitlines() if "world:" in ln]
    for ln in log[:8]:
        print("   ", ln.strip())
    print("gravitycheck: " + ("PASS" if not bad else f"FAIL ({bad})"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
