"""Creatures and the water (#36, source/mwmechanics/canfight.hpp) against OpenMW's own rule, written out below from its
aicombataction.cpp (canFight) and class.cpp / creature.cpp (isPureWaterCreature, isPureFlyingCreature,
isPureLandCreature, canSwim, canWalk, canFly): builds tools/test/native/canfight_check.cpp with zig's C++ (the PC test
build's) or the host's compiler, runs it over all 256 movement flags (a mod's creature can carry any) and every place
the player can be (dry land, wading, swimming, standing on the water; #40: levitating out of its reach over the land or
over the water), and a person in the same places, and compares every answer.
    python tools/test/canfight_check.py
Exit 0 when every answer agrees. One difference is this engine's on purpose, kept as it was since #27: a creature that
only swims also fights a player in its reach and in its sight (OpenMW: only one wading)."""
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "tools" / "test" / "native" / "canfight_check.cpp"
OUT = ROOT / "build" / "canfight_check"


def openmw_can_fight(flags, reach, wading, swimming, on_water, levitating_away=False, person=False):
    """OpenMW's canFight: the water's part and (#40) the levitation rule, `levitating_away` the player levitating
    outdoors higher over it and over the land than its attack reaches (the player not hidden by magic). A person
    (`person`): Npc::isBipedal, canSwim and canWalk all true, canFly false"""
    biped = bool(flags & 0x01) or person
    can_swim = bool(flags & 0x10) or biped          # Creature::canSwim: Swims | Bipedal
    can_fly = bool(flags & 0x20) and not person     # Creature::canFly: Flies
    can_walk = bool(flags & 0x40) or biped          # Creature::canWalk: Walks | Bipedal
    pure_water = can_swim and not biped and not can_fly and not can_walk
    pure_fly = can_fly and not biped and not can_swim and not can_walk
    pure_land = can_walk and not biped and not can_fly and not can_swim
    if pure_water and not wading:
        return reach                                # (OpenMW: False. This engine's own, kept: in reach and in sight)
    if reach:
        return True                                 # in its attack's reach and in sight
    if pure_land and on_water:
        return False                                # isWalkingOnWater
    if (pure_fly or pure_land) and swimming:
        return False                                # isSwimming
    if (biped or not can_fly) and levitating_away:
        return False                                # Levitate: out of its attack's reach, above it and the land
    return True


def compiler():
    try:
        subprocess.run([sys.executable, "-m", "ziglang", "version"], check=True, capture_output=True)
        return [sys.executable, "-m", "ziglang", "c++"]
    except (subprocess.CalledProcessError, FileNotFoundError):
        pass
    for cxx in ("clang++", "g++"):
        if shutil.which(cxx):
            return [cxx]
    return None


def main():
    cxx = compiler()
    if not cxx:
        print("canfight_check: no C++ compiler (zig, clang++ or g++)")
        return 1
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / "canfight_check.exe"
    r = subprocess.run([*cxx, "-std=c++17", "-w", "-O1", "-I", str(ROOT / "source"), str(SRC), "-o", str(exe)],
                       capture_output=True, text=True)
    if r.returncode:
        print("canfight_check: did not build\n" + r.stderr[-2000:])
        return 1
    p = subprocess.run([str(exe)], capture_output=True, text=True)
    if p.returncode:
        print("canfight_check: the run failed\n" + p.stderr[-2000:])
        return 1
    checked, differ = 0, []
    moveflags_bad = 0
    for ln in p.stdout.splitlines():
        if ln.startswith("moveflags "):
            # (#37: what the converter left out, a creature that only walks, read as walking; any flag kept as it is)
            _, f, got = ln.split()
            f, got = int(f), int(got)
            moveflags_bad += got != (f & 0x71 if f & 0x80 else f if f & 0x71 else 0x40)
            continue
        person = ln.startswith("person ")
        nums = list(map(int, ln.split()[1:] if person else ln.split()))
        flags = 0 if person else nums.pop(0)
        reach, wading, swimming, on_water, away, got = nums
        want = openmw_can_fight(flags, bool(reach), bool(wading), bool(swimming), bool(on_water), bool(away), person)
        checked += 1
        if bool(got) != want:
            differ.append(ln)
    if checked != 256 * 2 * 6 + 2 * 6:
        print(f"canfight_check: FAIL: {checked} answers, {256 * 2 * 6 + 2 * 6} expected")
        return 1
    # (the cases the fix is for, said out loud: a cliff racer, Flies alone, and a guar, Walks alone, give up on a swimmer;
    # one that swims too, or walks on two legs, follows)
    named = {"flies only (a cliff racer)": 0x20, "walks only (a guar)": 0x40, "swims and walks (a mudcrab)": 0x50,
             "on two legs (a daedra)": 0x41, "swims only (a slaughterfish)": 0x10, "flies and swims (a mod's)": 0x30}
    for name, f in named.items():
        print(f"  {name}: a swimming player out of its reach {'fought' if openmw_can_fight(f, False, True, True, False) else 'not fought'}"
              f"; one levitating out of its reach {'fought' if openmw_can_fight(f, False, False, False, False, True) else 'not fought'}")
    print(f"  a person: one levitating out of their reach "
          f"{'fought' if openmw_can_fight(0, False, False, False, False, True, True) else 'not fought'}")
    for ln in differ[:10]:
        print(f"  DIFFERENT: flags reach wading swimming onwater answer = {ln}")
    if moveflags_bad:
        print(f"  DIFFERENT: {moveflags_bad} of the converter's flags read wrongly")
        differ.append("moveflags")
    print(f"canfight_check: {'FAIL' if differ else 'PASS'}: {checked} answers over all 256 movement flags and a person, "
          f"{len(differ)} different from OpenMW's rule")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
