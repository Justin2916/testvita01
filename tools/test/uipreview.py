"""The interface preview (#37, UI_QUALITY.md): the PC build (python tools/test/native/build.py first) draws the Vita's own
screens at 960 x 544 (VITAWIND_ONE_SCREEN) in software, presses the buttons a scene lists (VITAWIND_PREVIEW_KEYS,
tools/test/native/native_stubs.cpp) and saves a picture where it says SHOT, with layoutcheck on (text over text, text past
the screen's edge). No Morrowind is needed: the files it looks for are stand-ins, the text is drawn as blocks of the
system font's width, not the game's font, so the pictures show where things are and roughly how wide, not how they look.
    python tools/test/uipreview.py                   (every scene; pictures in build/uipreview)
    python tools/test/uipreview.py --scene saves     (one)
Exit 0 when layoutcheck found nothing. A scene of the game itself (a menu in play) needs converted data: run_test.py
--native --shots with a "# screen: one" case there."""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EXE = ROOT / "build" / "native" / ("vitawind-native.exe")
OUT = ROOT / "build" / "uipreview"

# (each: what's on the card, then the buttons: "<frames> <step>; ..." as native_stubs.cpp reads them)
LONG = "Old Mournhold: Bazaar Sewers, deep in the old tunnels"
SAVES = [("Nerevarine", "Vivec, Foreign Quarter Plaza", 12), ("Nerevarine", "Balmora, Guild of Mages", 11),
         ("A much longer character name than most", LONG, 3)]
SCENES = {
    "nodata": (None, "60 SHOT:nodata.bmp; 5 QUIT"),
    "title": ([], "120 SHOT:title.bmp; 5 QUIT"),
    "saves": (SAVES, "120 SHOT:title-saves.bmp; 5 RIGHT; 5 RIGHT; 10 A; 30 SHOT:load.bmp; 5 DOWN; 5 DOWN; 10 SHOT:load-last.bmp; "
                     "5 Y; 30 SHOT:delete.bmp; 5 B; 20 SHOT:delete-no.bmp; 5 QUIT"),
    "options": (SAVES, "120 RIGHT; 5 RIGHT; 5 RIGHT; 10 A; 40 SHOT:options.bmp; 5 R; 20 SHOT:options-2.bmp; 5 R; 20 SHOT:options-3.bmp; "
                       "5 R; 20 SHOT:options-4.bmp; 5 QUIT"),
    # (#38) Options > Testing at the title: the benchmark ready (a save chosen, a route), a switch set for the next start,
    # the list's end, All off
    "testing": (SAVES, "120 RIGHT; 5 RIGHT; 5 RIGHT; 10 A; 40 R; 5 R; 5 R; 5 R; 5 R; 20 SHOT:testing.bmp; 5 DOWN; 10 SHOT:testing-save.bmp; "
                       "5 DOWN; 10 SHOT:testing-route.bmp; 5 DOWN; 10 SHOT:testing-pack.bmp; 5 A; 20 SHOT:testing-packed.bmp; 5 DOWN; 5 A; 10 SHOT:testing-switch.bmp; "
                       "5 DOWN; 5 DOWN; 5 DOWN; 5 DOWN; 5 DOWN; 10 SHOT:testing-fightcheck.bmp; 5 DOWN; 5 DOWN; 10 SHOT:testing-end.bmp; 5 Y; 10 SHOT:testing-alloff.bmp; "
                       "5 QUIT",
                {"benchmark/setup.txt": "save ux0:data/vitawind/saves/save_003.json\n",
                 "benchmark/route.txt": "jump 1000 2000 300 0.5 out -\nwalk 1400 2000 300 0.5 out -\nwalk 1800 2100 300 0.5 out -\n"}),
    # a launch with a comparison switch on: "test launch" by the title's build number
    "testlaunch": (SAVES, "120 SHOT:title-test.bmp; 5 QUIT", {"nextlaunch.txt": "smallreads\nfixedcellorder\n"}),
}


def stage(where, saves, extra=None):
    """The card as the scene wants it: no game data (saves None), or stand-in data with these saves."""
    shutil.rmtree(where, ignore_errors=True)
    sd, data = where / "sd", where / "data"
    game = sd / "data" / "vitawind"
    game.mkdir(parents=True)
    data.mkdir()
    if saves is not None:
        (data / "game.json").write_text("{}")
        (data / "converted.txt").write_text("format 1\n")
        (game / "Data Files").mkdir()
        (game / "Data Files" / "Morrowind.bsa").write_bytes(b"")
        (game / "saves").mkdir()
        lines = []
        for k, (name, place, level) in enumerate(saves):
            f = f"save_{k + 1:03d}.json"
            (game / "saves" / f).write_text("{}")
            lines.append(f"{f}\t{name}\t{place}\t{level}\t{1798000000000 - k * 90000000}\t{k + 1}\n")
        (game / "saves" / "index.txt").write_text("".join(lines))
    for rel, text in (extra or {}).items():
        (game / rel).parent.mkdir(parents=True, exist_ok=True)
        (game / rel).write_text(text)
    return sd, data, game


def run(name, saves, keys, keep, extra=None):
    where = OUT / name
    sd, data, game = stage(where, saves, extra)
    env = dict(os.environ, NATIVE_SD=str(sd), VITAWIND_DATA=str(data), VITAWIND_ONE_SCREEN="1", NATIVE_DRAW="1",
               VITAWIND_LAYOUTCHECK="1", VITAWIND_PREVIEW_KEYS=keys)
    for k in ("VITAWIND_FAILFAST",):
        env.pop(k, None)
    p = subprocess.run([str(EXE)], env=env, capture_output=True, text=True, timeout=180)
    log = (game / "log.txt").read_text(errors="replace") if (game / "log.txt").is_file() else ""
    problems = [ln.split("] ", 1)[-1] for ln in log.splitlines() if "layoutcheck:" in ln and "layoutcheck: on" not in ln]
    shots = []
    for bmp in sorted(game.glob("*.bmp")):
        try:
            from PIL import Image
            png = where / (bmp.stem + ".png")
            Image.open(bmp).save(png)
            shots.append(png)
        except ImportError:
            shots.append(bmp)
    done = "preview: done" in log
    print(f"  {name}: {len(shots)} pictures, {len(problems)} layout problems" + ("" if done else f" (the run didn't finish: exit {p.returncode})"))
    for ln in problems:
        print("    " + ln)
    if not keep:
        shutil.rmtree(sd / "data" / "vitawind" / "saves", ignore_errors=True)
    return problems, done


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scene", choices=sorted(SCENES))
    ap.add_argument("--keep", action="store_true", help="keep the stand-in saves")
    a = ap.parse_args()
    if not EXE.is_file():
        print("uipreview: no PC build: run python tools/test/native/build.py first")
        return 1
    bad, unfinished = 0, 0
    for name in [a.scene] if a.scene else list(SCENES):
        saves, keys, *extra = SCENES[name]
        problems, done = run(name, saves, keys, a.keep, extra[0] if extra else None)
        bad += len(problems)
        unfinished += not done
    print(f"uipreview: {'PASS' if not bad and not unfinished else 'FAIL'}: {bad} layout problems; pictures in {OUT}")
    return 1 if bad or unfinished else 0


if __name__ == "__main__":
    sys.exit(main())
