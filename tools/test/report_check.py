"""The report tool against the log's own formats (#37): tools/perf/vita_log_report.py reads tools/test/data/report_sample.txt
(real lines from a #36 run on the Vita, time stamps padded as the game writes them, and the lines #37 and #38 added) and every
number it should find there must come out, not "-". #36's report showed "-" for its own logs: the game had padded its
time stamps and the tool no longer read a line. Each #37 line's format is also looked for in source/, so a line the game
words differently fails here, not on the user's next log.
    python tools/test/report_check.py
Exit 0 when every number is read."""
import importlib.util
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("vita_log_report", ROOT / "tools" / "perf" / "vita_log_report.py")
rep = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rep)

# (the numbers the sample holds: a "-" in any of them is the tool not reading the game's lines)
EXPECTED = [
    "conditions: save loaded", "conditions: frame rate setting", "seconds of play", "fps mean", "update ms (mean)",
    "slow frames", "cells streamed, mean ms", "view drawn % (mean)", "distant squares swapped (flicker)",
    "after loading: view in detail s", "world: posing ms a frame", "attack check: people answered without disposition %",
    "conditions: motion setting", "poses: bones ms a frame", "map: marker sizes ms", "card: read in pieces of",
    "conditions: textures kept", "loose opens: all folders ms each", "startup: Data Files listed in ms",
    # (#37's)
    "hud: map picture first drawn ms", "hud: weapon icon first drawn ms", "interface theme kept at loads",
    "converted opens: cells ms each", "converted opens: fp (clothes, body) ms each", "enemy blows", "enemy blows: landed %",
    "enemy blows: s apart (mean)", "clipcheck lines", "layoutcheck problems",
    # (#38's)
    "conditions: launch", "conditions: switches", "conditions: Vita on before the start (min)",
    "always-on checks % of frame time (mean)", "fps in fights (mean)", "fps outside fights (mean)", "notes taken",
    "settings changed", "benchmark 40: fps", "benchmark 40: low", "benchmark load-elsewhere: pauses",
    "benchmark 40: route walked %", "conditions: benchmark settings", "benchmark 40: like for like", "benchmark 30: like for like", "benchmark 30: skipped",
    # (#40's)
    "sight rays a frame (mean)", "sight rays past a cell a frame (mean)", "attack on sight: no line of sight needed %",
    "ai combat: lines of sight ms a frame", "ai combat: chasing ms a frame", "actors falling over 200 units",
]
# (each #37 line the report reads, as the game's source words it)
FORMATS = {
    "hud: first drawn after the load (from the HUD's first frame): %s": "source/mwgui/playhud.cpp",
    "ui: the theme kept from before (font, frames, %d of %d icon pages in memory%s)": "source/mwgui/widgets.cpp",
    "io: converted files by folder: %s": "source/components/vfs/iostats.cpp",
    "%s%s %u (open %.1f ms each, worst %.0f, %u over 50 ms)": "source/components/vfs/iostats.cpp",
    "combat: enemy blows in %.0f s: %d (landed %d, the dice missed %d, out of reach %d, too high or low %d, not ": "source/mwmechanics/aicombat.cpp",
    "\"facing %d); one enemy's blows %.2f s apart on average\"": "source/mwmechanics/aicombat.cpp",
    "combat: blow %s (%s, speed %.2f): %s;": "source/mwmechanics/aicombat.cpp",
    "clipcheck: %d people and creatures near you looked wrong in the last round": "source/mwworld/scene.cpp",
    "layoutcheck: on: text over text": "source/mwgui/widgets.cpp",
    "layoutcheck: %s%s%s": "source/mwgui/widgets.cpp",
    "scripts: inside %s, %u runs over %.0f s, %.2f ms a run: %s": "source/components/interpreter/interpreter.cpp",
    "data: creatures by how they move: %d walk, %d swim, %d fly, %d walk and swim, %d other;": "source/mwworld/esmstore.cpp",
    "data: weapons: %d, %d with no speed": "source/mwworld/esmstore.cpp",
    # (#38's)
    "log: this launch is %s (this build's launch %d)": "source/components/debug/debuglog.cpp",
    "launch: the Vita on for %llu min %02llu s before this start": "source/engine.cpp",
    "switches: %s%s%s%s%s": "source/components/debug/testswitch.cpp",
    "none (an ordinary launch)": "source/components/debug/testswitch.cpp",
    "measure: the always-on checks took %.1f ms in %.0f s (%.2f%% of the frames' time;": "source/components/debug/measure.cpp",
    "mark: fight begins (an enemy within 3000 units)": "source/mwbase/activitymarks.cpp",
    "mark: fight ends": "source/mwbase/activitymarks.cpp",
    "mark: setting %s %s -> %s": "source/components/settings/settings.cpp",
    "mark: note %s (picture %s, %llu ms; %d near you)": "source/mwbase/momentnote.cpp",
    "benchmark: %s": "source/testdrive/benchmark.cpp",
    "%s: %.1f fps, 1%% low %.0f fps, average frame %.1f ms, %d pauses over 0.1 s, %.0f s timed%s%s%s": "source/testdrive/benchmark.cpp",
    "; route walked %d%%, held up %d, skipped %d%s%s": "source/testdrive/benchmark.cpp",
    "view %d%%, detail %d%%, people %d%%, movement %d, far detail %d, full view": "source/testdrive/benchmark.cpp",
    " (NOT LIKE FOR LIKE: compare with care)": "source/testdrive/benchmark.cpp",
    # (#40's)
    "objects %d, replay %d/%d, rays past a cell %d": "source/engine.cpp",
    "ai: %u would attack on sight; %u of them couldn't fight the player there, no line of sight traced (%.0f%%)":
        "source/mwmechanics/combat.cpp",
    "ai combat parts a frame (the same frames): can it fight there %.2f, fleeing %.2f, lines of sight %.2f, ":
        "source/mwmechanics/combat.cpp",
    "\"chasing %.2f, combat moves %.2f, the rest %.2f\"": "source/mwmechanics/combat.cpp",
    "fightcheck: %u side checks made from every loaded actor as well, %u disagreed": "source/mwmechanics/combat.cpp",
    "fightcheck: %u rays that passed a cell by walked through it as well, %u disagreed": "source/mwmechanics/combat.cpp",
    "world: %s falls from %.0f (floor %.0f) at %.0f %.0f in \\\"%s\\\"%s": "source/mwphysics/movementsolver.cpp",
}


def main():
    text = rep.report(str(ROOT / "tools" / "test" / "data" / "report_sample.txt"))
    m = rep.report.metrics
    missing = [k for k in EXPECTED if k not in m or m[k] is None]
    unworded = [f"{fmt!r} in {f}" for fmt, f in FORMATS.items() if fmt not in (ROOT / f).read_text(errors="replace")]
    for k in missing:
        print(f"  NOT READ: {k}")
    for u in unworded:
        print(f"  NOT IN THE GAME ANY MORE: {u}")
    print(f"  {len(EXPECTED) - len(missing)} of {len(EXPECTED)} numbers read; {len(FORMATS) - len(unworded)} of {len(FORMATS)} "
          f"line formats found in the game; the report is {len(text.splitlines())} lines")
    ok = not missing and not unworded
    print("report_check: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
