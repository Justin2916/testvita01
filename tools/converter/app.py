"""Vita-Wind Converter: makes the folder the Vita needs from the player's own Morrowind. A small window (tkinter, which comes
with Python), or questions in the terminal where there is none. The converting itself is tools/convert/level.py, run beside it;
this only finds Morrowind, asks where to, shows how far it is and tidies up.

The launchers (Windows.bat, Mac.command, Linux.sh) bring a Python and the packages of requirements.txt. By hand, with those:

    python tools/converter/app.py                                                # the window
    python tools/converter/app.py --morrowind <folder> --to <folder>             # no window: converts and ends
    python tools/converter/app.py --morrowind <folder> --to <folder> --plugins "LeFemmArmor.esp;EBQ_Artifact.esp"
"""
import argparse
import math
import os
import platform
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CONVERT = ROOT / "tools" / "convert"
sys.path.insert(0, str(CONVERT))
import crew                             # how many processes convert cells (tools/convert/crew.py)
import picturepack                      # Data Files' loose pictures in archives (tools/convert/picturepack.py)

MADE = "vitawind"                       # the folder made, as it goes on the card: ux0:data/vitawind
NEED_GB = 7                             # free space: 2 GB kept, three times that while it works


# ---- Morrowind

def entry(folder, name):
    """folder/name in whatever case it has there, or None."""
    try:
        return next((p for p in Path(folder).iterdir() if p.name.lower() == name.lower()), None)
    except OSError:
        return None


def morrowind(folder):
    """The Morrowind folder of one picked: itself, the one above (Data Files picked) or one inside. None: not there."""
    folder = Path(folder).expanduser()
    for f in (folder, folder.parent, folder / "Morrowind"):
        data = entry(f, "Data Files")
        if data and entry(data, "Morrowind.esm") and entry(data, "Morrowind.bsa"):
            return f
    return None


def steam_libraries(steam):
    out = [steam]
    for vdf in (steam / "steamapps" / "libraryfolders.vdf", steam / "config" / "libraryfolders.vdf"):
        try:
            out += [Path(m.replace("\\\\", "\\")) for m in re.findall(r'"path"\s+"([^"]+)"', vdf.read_text(errors="replace"))]
        except OSError:
            pass
    return out


def guesses():
    home = Path.home()
    steam = [home / "Library/Application Support/Steam", home / ".steam/steam", home / ".local/share/Steam",
             home / ".var/app/com.valvesoftware.Steam/.local/share/Steam"]
    out = []
    if os.name == "nt":
        import winreg
        for root, key, value in ((winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Bethesda Softworks\Morrowind", "Installed Path"),
                                 (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Bethesda Softworks\Morrowind", "Installed Path"),
                                 (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\GOG.com\Games\1440163901", "path"),
                                 (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\GOG.com\Games\1435828767", "path")):
            try:
                with winreg.OpenKey(root, key) as k:
                    out.append(Path(winreg.QueryValueEx(k, value)[0]))
            except OSError:
                pass
        for drive in "CDEFG":
            out += [Path(f"{drive}:/GOG Games/Morrowind"), Path(f"{drive}:/Games/Morrowind")]
            steam += [Path(f"{drive}:/Program Files (x86)/Steam"), Path(f"{drive}:/Program Files/Steam"), Path(f"{drive}:/SteamLibrary")]
    # (Windows programs kept by CrossOver, Whisky and Wine: their drive C:)
    bottles = [home / ".wine"]
    for shelf in (home / "Library/Application Support/CrossOver/Bottles", home / ".cxoffice", home / "Library/Containers/com.isaacmarovitz.Whisky/Bottles"):
        try:
            bottles += list(shelf.iterdir())
        except OSError:
            pass
    for b in bottles:
        for programs in ("Program Files (x86)", "Program Files"):
            steam.append(b / "drive_c" / programs / "Steam")
            out.append(b / "drive_c" / programs / "Bethesda Softworks/Morrowind")
        out.append(b / "drive_c/GOG Games/Morrowind")
    for s in steam:
        for lib in steam_libraries(s):
            out.append(lib / "steamapps/common/Morrowind")
    return out


def find_morrowind():
    for g in guesses():
        try:
            found = morrowind(g) if g.is_dir() else None
        except OSError:
            found = None
        if found:
            return found
    return None


def example():
    """Where Morrowind's folder usually is, on a computer like this one."""
    if os.name == "nt":
        return ("Steam: C:\\Program Files (x86)\\Steam\\steamapps\\common\\Morrowind\n"
                "GOG: C:\\GOG Games\\Morrowind")
    if sys.platform == "darwin":
        return ("CrossOver, Whisky or Wine: on the bottle's drive C, in steamapps/common/Morrowind\n"
                "From a PC: copy the whole Morrowind folder to this Mac and choose that")
    return "Steam: ~/.local/share/Steam/steamapps/common/Morrowind\nGOG: where you installed it"


def addons(folder):
    data = entry(folder, "Data Files")
    return [n for n in ("Tribunal", "Bloodmoon") if data and entry(data, n + ".esm") and entry(data, n + ".bsa")]


# ---- plugins (.esp / .esm in Data Files besides the game's own)

GAME_FILES = ("morrowind.esm", "tribunal.esm", "bloodmoon.esm")


def plugin_masters(path):
    """The MAST names in a plugin's TES3 header (as tools/convert/mwfiles.py masters, without loading it), or None when
    the file isn't a Morrowind plugin."""
    import struct
    try:
        with open(path, "rb") as f:
            head = f.read(16)
            if len(head) < 16 or head[:4] != b"TES3":
                return None
            body = f.read(struct.unpack_from("<I", head, 4)[0])
    except OSError:
        return None
    out, at = [], 0
    while at + 8 <= len(body):
        tag, size = body[at:at + 4], struct.unpack_from("<I", body, at + 4)[0]
        if tag == b"MAST":
            out.append(body[at + 8:at + 8 + size].split(b"\0", 1)[0].decode("cp1252", errors="replace"))
        at += 8 + size
    return out


def plugins(folder):
    """[(file name, its masters)] of the plugins in Data Files, in Morrowind's own load order: .esm before .esp, then the
    older file first (the launcher's rule), then by name."""
    data = entry(folder, "Data Files") if folder else None
    if not data:
        return []
    found = []
    try:
        files = [p for p in data.iterdir() if p.is_file() and p.suffix.lower() in (".esm", ".esp")
                 and p.name.lower() not in GAME_FILES]
    except OSError:
        return []
    for p in files:
        m = plugin_masters(p)
        if m is not None:
            try:
                when = p.stat().st_mtime
            except OSError:
                when = 0
            found.append((p.suffix.lower() != ".esm", when, p.name.lower(), p.name, m))
    return [(name, m) for *_, name, m in sorted(found)]


def plugin_problems(found, ticked, have):
    """{plugin: why it can't be converted} for the plugins found, with those ticked (names) loaded and the add-ons in
    `have` (["Tribunal", ...]). The same rule as mwfiles.load_order: each master must be loaded before the plugin."""
    loaded = {"morrowind.esm"} | {n.lower() + ".esm" for n in have}
    out = {}
    for name, masters in found:
        lacking = [m for m in masters if m.lower() not in loaded]
        if lacking:
            m = lacking[0]
            if m.lower() in GAME_FILES:
                out[name] = f"needs {m}, which isn't installed"
            elif any(n.lower() == m.lower() for n, _ in found):
                out[name] = f"tick {m} first" if not any(n.lower() == m.lower() for n in ticked) else \
                    f"needs {m} to load before it"
            else:
                out[name] = f"needs {m}, which isn't in Data Files"
        if name in ticked and name not in out:
            loaded.add(name.lower())
    return out


def plugin_order(found, ticked, have):
    """The ticked plugins that can be converted, in load order: what VITAWIND_PLUGINS gets."""
    while True:
        bad = plugin_problems(found, ticked, have)
        keep = [n for n, _ in found if n in ticked and n not in bad]
        if len(keep) == len([n for n in ticked if any(n == f for f, _ in found)]):
            return keep
        ticked = set(keep)


# ---- converting

# What the converter says as a step begins, what is shown for it, and the seconds it took in a run of the whole game on the
# Mac it was timed on; the world, before them, got WORLD_RATE of its work done a second there with each process. The movies
# are made meanwhile, in MOVIES seconds: the step WAIT is what is left of them then
WORLD_RATE = 0.0016
MOVIES = 60
# Lines of the conversion's own output kept in the log's summary when it ends well (the rest goes): the model report,
# and the sounds and voice lines its records name that the install hasn't (level.py vita_sounds)
KEPT_LINES = ("model report:", "not found in your Morrowind install")

STEPS = [("  placed 0/", "Putting the world together", 20), ("placeable at", "Reading the characters", 6),
         ("skeletons:", "Reading the conversations", 10), ("  travel:", "Preparing the effects", 21),
         ("particle pieces", "Drawing the map", 16), ("distant land:", "Converting the movies", 0),
         ("  movies:", "Saving the pictures", 2), ("  packed 0/", "Packing", 9), ("zlib:", "Finishing", 7),
         ("  copied 0/", "Copying Morrowind's own sounds and pictures", 5)]
WAIT = 5



def folder_summary(made):
    """(#37) How the made folder's files lie: for each folder in it and in data, the files directly in it, its subfolders and
    the most files in one of them. Opening a file on the Vita takes longer the more there are in its folder (#36's log: a
    piece of clothing 20 ms one run, 200 the next), so this says where that could be. Written after the step times."""
    lines = []
    def count(d):
        files = subs = 0
        most = (0, "")
        try:
            for e in os.scandir(d):
                if e.is_file():
                    files += 1
                elif e.is_dir():
                    subs += 1
                    n = sum(1 for x in os.scandir(e.path) if x.is_file())
                    most = max(most, (n, e.name))
        except OSError:
            return None
        return files, subs, most
    tops = [made / "data", made / "Data Files"]
    for top in tops:
        if not top.is_dir():
            continue
        for d in [top, *sorted(p for p in top.iterdir() if p.is_dir())]:
            c = count(d)
            if c is None or (not c[0] and not c[1]):
                continue
            files, subs, (most, name) = c
            rel = d.relative_to(made).as_posix()
            lines.append(f"{rel}: {files} files" + (f", {subs} folders (the most in one: {most}, {name})" if subs else ""))
    return "\nFolders (files directly in each):\n" + "".join(x + "\n" for x in lines) if lines else ""

class Estimate:
    """How far a conversion is and how long is left, from what it says and when. Nothing here knows the edition of the game
    or the computer: the world's share done and the time it took give this computer's speed, with as many processes as work
    on it at the moment; the steps after it are taken to be as much slower than on the Mac they were timed on as the world
    was, until they show otherwise."""

    def __init__(self, now):
        self.began = self.last = self.step_at = now
        self.text, self.world, self.jobs = "Reading Morrowind", 0.0, 1
        self.recent = []                        # (when, share of the world, processes x seconds so far)
        self.worked = 0.0                       # processes x seconds
        self.slow = 1.0                         # this computer's time for what took the Mac 1
        self.step, self.part, self.took = -1, 0.0, []    # the step it is at, how far into it, (here, on the Mac) of those done
        self.film = None                        # when the movies began, the share of them done, when that was said
        self.end, self.asked, self.shown = None, now, 0.0

    def line(self, line, now):
        m = re.match(r"\s+(\d+)/(\d+) cells, ([\d.]+)% of the work, [\d.]+s, (\d+) proc", line)
        if m:
            self.worked += (now - self.last) * self.jobs
            self.last, self.world, self.jobs = now, float(m[3]) / 100, int(m[4])
            self.text = f"Building the world: {int(m[1]):,} of {int(m[2]):,} places"
            self.recent.append((now, self.world, self.worked))
            while len(self.recent) > 2 and now - self.recent[1][0] > 60:
                self.recent.pop(0)
            if self.world > 0.02:
                self.slow = WORLD_RATE / (self.world / max(1.0, self.worked))
        elif line.startswith("cells on") and " in " not in line:
            self.last, self.text = now, "Building the world"
            self.jobs = int(re.search(r"\d+", line)[0])
            self.recent = []                    # (from the first places on: the processes take a while to start)
        elif m := re.match(r"  (?:placed|packed|copied) (\d+)/(\d+)", line):
            self.part = int(m[1]) / max(1, int(m[2]))
        elif m := re.match(r"  movie .* (\d+)% done", line):
            self.film = (self.film[0] if self.film else now, int(m[1]) / 100, now)
        for k in range(self.step + 1, len(STEPS)):
            if line.lstrip().startswith(STEPS[k][0].lstrip()):
                if self.step >= 0 and WAIT not in range(self.step, k):
                    self.took.append((now - self.step_at, sum(s[2] for s in STEPS[self.step:k]), STEPS[self.step][1]))
                self.step, self.step_at, self.text = k, now, STEPS[k][1]
                if not line.startswith("  placed"):
                    self.part = 0.0

    def left(self, now):
        here, mac = (sum(t[k] for t in self.took) for k in (0, 1))
        slow = here / mac if mac >= 15 else self.slow
        after = sum(s[2] for s in STEPS[WAIT + 1:]) * slow
        if self.step < 0:
            (_, w0, j0), (_, w1, j1) = (self.recent[0], self.recent[-1]) if self.recent else ((0, 0, 0), (0, 0, 0))
            if w1 - w0 < 0.03 or j1 <= j0:
                return None
            return (1 - self.world) / ((w1 - w0) / (j1 - j0) * self.jobs) + sum(s[2] for s in STEPS) * slow
        gone, whole = now - self.step_at, STEPS[self.step][2] * slow
        rest = gone * (1 - self.part) / self.part if self.part > 0.1 else max(whole - gone, 0.1 * whole)
        if self.step > WAIT:
            return rest + sum(s[2] for s in STEPS[self.step + 1:]) * slow
        began, done, told = self.film or (now, 0.0, now)
        film = (told - began) / done - (now - began) if done > 0.1 else MOVIES * slow - (now - began)
        return max(rest + sum(s[2] for s in STEPS[self.step + 1:WAIT]) * slow if self.step < WAIT else 0, film, 1) + after

    def says(self, now):
        """(what it does, share of the whole, what is left in words or "")"""
        left = self.left(now)
        if left is not None:
            # (eased over some seconds: one slow place isn't ten minutes more)
            ease = 1 - math.exp((self.asked - now) / (12 if self.step < 0 else 4))
            self.end = now + left if self.end is None else self.end + ease * (now + left - self.end)
        self.asked = now
        if self.end is None:
            self.shown = max(self.shown, min(0.03, (now - self.began) / 3000))
            return self.text, self.shown, ""
        left = max(3.0, self.end - now)
        self.shown = max(self.shown, min(0.995, (now - self.began) / (now - self.began + left)))
        return self.text, self.shown, "less than a minute left" if left < 55 else f"about {int(left / 60 + 0.75)} min left"


# Of Data Files, what the Vita has no use for: the models (all in the converted cells), the movies in a format it can't play, the
# plugins (read into the converted records)
NOT_COPIED = ("meshes", "video", ".esm", ".esp", ".ess", ".omwaddon", ".omwgame", ".nif", ".bik")


class Conversion:
    """level.py beside this program, read as it goes. It runs in a thread of its own: how (an Estimate) says how far it is."""

    def __init__(self, game, to, names, area=None, jobs=0, plugins=()):
        self.game, self.out, self.names, self.area, self.jobs = Path(game), Path(to) / MADE / "data", names, area, jobs
        self.plugins = list(plugins)             # (in load order)
        self.log = Path(to) / MADE / "converter-log.txt"
        self.wanted = Path(to) / MADE / "converter-cores.txt"      # (crew.jobs_wanted reads it as it goes)
        self.how = Estimate(time.time())
        self.proc, self.stopped, self.error = None, False, ""
        self.report = []                         # (level.py's line per plugin: what of its scripts the engine doesn't run)

    def command(self):
        args = [sys.executable, "-u", str(ROOT / "tools" / "vita" / "convert.py")]
        args += ["--towns", self.area] if self.area else ["--world"]
        args += ["--" + n.lower() for n in self.names]
        return args + (["--jobs", str(self.jobs)] if self.jobs else [])

    def use(self, jobs):
        """That many processes from now on."""
        self.jobs = jobs
        try:
            self.wanted.write_text(str(jobs))
        except OSError:
            pass

    def run(self, step=lambda how: None):
        self.out.mkdir(parents=True, exist_ok=True)
        self.jobs = self.jobs or crew.default_jobs()
        self.use(self.jobs)
        env = dict(os.environ, VITAWIND_MORROWIND_DIR=str(self.game), VITAWIND_OUT=str(self.out), PYTHONIOENCODING="utf-8",
                   PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1",
                   PYTHONHASHSEED="0",          # (the same files each time, in the same order)
                   VITAWIND_JOBS_FILE=str(self.wanted))
        for k in ("VITAWIND_PLUGINS", "VITAWIND_OVERLAY_DIRS", "VITAWIND_TRIBUNAL", "VITAWIND_BLOODMOON"):
            env.pop(k, None)
        if self.plugins:
            env["VITAWIND_PLUGINS"] = ";".join(self.plugins)
        flags = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {"start_new_session": True}
        last, kept = [], []
        self.how = Estimate(time.time())
        # Morrowind's own files are copied meanwhile: the conversion keeps the processors busy, the copy the disk (it was
        # the last step, minutes on a first conversion to a slow drive)
        copier = threading.Thread(target=self.copy_files, daemon=True)
        copier.start()
        with open(self.log, "w", encoding="utf-8") as log:
            self.proc = subprocess.Popen(self.command(), cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                         text=True, encoding="utf-8", errors="replace", **flags)
            for line in self.proc.stdout:
                log.write(f"{time.time() - self.how.began:7.1f} {line}")
                log.flush()
                last = (last + [line.rstrip()])[-12:]
                if line.startswith("  plugin "):
                    self.report.append(line.strip())
                # (#42) What the conversion reports for a later look stays in the summary below (modelreport.py: #41's
                # were wiped with the rest of what it said)
                if any(k in line for k in KEPT_LINES) and len(kept) < 400:
                    kept.append(line.rstrip())
                self.how.line(line, time.time())
                step(self.how)
            code = self.proc.wait()
        self.wanted.unlink(missing_ok=True)
        if not self.stopped and not code and (self.out / "converted.txt").is_file():
            # (what is left of the copy, if any, shown as its step)
            self.how.line(f"  copied 0/{self.copy_whole}", time.time())
            while copier.is_alive() and not self.stopped:
                self.how.line(f"  copied {self.copy_done}/{self.copy_whole}", time.time())
                step(self.how)
                copier.join(0.25)
            if self.copy_error:
                self.error = f"Morrowind's own files couldn't be copied: {self.copy_error}"
        else:
            self.stopped_copy = True
            copier.join()
        if self.stopped:
            self.error = "Stopped. Convert again to go on from there."
        elif code or not (self.out / "converted.txt").is_file():
            said = [x for x in last if x.strip()]
            self.error = (said[-1] if said else f"the converter ended with {code}") + f"\n\nAll it said is in {self.log}"
        if not self.error:
            # (what it keeps so that a second run is quick: as big as the rest, and nobody's to copy)
            for name in ("cell_cache", "map_base"):
                shutil.rmtree(self.out.parent / name, ignore_errors=True)
            # (of all it said, what each step took stays: how good the time it showed was on this computer)
            how, now = self.how, time.time()
            steps = how.took + [(now - how.step_at, STEPS[how.step][2], STEPS[how.step][1])]
            self.log.write_text(
                f"Converted in {took(now - how.began)}.\n{platform.platform()}, {crew.most_jobs()} cores, {self.jobs} used at the end, "
                f"{crew.free_mb() or 0} MB of memory free now\n\nThe world: {how.worked:.0f} s x processes (this computer / the "
                f"Mac: {how.slow:.2f})\n" + "".join(f"{name}: {a:.0f} s ({b} s on the Mac)\n" for a, b, name in steps)
                + folder_summary(self.out.parent)
                + ("\nKept from what it said:\n" + "\n".join(kept) + "\n" if kept else ""), encoding="utf-8")
        return not self.error

    copy_done, copy_whole, copy_error, stopped_copy = 0, 1, None, False

    def copy_files(self):
        """What the game reads of Morrowind as it is (its archives with the pictures, the sounds, the music, what mods laid
        there) into Data Files beside data: one folder is all there is to copy to the Vita. Runs beside the conversion
        (copy_done / copy_whole: how far; copy_error: why it couldn't)."""
        try:
            data, to = entry(self.game, "Data Files"), self.out.parent / "Data Files"
            if to.resolve() == data.resolve():
                return                         # (never: the made folder is <chosen>/vitawind, but nothing of Morrowind's is touched)
            files = [p for p in sorted(data.rglob("*")) if p.is_file() and not p.name.startswith(".")
                     and p.relative_to(data).parts[0].lower() not in NOT_COPIED and p.suffix.lower() not in NOT_COPIED]
            self.copy_whole = sum(p.stat().st_size for p in files) or 1

            def moved(n):
                self.copy_done += n

            # The loose pictures into archives of their own (tools/convert/picturepack.py): a file opened in a folder of
            # thousands is slow on the Vita's card. A loose copy a conversion before this one made is taken away here
            packed = picturepack.pack(data, to, moved, lambda: self.stopped or self.stopped_copy)
            if packed is None:
                return
            packed = set(packed)
            for rel in packed:
                (to / rel).unlink(missing_ok=True)
            for p in files:
                rel = p.relative_to(data)
                if rel.as_posix() in packed:
                    continue
                here = to / rel
                # (there already, from a conversion before)
                if not here.is_file() or here.stat().st_size != p.stat().st_size:
                    here.parent.mkdir(parents=True, exist_ok=True)
                    with open(p, "rb") as f, open(here, "wb") as g:
                        while block := f.read(4 << 20):
                            if self.stopped or self.stopped_copy:
                                return
                            g.write(block)
                            self.copy_done += len(block)
                else:
                    self.copy_done += p.stat().st_size
            # (the picture folders it emptied)
            for top in [d for d in to.iterdir() if d.is_dir() and d.name.lower() in picturepack.FOLDERS]:
                for d in sorted((x for x in top.rglob("*") if x.is_dir()), key=lambda x: -len(x.parts)) + [top]:
                    try:
                        d.rmdir()
                    except OSError:
                        pass
        except OSError as e:
            self.copy_error = e

    def stop(self):
        self.stopped = True
        if self.proc and self.proc.poll() is None:
            # (with the processes it started)
            if os.name == "nt":
                subprocess.run(["taskkill", "/F", "/T", "/PID", str(self.proc.pid)], capture_output=True)
            else:
                import signal
                try:
                    os.killpg(self.proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass


def problem(game, to):
    """Why it can't start, or None."""
    if not game or not morrowind(game):
        return "That folder isn't Morrowind's: it should have a Data Files folder with Morrowind.esm and Morrowind.bsa in it."
    if not entry(morrowind(game), "Morrowind.ini"):
        return ("Morrowind.ini is missing from that folder: the weather, the water and the questions about your character are in "
                "it. Copy it there from where Morrowind was installed, or install Morrowind again.")
    to = Path(to).expanduser()
    if not to.is_dir():
        return "The folder to save to isn't there."
    found = morrowind(game).resolve()
    if found == to.resolve() or found in to.resolve().parents:
        return "Choose a folder outside Morrowind's own to save to."
    free = shutil.disk_usage(to).free / 1e9
    if free < NEED_GB:
        return f"That needs about {NEED_GB} GB free, and there are {free:.1f} GB."
    return None


def after(to):
    """What to do with it."""
    return (f"Everything the game needs is in one folder:\n\n    {Path(to) / MADE}\n\nCopy that folder into ux0:data on your Vita (in "
            f"VitaShell, press Select to connect over USB). Then install vitawind.vpk and start Vita-Wind.")


def show(folder):
    """The folder, in the system's file window."""
    if os.name == "nt":
        subprocess.Popen(["explorer", "/select,", str(folder)])
    elif sys.platform == "darwin":
        subprocess.Popen(["open", "-R", str(folder)])
    else:
        subprocess.Popen(["xdg-open", str(Path(folder).parent)])


def took(seconds):
    m = int(seconds // 60)
    return f"{m} min {int(seconds % 60)} s" if m else f"{int(seconds)} s"


def plugin_summary(report):
    """What the window and the terminal say of the plugins after a conversion: level.py's lines for those whose scripts
    call what the engine doesn't run (the rest work as far as their scripts go)."""
    if not report:
        return ""
    short = [r for r in report if "all run by the engine" not in r or "don't compile" in r or "without effect" in r]
    if not short:
        return f"\n\nPlugins: {len(report)} converted, every script command they use runs on the Vita."
    return f"\n\nPlugins: {len(report)} converted. Some may half work:\n" + "\n".join("  " + r[len("plugin "):] for r in short)


PLUGINS_KEPT = Path.home() / ".vitawind-converter-plugins.txt"


def remembered():
    """The plugins ticked the last time (names)."""
    try:
        return {n.strip() for n in PLUGINS_KEPT.read_text(encoding="utf-8").splitlines() if n.strip()}
    except OSError:
        return set()


def remember(names):
    try:
        PLUGINS_KEPT.write_text("".join(n + "\n" for n in names), encoding="utf-8")
    except OSError:
        pass


# ---- the window

NIGHT, PLATE, BRONZE, GOLD, BONE, ASH = "#0c0a08", "#1c1712", "#8c5c26", "#d4ac66", "#eedebe", "#968a74"


def window(tk, filedialog, ttk):
    app = tk.Tk()
    app.title("Vita-Wind Converter")
    app.configure(bg=NIGHT)
    # (the choices scroll in their own part, the state and the buttons stay at the foot: with the plugins' report after a
    # conversion the window grew past the screen, and Convert could only be reached in full screen)
    foot = tk.Frame(app, bg=NIGHT, padx=28, pady=14)
    foot.pack(side="bottom", fill="x")
    tk.Frame(app, bg=BRONZE, height=1).pack(side="bottom", fill="x")
    body = tk.Frame(app, bg=NIGHT)
    body.pack(side="top", fill="both", expand=True)
    sheet = tk.Canvas(body, bg=NIGHT, highlightthickness=0)
    sheet_bar = tk.Scrollbar(body, orient="vertical", command=sheet.yview)
    sheet.configure(yscrollcommand=sheet_bar.set)
    page = tk.Frame(sheet, bg=NIGHT, padx=28, pady=18)
    sheet.create_window((0, 0), window=page, anchor="nw")
    page.bind("<Configure>", lambda e: (sheet.configure(scrollregion=sheet.bbox("all"), width=page.winfo_reqwidth()), fit()))
    sheet.pack(side="left", fill="both", expand=True)
    sheet_bar.pack(side="right", fill="y")

    def sheet_wheel(e):
        steps = -1 if getattr(e, "num", 0) == 4 or getattr(e, "delta", 0) > 0 else 1
        sheet.yview_scroll(steps, "units")

    def bind_sheet_wheel():
        for k in ("<MouseWheel>", "<Button-4>", "<Button-5>"):
            app.bind_all(k, sheet_wheel)
    bind_sheet_wheel()
    sized = {"done": False}

    def fit():
        # As tall as it needs, up to the screen's height less room for the task bar; the choices scroll past that
        if sized["done"]:
            return
        app.update_idletasks()
        want = page.winfo_reqheight() + foot.winfo_reqheight() + 2
        most = app.winfo_screenheight() - 110
        app.geometry(f"{page.winfo_reqwidth() + sheet_bar.winfo_reqwidth()}x{min(want, most)}")
        sized["done"] = True
    style = ttk.Style(app)
    style.theme_use("clam")
    style.configure("Gold.Horizontal.TProgressbar", troughcolor=PLATE, background=GOLD, bordercolor=PLATE, lightcolor=GOLD, darkcolor=GOLD)
    style.configure("TButton", background=PLATE, foreground=BONE, bordercolor=BRONZE, focuscolor=GOLD, padding=(14, 7))
    style.map("TButton", background=[("active", BRONZE), ("disabled", NIGHT)], foreground=[("disabled", ASH)])
    style.configure("Go.TButton", background=BRONZE, foreground=BONE, font=("", 13, "bold"), padding=(24, 9))
    style.map("Go.TButton", background=[("active", GOLD), ("disabled", PLATE)], foreground=[("active", NIGHT), ("disabled", ASH)])

    def label(text, size=12, color=BONE, parent=None, **k):
        return tk.Label(parent or page, text=text, bg=NIGHT, fg=color, font=("", size), justify="left", anchor="w", wraplength=590, **k)

    label("Vita-Wind Converter", 20, GOLD).grid(row=0, column=0, columnspan=2, sticky="w")
    label("Makes the files Vita-Wind needs from your own copy of Morrowind. Your Morrowind folder is only read.", 12, ASH).grid(
        row=1, column=0, columnspan=2, sticky="w", pady=(2, 18))

    game, to = tk.StringVar(), tk.StringVar()

    def field(row, title, about, var, ask):
        label(title, 14, GOLD).grid(row=row, column=0, columnspan=2, sticky="w")
        label(about, 12).grid(row=row + 1, column=0, columnspan=2, sticky="w", pady=(2, 4))
        e = tk.Entry(page, textvariable=var, width=62, bg=PLATE, fg=BONE, insertbackground=GOLD, relief="flat", highlightthickness=1,
                     highlightbackground=BRONZE, highlightcolor=GOLD, disabledbackground=PLATE, disabledforeground=ASH)
        e.grid(row=row + 2, column=0, sticky="we", ipady=6, pady=(3, 2))

        def browse():
            d = filedialog.askdirectory(title=ask, initialdir=var.get() or str(Path.home()))
            if d:
                var.set(str(Path(d)))
        b = ttk.Button(page, text="Choose...", command=browse)
        b.grid(row=row + 2, column=1, padx=(10, 0), sticky="we")
        return e, b
    widgets = [*field(2, "1. Your Morrowind folder", "The folder the game is installed in. It has Morrowind.exe and a folder named "
                      "Data Files in it. The Steam version is recommended.", game, "Your Morrowind folder (the one with Data Files in it)")]
    note = label("", 11, ASH, height=2)
    note.config(anchor="nw")
    note.grid(row=5, column=0, sticky="nw", pady=(2, 18))
    find = ttk.Button(page, text="Find it for me")
    find.grid(row=5, column=1, padx=(10, 0), pady=(4, 18), sticky="nwe")
    widgets += [find, *field(6, "2. Where to save", f"A new folder named {MADE} is made in here. That is the one to copy to your Vita.",
                             to, "Where to make the folder to copy")]
    # How many cores, and whether there is memory for that many: it can be changed while it converts
    # Plugins: every .esp / .esm in Data Files, ticked to be converted with the game; those that can't be greyed, with why
    label("3. Plugins", 14, GOLD).grid(row=9, column=0, columnspan=2, sticky="w", pady=(16, 0))
    plug_note = label("", 12)
    plug_note.grid(row=10, column=0, columnspan=2, sticky="w", pady=(2, 4))
    box = tk.Frame(page, bg=PLATE, highlightthickness=1, highlightbackground=BRONZE)
    box.grid(row=11, column=0, columnspan=2, sticky="we")
    canvas = tk.Canvas(box, bg=PLATE, height=150, highlightthickness=0)
    scroll = tk.Scrollbar(box, orient="vertical", command=canvas.yview)
    canvas.configure(yscrollcommand=scroll.set)
    inner = tk.Frame(canvas, bg=PLATE)
    canvas.create_window((0, 0), window=inner, anchor="nw")
    inner.bind("<Configure>", lambda e: canvas.configure(scrollregion=canvas.bbox("all")))
    canvas.pack(side="left", fill="both", expand=True)
    scroll.pack(side="right", fill="y")

    def wheel(e):
        steps = -1 if getattr(e, "num", 0) == 4 or getattr(e, "delta", 0) > 0 else 1
        canvas.yview_scroll(steps, "units")
    for w_ in (canvas, inner):
        w_.bind("<Enter>", lambda e: [app.bind_all(k, wheel) for k in ("<MouseWheel>", "<Button-4>", "<Button-5>")])
        w_.bind("<Leave>", lambda e: bind_sheet_wheel())
    plug = {"folder": None, "found": [], "have": [], "vars": {}, "boxes": {}, "whys": {}}

    def recheck():
        found, have = plug["found"], plug["have"]
        ticked = {n for n, v in plug["vars"].items() if v.get()}
        keep = set(plugin_order(found, ticked, have))
        for n in ticked - keep:
            plug["vars"][n].set(False)
        bad = plugin_problems(found, keep, have)
        for n, _ in found:
            ok = n not in bad
            plug["boxes"][n].config(state="normal" if ok and not now["job"] else "disabled")
            plug["whys"][n].config(text=bad.get(n, ""))
        if not found:
            plug_note.config(text="No plugins in Data Files. Put official plugins or mods (.esp) there to see them here.")
        else:
            plug_note.config(text=f"{len(found)} found in Data Files, {len(keep)} ticked. Ticked plugins are converted with "
                             "the game, in the order shown (Morrowind's own load order).")

    def show_plugins(f):
        if f == plug["folder"]:
            return
        plug["folder"] = f
        before = {n for n, v in plug["vars"].items() if v.get()} or remembered()
        for x in inner.winfo_children():
            x.destroy()
        plug.update(found=plugins(f) if f else [], have=addons(f) if f else [], vars={}, boxes={}, whys={})
        for k, (n, _) in enumerate(plug["found"]):
            v = tk.BooleanVar(value=n.lower() in {b.lower() for b in before})
            cb = tk.Checkbutton(inner, text=n, variable=v, command=recheck, bg=PLATE, fg=BONE, selectcolor=NIGHT, anchor="w",
                                activebackground=PLATE, activeforeground=GOLD, disabledforeground=ASH, highlightthickness=0,
                                font=("", 12))
            cb.grid(row=k, column=0, sticky="w", padx=(6, 10))
            why = tk.Label(inner, text="", bg=PLATE, fg=ASH, font=("", 11), anchor="w")
            why.grid(row=k, column=1, sticky="w")
            plug["vars"][n], plug["boxes"][n], plug["whys"][n] = v, cb, why
        canvas.yview_moveto(0)
        recheck()

    label(f"4. Processor cores to use (1 to {crew.most_jobs()} on this computer)", 14, GOLD).grid(row=12, column=0, columnspan=2, sticky="w", pady=(16, 0))
    cores = tk.Frame(page, bg=NIGHT)
    cores.grid(row=13, column=0, columnspan=2, sticky="w", pady=(6, 0))
    fewer, more = ttk.Button(cores, text="\u2212", width=2), ttk.Button(cores, text="+", width=2)
    number = tk.Label(cores, text="", bg=NIGHT, fg=BONE, font=("", 16, "bold"), width=3)
    room = tk.Label(cores, text="", bg=NIGHT, fg=ASH, font=("", 11), justify="left", anchor="w")
    for k, x in enumerate((fewer, number, more, room)):
        x.grid(row=0, column=k, padx=(0, 14 if x is more else 4))
    # What it is doing, and when done what to do with it (and the plugins' report): a box a few lines high that scrolls
    # when there is more
    class StateBox:
        def __init__(self):
            self.frame = tk.Frame(foot, bg=NIGHT)
            self.text = tk.Text(self.frame, height=2, width=74, bg=NIGHT, fg=BONE, font=("", 12), wrap="word", relief="flat",
                                highlightthickness=0, borderwidth=0, cursor="arrow")
            self.bar = tk.Scrollbar(self.frame, orient="vertical", command=self.text.yview)
            self.text.configure(yscrollcommand=self.bar.set, state="disabled")
            self.text.pack(side="left", fill="both", expand=True)

        def config(self, text="", fg=BONE):
            lines = text.count("\n") + 1 + len(text) // 80
            self.text.configure(state="normal", fg=fg, height=max(2, min(5, lines)))
            self.text.delete("1.0", "end")
            self.text.insert("1.0", text)
            self.text.configure(state="disabled")
            if lines > 5:
                self.bar.pack(side="right", fill="y", before=self.text)
            else:
                self.bar.pack_forget()

        def grid(self, **k):
            self.frame.grid(**k)
    state = StateBox()
    state.grid(row=0, column=0, columnspan=2, sticky="we", pady=(0, 6))
    bar = ttk.Progressbar(foot, style="Gold.Horizontal.TProgressbar", maximum=1.0, length=640)
    bar.grid(row=1, column=0, columnspan=2, sticky="we")
    buttons = tk.Frame(foot, bg=NIGHT)
    buttons.grid(row=2, column=0, columnspan=2, pady=(12, 0))
    go = ttk.Button(buttons, text="Convert", style="Go.TButton")
    go.grid(row=0, column=1)
    # (once there is something to show: then that is the thing to press, and converting again the other one)
    folder = ttk.Button(buttons, text="Open folder", style="Go.TButton", command=lambda: show(Path(now["made"]) / MADE))

    def finished(on):
        now["made"] = to.get() if on else None
        go.config(text="Convert again" if on else "Convert", style="TButton" if on else "Go.TButton")
        if on:
            folder.grid(row=0, column=0, padx=(0, 14))
        else:
            folder.grid_remove()
    page.columnconfigure(0, weight=1, minsize=610)
    foot.columnconfigure(0, weight=1)
    now = {"job": None, "began": 0.0, "done": None, "cores": crew.default_jobs()}

    def change(by=0):
        now["cores"] = n = min(crew.most_jobs(), max(1, now["cores"] + by))
        number.config(text=str(n))
        job = now["job"]
        world = not job or job.how.step < 0             # (the steps after the world use one)
        if job and by and world:
            job.use(n)
        fewer.config(state="normal" if n > 1 and world else "disabled")
        more.config(state="normal" if n < crew.most_jobs() and world else "disabled")
        free = crew.free_mb()
        if not world:
            room.config(text="Nearly there: the rest uses what it needs.", fg=ASH)
        elif free is None:
            room.config(text="More is faster, fewer leaves more for other programs.", fg=ASH)
        elif job:
            # (what is free is what those at work have left)
            room.config(text=f"Memory is short: {free / 1000:.1f} GB is free." if free < 1000 else "You can change it while it works.",
                        fg=GOLD if free < 1000 else ASH)
        else:
            fit = crew.jobs_with_room(free)
            room.config(text="More is faster, fewer leaves more for other programs." if n <= fit else
                        f"There is memory for about {fit}: {free / 1000:.1f} GB is free.", fg=ASH if n <= fit else GOLD)

    def watch():
        change()
        app.after(4000, watch)
    fewer.config(command=lambda: change(-1))
    more.config(command=lambda: change(1))
    watch()

    def look(*_):
        f = morrowind(game.get()) if game.get() else None
        have = addons(f) if f else []
        note.config(text=example() if not game.get() else "That isn't it: a Data Files folder with Morrowind.esm and Morrowind.bsa "
                    "should be in there." if not f else
                    "That's it: Morrowind" + (" with " + " and ".join(have) if have else "") + ".", fg=GOLD if game.get() and not f else ASH)
        state.config(text="")
        show_plugins(f)
    game.trace_add("write", look)
    look()

    def search():
        found = find_morrowind()
        if found:
            game.set(str(found))
        else:
            note.config(text="It isn't in any of the usual places. Choose the folder the game is installed in above.", fg=GOLD)
    find.config(command=search)

    def busy(on):
        for x in widgets:
            x.configure(state="disabled" if on else "normal")
        if on:
            for x in plug["boxes"].values():
                x.configure(state="disabled")
        finished(False)
        if on:
            go.config(text="Stop")

    def tick():
        job = now["job"]
        if not job:
            return
        gone = time.time() - now["began"]
        says, bar["value"], left = job.how.says(time.time())
        state.config(text=f"{says}...\n{took(gone)} so far" + (f", {left}" if left else ""), fg=BONE)
        if now["done"] is None:
            app.after(200, tick)
            return
        now["job"] = None
        busy(False)
        recheck()
        if now["done"]:
            bar["value"] = 1.0
            state.config(text=f"Done in {took(gone)}. " + after(to.get()) + plugin_summary(job.report), fg=BONE)
            finished(True)
        else:
            bar["value"] = 0.0
            state.config(text=job.error, fg=GOLD)

    def press():
        if now["job"]:
            now["job"].stop()
            return
        why = problem(game.get(), to.get()) if game.get() else "Choose your Morrowind folder first."
        if why:
            state.config(text=why, fg=GOLD)
            return
        f = morrowind(game.get())
        chosen = plugin_order(plug["found"], {n for n, v in plug["vars"].items() if v.get()}, addons(f))
        remember(chosen)
        job = now["job"] = Conversion(f, Path(to.get()).expanduser(), addons(f), jobs=now["cores"], plugins=chosen)
        now.update(began=time.time(), done=None)
        busy(True)

        def work():
            ok = False
            try:
                ok = job.run()
            except Exception as e:
                job.error = f"{type(e).__name__}: {e}"
            now["done"] = ok
        threading.Thread(target=work, daemon=True).start()
        tick()
    go.config(command=press)

    def close():
        if now["job"]:
            now["job"].stop()
        app.destroy()
    app.protocol("WM_DELETE_WINDOW", close)
    desk = Path.home() / "Desktop"
    to.set(str(desk if desk.is_dir() else Path.home()))
    return app


# ---- no window

def terminal(a):
    game = a.morrowind
    ask = sys.stdin and sys.stdin.isatty() and not (a.morrowind and a.to)
    if ask:
        if not game:
            print(f"Your Morrowind folder is the one with Morrowind.exe and Data Files in it. The Steam version is recommended.\n{example()}\n")
            game = input("Your Morrowind folder (Enter alone: look for it): ").strip().strip('"')
        if not game:
            game = find_morrowind()
            print(f"Found {game}" if game else "It isn't in any of the usual places.")
        if game and not a.to:
            a.to = input(f"Where to save the {MADE} folder [{Path.cwd()}]: ").strip().strip('"')
    if not game:
        sys.exit("Say which folder is Morrowind's: --morrowind <folder>, the one with Data Files in it.")
    to = Path(a.to or Path.cwd()).expanduser()
    why = problem(game, to)
    if why:
        sys.exit(why)
    game = morrowind(game)
    names = addons(game)
    print(f"Morrowind: {game}" + (f", with {' and '.join(names)}" if names else ""))
    found = plugins(game)
    want = a.plugins
    if found and want is None and ask:
        bad = plugin_problems(found, {n for n, _ in found}, names)
        print("\nPlugins in Data Files (in load order):")
        for k, (n, _) in enumerate(found, 1):
            print(f"  {k:2d}. {n}" + (f"  ({bad[n]})" if n in bad else ""))
        want = input("Plugins to convert with the game: numbers or names, ';' between them, 'all', or Enter for none: ").strip()
        want = ";".join(found[int(x) - 1][0] if x.strip().isdigit() and 0 < int(x) <= len(found) else x
                        for x in want.split(";")) if want and want.lower() != "all" else want
    if want and want.lower() == "all":
        ticked = {n for n, _ in found}
    else:
        asked = [x.strip() for x in (want or "").split(";") if x.strip()]
        ticked = {n for n, _ in found if n.lower() in {x.lower() for x in asked}}
        for x in asked:
            if x.lower() not in {n.lower() for n in ticked}:
                sys.exit(f"{x} isn't a plugin in Data Files")
    chosen = plugin_order(found, ticked, names)
    for n in sorted(ticked - set(chosen)):
        print(f"Left out {n}: {plugin_problems(found, set(chosen), names).get(n, 'its masters are not loaded')}")
    if chosen:
        print("Plugins: " + "; ".join(chosen))
    job, began, shown = Conversion(game, to, names, a.towns, a.jobs, chosen), time.time(), [None]

    def step(how):
        says, share, left = how.says(time.time())
        if int(share * 100) != shown[0]:
            shown[0] = int(share * 100)
            print(f"{shown[0]:3d}%  {says}" + (f", {left}" if left else ""), flush=True)
    try:
        ok = job.run(step)
    except KeyboardInterrupt:
        job.stop()
        sys.exit("Stopped.")
    if not ok:
        sys.exit(job.error)
    print(f"Done in {took(time.time() - began)}. {after(to)}{plugin_summary(job.report)}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--morrowind", help="the Morrowind folder: the one with Data Files in it")
    ap.add_argument("--to", help="where the vitawind folder is made")
    ap.add_argument("--towns", help="only the land round these towns (Balmora,Seyda Neen): a quick try")
    ap.add_argument("--jobs", type=int, default=0, help="processor cores to use")
    ap.add_argument("--plugins", help="plugins in Data Files to convert with the game, ';' between them, or 'all'")
    ap.add_argument("--no-window", action="store_true")
    a = ap.parse_args()
    if not (a.no_window or a.morrowind or a.to):
        try:
            import tkinter as tk
            from tkinter import filedialog, ttk
            window(tk, filedialog, ttk).mainloop()
            return
        except Exception as e:          # (no tkinter in this Python, or no screen)
            print(f"No window here ({e}): asking here instead.\n")
    terminal(a)


if __name__ == "__main__":
    main()
