"""What a Vita-Wind log says about performance: one report a log, the same measurements every time, so that builds can
be compared (BUILD_PERFORMANCE_HISTORY.md). Only what the log states: a measurement the log lacks is reported missing.

    python3 tools/perf/vita_log_report.py <log.txt> [more logs...]
    python3 tools/perf/vita_log_report.py vitawind-logs.zip          (#38: Pack logs' file: every launch's log in it, the
                                                                     notes, the benchmark's results)
    python3 tools/perf/vita_log_report.py --compare <log> <log>...   (their numbers side by side)
    python3 tools/perf/vita_log_report.py --history 38 vitawind-logs.zip   (also keeps the numbers in tools/perf/history/build38.json)
"""
import json
import os
import re
import zipfile
import statistics as st
import sys
from collections import Counter, defaultdict

NUM = r"(-?[\d.]+)"


def terrain_metrics(terrain, around_before=None, all_before=None):
    """#36's land times: the first load's three, and the median of the crossings' (None: not in this log). A log from
    before #36 has no terrain lines: around you is then the last of the nine loaded cells' arrival and all in view the
    view in detail, both counted from the save loaded as #36 counts them; in front it can't tell"""
    out = {}
    first = next((t for t in terrain if t["kind"].startswith("after ") and "load" in t["kind"]), None)
    for k, name in (("around", "around you"), ("front", "in front"), ("all", "all in view")):
        out[f"after loading: {name} s"] = first[k] if first else None
    if not terrain:
        out["after loading: around you s"], out["after loading: all in view s"] = around_before, all_before
    cross = [t for t in terrain if t["kind"] == "after crossing into"]
    for k, name in (("around", "around you"), ("front", "in front"), ("all", "all in view")):
        v = sorted(t[k] for t in cross if t[k] is not None)
        out[f"crossings: {name} s (median)"] = v[len(v) // 2] if v else None
    out["crossings measured (finished)"] = f"{len(cross)} ({sum(1 for t in cross if not t['cut'])})" if cross else None
    kinds = {"after the first load of the game in": "first load", "after reloading in the same place": "reload, same place",
             "after loading somewhere else": "load, new place"}
    loads = [kinds.get(t["kind"], t["kind"]) for t in terrain if "load" in t["kind"]]
    out["conditions: kind of load"] = ", ".join(dict.fromkeys(loads)) or None
    return out


def pct(xs, p):
    if not xs:
        return float("nan")
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(p / 100 * len(xs)))]


def summary(xs, unit="", d=2):
    if not xs:
        return "missing"
    return (f"mean {st.mean(xs):.{d}f}{unit}, median {pct(xs, 50):.{d}f}, p95 {pct(xs, 95):.{d}f}, max {max(xs):.{d}f} "
            f"(n={len(xs)})")


def report(path):
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    out = [f"# {path}", f"{len(lines)} lines"]
    fps, linfree, heap = [], [], []
    upd = defaultdict(list)
    drw = defaultdict(list)
    other = defaultdict(list)
    draws, tris = [], []
    slow, slow_cause = [], Counter()
    cells, streamed, travel, saves, distant, ai_slow = [], [], [], [], [], []
    # (#29's lines: the card, the threads, the HUD's parts, the shaders, the paced display)
    card_probe, cell_card, io_threads, busy = [], [], defaultdict(lambda: [0] * 8), defaultdict(list)
    hud_parts, hud_jumps, shaders, play_shaders, paced, sync_saves = defaultdict(list), [], [], [], [0] * 6, []
    distant_card = []
    # (#30's: the view drawn and the Frame rate setting, textures read again, the kept distant objects, the kept file list,
    # the AI's parts)
    view_drawn, view_setting, tex_lines, distant_keep, vfs_list, ai_parts = [], Counter(), [], [], [], defaultdict(list)
    heap_lines, check_from, check_to, slow_at = [], None, None, []      # (heap over the session; the file check's window)
    loaded_save, startup_list = None, None      # (the conditions --compare shows: the save loaded; the file list's start)
    distant_swaps, distant_part, distant_frames = 0, 0, 0     # (#31's flicker count)
    threads_made, libc_retries = None, None     # (#32: threads made, and those given no C library state at first)
    loaded_at, detail_lines, detail_kinds, around_at = None, [], [], None          # (the save's arrival, and each cell arriving after it: when the view was whole)
    # (#33's: the world update's parts and the main thread's fixed check; the icon pages' wait; the creatures placed by
    # scripts. #32's far water and #33's hill test: their lines went in #34)
    world_parts, cpu_check, icons_line, placed_lines = defaultdict(list), [], None, []
    sound_parts = defaultdict(list)       # (#42: "profile sound:" each second)
    # (#34's: the attack on sight's looks and the fightcheck; the first frame after a load and the arms read ahead; the
    # world map picture's hand-over; who the posing is for)
    fight, fight_check, fight_disagree, fight_check_on = [0, 0, 0, 0], [0, 0], [], False
    first_frames, readahead, map_lines, hud_slow = [], [], [], []
    pose_groups, after_frame0 = defaultdict(list), False
    # (#35's: the posing's clock and bones, the Motion setting, those coming into view; offscreenposes' counts; the map's
    # marker sizes and the mapcheck)
    pose_split, motion, came, offscreen, offscreen_on = [], Counter(), [0, 0, 0, 0.0], [0] * 7, False
    map_sizes, map_check, map_check_on = [], [0, 0], False
    # (#36's: the land's three times after each load, door and crossing; the card's read pieces; loose opens by folder)
    terrain, read_pieces, loose_folders = [], None, defaultdict(lambda: [0, 0.0, 0])
    kept_line, keep_textures = None, None
    # (#36: a cell's objects read for a script, as Vivec's first frame did: ms, the card's part, the text's)
    script_reads = []
    # (#37's: the HUD's parts' first drawing after a load; the theme kept; the enemy blows; clipcheck; layoutcheck; converted
    # files' opens by folder; inside the slowest script; the data's summary)
    hud_first, theme_kept, blows, blow_each, blow_gap = [], 0, [0] * 6, 0, []
    clip_lines, layout_lines, conv_folders, script_inside, data_summary = [], [], defaultdict(lambda: [0, 0.0, 0]), None, []
    # (#38's: the launch's name and switches, how long the Vita had been on, the always-on checks' cost, the "mark:" lines
    # that split a session into its parts, the benchmark's passes, the clipping check's rounds)
    launch, switches, vita_on, measure_pct, marks, bench, clip_rounds, fps_t = None, None, None, [], [], [], 0, []
    bench_settings = None
    # (#40's: sight-line ray tests a frame and those that passed a cell by; the attack on sight's shortcut before its line
    # of sight; the fightcheck's side and ray comparisons; the combat part's parts; actors' falls and where)
    rays, rays_past, sight_skip, fight_more, combat_parts, falls = [], [], [0, 0], [0, 0, 0, 0], defaultdict(list), []
    for ln in lines:
        m = re.match(r"\[\s*(\d+)\] (.*)", ln)
        if not m:
            continue
        t, s = int(m[1]), m[2]
        if s.startswith("log: this launch is "):
            launch = s[len("log: this launch is "):].split(" (")[0]
        elif s.startswith("switches: ") and switches is None and not s.startswith("switches: the files"):
            switches = "none" if s.startswith("switches: none") else s[len("switches: "):]
        elif s.startswith("launch: the Vita on for "):
            mm = re.search(r"on for (\d+) min (\d+) s", s)
            vita_on = round(int(mm[1]) + int(mm[2]) / 60, 1) if mm else None
        elif s.startswith("measure: the always-on checks took"):
            mm = re.search(r"\(([\d.]+)% of the frames' time", s)
            if mm:
                measure_pct.append(float(mm[1]))
        elif s.startswith("mark: "):
            marks.append((t, s[len("mark: "):]))
        elif s.startswith("benchmark: settings: "):
            bench_settings = s[len("benchmark: settings: "):]
        elif s.startswith("benchmark: ") and ": " in s[len("benchmark: "):] and " fps, 1% low " in s:
            # (#39 gives the average frame time; #38 gave the middle one)
            mm = re.match(r"benchmark: (\S+): ([\d.]+) fps, 1% low ([\d.]+) fps, (middle|average) frame ([\d.]+) ms, (\d+) pauses", s)
            if mm:
                r = re.search(r"route walked (\d+)%, held up (\d+), skipped (\d+)", s)
                bench.append({"pass": mm[1], "fps": float(mm[2]), "low": float(mm[3]), f"{mm[4]} ms": float(mm[5]),
                              "average ms": float(mm[5]) if mm[4] == "average" else None,
                              "pauses": int(mm[6]), "line": s[len("benchmark: "):],
                              "route walked %": int(r[1]) if r else None, "held up": int(r[2]) if r else None,
                              "skipped": int(r[3]) if r else None,
                              # (#38: a pass that skipped part of the route, was held up repeatedly or didn't reach its end
                              # walked a different route from the others: never compared with them as equal)
                              "like for like": ("no" if "NOT LIKE FOR LIKE" in s else "yes") if r else None})
        if s.startswith("title: ") and loaded_save is None:
            loaded_save = s[len("title: "):]
        elif s.startswith("vfs: ") and "the rest loose) in" in s and startup_list is None:
            mm = re.search(r"in (\d+) ms", s)
            startup_list = int(mm[1]) if mm else None
        if s.startswith("ai: attack on sight looked at"):
            mm = re.search(r"looked at (\d+) times \((\d+) people, (\d+) creatures\); (\d+) of the people's", s)
            if mm:
                for i in range(4):
                    fight[i] += int(mm[i + 1])
        if s.startswith("fightcheck: "):
            mm = re.search(r"fightcheck: (\d+) shortcuts worked out in full as well, (\d+) disagreed", s)
            m2 = re.search(r"fightcheck: (\d+) side checks made from every loaded actor as well, (\d+) disagreed", s)
            m3 = re.search(r"fightcheck: (\d+) rays that passed a cell by walked through it as well, (\d+) disagreed", s)
            if mm:
                fight_check[0] += int(mm[1])
                fight_check[1] += int(mm[2])
            elif m2 or m3:
                k = 0 if m2 else 2
                fight_more[k] += int((m2 or m3)[1])
                fight_more[k + 1] += int((m2 or m3)[2])
            elif "DISAGREE" in s:
                fight_disagree.append(s)
        if s.startswith("ai: ") and " would attack on sight; " in s:
            mm = re.search(r"ai: (\d+) would attack on sight; (\d+) of them", s)
            if mm:
                sight_skip[0] += int(mm[1])
                sight_skip[1] += int(mm[2])
        if s.startswith("ai combat parts a frame"):
            for k, v in re.findall(r"([a-z ]+?) ([\d.]+)(?:,|$)", s.split("):", 1)[-1]):
                combat_parts[k.strip()].append(float(v))
        if s.startswith("world: ") and " falls from " in s:
            falls.append(s[len("world: "):])
        if s.startswith("diagnostic: the attack on sight's shortcut checked"):
            fight_check_on = True
        if s.startswith("viewmodel: the first build after the load"):
            readahead.append(s[len("viewmodel: "):])
        if s.startswith("map: the world map picture in") or s.startswith("map: the minimap's first drawing"):
            map_lines.append(s[len("map: "):])
        if s.startswith("map: the places' marker sizes worked out in"):
            map_lines.append(s[len("map: "):])
            mm = re.search(r"worked out in ([\d.]+) ms", s)
            if mm:
                map_sizes.append(float(mm[1]))
        if s.startswith("diagnostic: the map's marker sizes checked"):
            map_check_on = True
        if s.startswith("mapcheck: ") and " places compared " in s:
            mm = re.search(r"mapcheck: (\d+) places compared", s)
            map_check[0] += int(mm[1]) if mm else 0
        elif s.startswith("mapcheck: DIFFERENT"):
            map_check[1] += 1
        if s.startswith("terrain: "):
            mm = re.match(r"terrain: (.*?) (ext_\S+): around you (not yet|[\d.]+ s) \(9 cells\), in front (not yet|[\d.]+ s) "
                          r"\((\d+)\), all in view (not yet|[\d.]+ s) \((\d+)\)(.*)", s)
            if mm:
                sec = lambda v: None if v == "not yet" else float(v[:-2])
                terrain.append({"kind": mm[1].rstrip(","), "cell": mm[2], "around": sec(mm[3]), "front": sec(mm[4]),
                                "all": sec(mm[6]), "cut": mm[8].strip(", ")})
        if s.startswith("textures: kept after their last cell lets them go"):
            keep_textures = "on"
        elif s.startswith("diagnostic: textures let go as soon as no cell holds them"):
            keep_textures = "off (nokeeptextures)"
        if s.startswith("card: files read in 64 KB pieces"):
            read_pieces = "64 KB"
        elif s.startswith("diagnostic: files read in the C library's 1 KB pieces"):
            read_pieces = "1 KB (smallreads)"
        if s.startswith("io: loose files by folder: "):
            for part in s[len("io: loose files by folder: "):].split("; "):
                mm = re.match(r"(.+?) (\d+) \(open ([\d.]+) ms each, worst \d+, (\d+) over 50 ms", part)
                if mm:
                    f = loose_folders[mm[1]]
                    f[0] += int(mm[2])
                    f[1] += int(mm[2]) * float(mm[3])
                    f[2] += int(mm[4])
        if s.startswith("io: converted files by folder: "):
            for part in s[len("io: converted files by folder: "):].split("; "):
                mm = re.match(r"(.+?) (\d+) \(open ([\d.]+) ms each, worst \d+, (\d+) over 50 ms", part)
                if mm:
                    f = conv_folders[mm[1]]
                    f[0] += int(mm[2])
                    f[1] += int(mm[2]) * float(mm[3])
                    f[2] += int(mm[4])
        if s.startswith("hud: first drawn after the load"):
            parts = {}
            for k in ("map picture", "weapon icon", "spell icon", "magic at work"):
                mm = re.search(re.escape(k) + r" (\d+) ms", s)
                parts[k] = int(mm[1]) if mm else None
            hud_first.append(parts)
        if s.startswith("ui: the theme kept from before"):
            theme_kept += 1
        if s.startswith("combat: enemy blows in "):
            mm = re.search(r": (\d+) \(landed (\d+), the dice missed (\d+), out of reach (\d+), too high or low (\d+), not "
                           r"facing (\d+)\); one enemy's blows ([\d.]+) s apart", s)
            if mm:
                for i in range(6):
                    blows[i] += int(mm[i + 1])
                if float(mm[7]) > 0:
                    blow_gap.append(float(mm[7]))
        if s.startswith("combat: blow "):
            blow_each += 1
        if s.startswith("clipcheck: ") and " looked wrong in the last round" in s:
            clip_rounds += 1
        elif s.startswith("clipcheck: ") and not s.startswith("clipcheck: on"):
            clip_lines.append(s)
        if s.startswith("layoutcheck: ") and not s.startswith("layoutcheck: on"):
            layout_lines.append(s)
        if s.startswith("scripts: inside "):
            script_inside = s[len("scripts: "):]
        if s.startswith("data: ") and ("creatures by how they move" in s or "weapons" in s and "speed" in s
                                       or "swimming" in s):
            data_summary.append(s[len("data: "):])
        if s.startswith("diagnostic: the bones of those out of view left behind") or \
                s.startswith("world: the bones of those out of view left behind"):
            offscreen_on = True
        if s.startswith("offscreenposes: "):
            mm = re.search(r"left behind (\d+) times, worked out again a quarter of a second on (\d+) times; brought up to the "
                           r"clock (\d+) times before the view test, (\d+) after it \(none expected\), (\d+) for effects; (\d+) "
                           r"checked for being left out wrongly, (\d+) were", s)
            if mm:
                for i in range(7):
                    offscreen[i] += int(mm[i + 1])
        if s.startswith("profile poses: motion setting"):
            mm = re.match(r"profile poses: motion setting (\d+) \(([\d., and]+) a second", s)
            if mm:
                motion[f"{mm[1]} ({mm[2]})"] += 1
            mm = re.search(r"came into view (\d+) times \((\d+) not posed by the world yet\), their bones ([\d.]+) ms old on "
                           r"average \(most (\d+) ms\), (\d+) of them from before that frame", s)
            if mm:
                came[0] += int(mm[1])
                posed = int(mm[1]) - int(mm[2])
                came[1] += posed
                came[2] += int(mm[5])
                came[3] += float(mm[3]) * posed
        # (the first frame after a load: its slow frame line, when it was one)
        if s.startswith("frame 0: begin"):
            after_frame0 = True
        elif after_frame0 and s.startswith("frame 1: begin"):
            first_frames.append(None)
            after_frame0 = False
        elif after_frame0 and s.startswith("slow frame:"):
            mm = re.match(r"slow frame: ([\d.]+) ms", s)
            vm = re.search(r"viewmodel ([\d.]+)", s)
            first_frames.append((float(mm[1]), float(vm[1]) if vm else None) if mm else None)
            after_frame0 = False
        if s.startswith("slow frame:"):
            mm = re.search(r"draw hud ([\d.]+)", s)
            if mm and " save " not in s:
                hud_slow.append(float(mm[1]))
        if s.startswith("profile poses a frame: "):
            for name, near, poses, ms in re.findall(r"(people on screen|people out of view|creatures on screen|creatures out of"
                                                    r" view) ([\d.]+) near, ([\d.]+) poses ([\d.]+) ms", s):
                pose_groups[name].append((float(near), float(poses), float(ms)))
            split = re.findall(r"([\d.]+) poses [\d.]+ ms \([\d.]+ us each: clock ([\d.]+), bones ([\d.]+)\)", s)
            if split:
                pose_split.append((sum(float(p) * float(c) for p, c, _ in split) / 1000,
                                   sum(float(p) * float(b) for p, _, b in split) / 1000))
        if s.startswith("threads: ") and "given no C library state" in s:
            mm = re.search(r"threads: (\d+) made.*?, (\d+) given", s)
            if mm:
                threads_made, libc_retries = int(mm[1]), int(mm[2])
        if s.startswith("profile sound: "):
            for name, ms in re.findall(r"([a-z][a-z ]*?) ([\d.]+)(?= |$)", s[len("profile sound: "):].replace(" ms a frame", "")):
                sound_parts[name.strip()].append(float(ms))
        if s.startswith("profile world: "):
            for name, key in (("weather", "weather"), ("choosing", "choosing"), ("actors", "actors"), ("posing", "posing"),
                              ("doors", "doors"), ("the rest", "rest")):
                mm = re.search(rf"\b{name} ([\d.]+)", s)
                if mm:
                    world_parts[key].append(float(mm[1]))
            mm = re.search(r"([\d.]+) poses a frame, ([\d.]+) us each", s)
            if mm:
                world_parts["poses a frame"].append(float(mm[1]))
                world_parts["us a pose"].append(float(mm[2]))
            mm = re.search(r"([\d.]+) actors near", s)
            if mm:
                world_parts["actors near"].append(float(mm[1]))
            mm = re.search(r"cpu check (\d+) us", s)
            if mm:
                cpu_check.append(int(mm[1]))
        if s.startswith("ui: icon pages: "):
            icons_line = s[len("ui: icon pages: "):]
        if s.startswith("save: creatures placed by scripts") or s.startswith("save: waiting creatures"):
            placed_lines.append(s)
        if s.startswith("save: loaded") and loaded_at is None:
            loaded_at = t
        if loaded_at is not None and s.startswith("world: ") and (" in sight in " in s or s.split()[1:2] == ["streamed"]):
            detail_lines.append(t)
            if s.split()[1:2] == ["streamed"] and not any(" in sight in " in x for x in detail_kinds):
                around_at = t                 # (the last of the nine loaded before the first past them: logs before #36)
            detail_kinds.append(s)
        if s.startswith("distant: far cells swapped"):
            mm = re.search(r"swapped for their square (\d+) times; a far cell drawn past the near view's end in (\d+) of (\d+)", s)
            if mm:
                distant_swaps += int(mm[1])
                distant_part += int(mm[2])
                distant_frames += int(mm[3])
        if s.startswith("fps "):
            f = float(s.split()[1])
            mm = re.search(r"linearFree (\d+)KB heapUsed (\d+)KB", s)
            # (seconds of play: the loading screens' seconds left out, by the frame rate a loading second has)
            if f >= 5:
                fps.append(f)
                fps_t.append((t, f))
            if mm:
                linfree.append(int(mm[1]) / 1024)
                heap.append(int(mm[2]) / 1024)
        elif s.startswith("profile per frame: update"):
            mm = re.match(r"profile per frame: update ([\d.]+)ms \((.*?)\)", s)
            if mm and float(mm[1]) < 200:
                upd["update"].append(float(mm[1]))
                for k, v in re.findall(r"(\w+) ([\d.]+)", mm[2]):
                    upd[k].append(float(v))
        elif s.startswith("profile draw:"):
            mm = re.search(r"calls disp \d+ rays (\d+)", s)
            if mm:
                rays.append(int(mm[1]))
            mm = re.search(r"rays past a cell (\d+)", s)
            if mm:
                rays_past.append(int(mm[1]))
            parts = dict((k, float(v)) for k, v in re.findall(r"(\w+) ([\d.]+)", s.split(" ms,")[0][len("profile draw:"):]))
            if sum(parts.values()) < 200:
                for k, v in parts.items():
                    drw[k].append(v)
        elif s.startswith("profile other:"):
            for k, v in re.findall(r"(\w+) ([\d.]+)", s[len("profile other:"):]):
                other[k].append(float(v))
        elif s.startswith("view distance"):
            mv = re.match(r"view distance \d+% \(drawn (\d+)%, \w+, limit \d+, ([^)]*)\)", s)
            if mv:
                view_drawn.append(int(mv[1]))
                view_setting[mv[2]] += 1
            mm = re.search(r"(\d+) draws (\d+) triangles", s)
            if mm and int(mm[1]) > 150:          # (outdoors and in towns: menus and interiors have fewer)
                draws.append(int(mm[1]))
                tris.append(int(mm[2]))
        elif s.startswith("slow frame:"):
            mm = re.match(r"slow frame: ([\d.]+) ms \(update ([\d.]+)", s)
            if mm:
                slow.append(float(mm[1]))
                slow_at.append((t, float(mm[1])))
                rest = s.split("):", 1)[1] if "):" in s else ""
                parts = [(float(v), k.strip()) for k, v in re.findall(r"([a-z ]+?) ([\d.]+)", rest)]
                if parts:
                    slow_cause[max(parts)[1]] += 1
        elif re.match(r"cell: .* read in", s):
            mm = re.search(r"read in (\d+) ms: pictures (\d+) \((\d+) KB\) read (\d+), decoded (\d+), made (\d+); the rest of the "
                           r"\.cel (\d+); people (\d+)", s)
            if mm:
                cells.append(tuple(int(x) for x in mm.groups()))
        elif s.startswith("world: streamed"):
            mm = re.search(r"streamed (\S+) in (\d+) ms", s)
            if mm:
                streamed.append(int(mm[2]))
        elif s.startswith("travel:"):
            mm = re.search(r"travel: (.*) in (\d+) ms", s)
            if mm:
                travel.append((mm[1], int(mm[2])))
        elif s.startswith("save:") and "written" in s:
            mm = re.search(r"in (\d+) ms on the writer", s)
            if mm:
                saves.append(int(mm[1]))
            else:
                mm = re.search(r"written \((.*?)\): \d+ KB in (\d+) ms", s)
                if mm:
                    sync_saves.append((mm[1], int(mm[2])))
        elif s.startswith("vfs: card measured") or s.startswith("vfs: archives read"):
            card_probe.append(s)
        elif re.match(r"cell: \S+ card \d+ reads", s):
            mm = re.search(r"card (\d+) reads \((\d+) KB\) (\d+) ms: queue (\d+), seek (\d+), read (\d+), open (\d+); "
                           r"[\d.]+ MB/s; (\d+) while", s)
            if mm:
                cell_card.append(tuple(int(x) for x in mm.groups()))
        elif s.startswith("io: "):
            mm = re.match(r"io: (\S+) (\d+) reads: .*?; (\d+) ms \(queue (\d+), seek (\d+), read (\d+), open (\d+)\), "
                          r"[\d.]+ MB/s, (\d+) while another read ran", s)
            kb = sum(int(x) for x in re.findall(r"\((\d+) KB\)", s))
            if mm:
                row = io_threads[mm[1]]
                for i, v in enumerate([int(mm[2]), kb, int(mm[3]), int(mm[4]), int(mm[5]), int(mm[6]), int(mm[7]), int(mm[8])]):
                    row[i] += v
        elif s.startswith("threads busy:"):
            for k, v in re.findall(r"([\w-]+) (\d+)%", s):
                busy[k].append(int(v))
        elif s.startswith("hud parts a frame:"):
            for k, v, _ in re.findall(r"(\w+) ([\d.]+) ms (\d+) pieces", s):
                hud_parts[k].append(float(v))
        elif s.startswith("hud: ") and "pieces this frame" in s:
            hud_jumps.append(s)
        elif s.startswith("gxm:") and ("known combiner states" in s or "no combiner states known" in s):
            shaders.append(s)
        elif s.startswith("gxm: a combiner state first met in play"):
            mm = re.search(r"ready in (\d+) ms", s)
            if mm:
                play_shaders.append(int(mm[1]))
        elif s.startswith("display:") and "capped" in s:
            mm = re.search(r"held 1 refresh (\d+), 2 (\d+), 3 (\d+), 4\+ (\d+), late (\d+), clock reset (\d+)", s)
            if mm:
                for i in range(6):
                    paced[i] += int(mm[i + 1])
        elif s.startswith("distant:") and "built in" in s:
            mm = re.search(r"(\d+) cells built in (\d+) ms", s)
            if mm:
                distant.append((int(mm[1]), int(mm[2])))
            mm = re.search(r"the card (\d+) ms of it", s)
            if mm:
                distant_card.append(int(mm[1]))
        elif re.match(r"ai: \S+ took", s):
            ai_slow.append(s)
        elif s.startswith("heap: ") and "biggest free block" in s:
            mm = re.match(r"heap: (\d+)KB used, \d+KB peak, (\d+)KB in the biggest free block.*?(?:distant block (\d+)KB)?$", s)
            if mm:
                heap_lines.append((t, int(mm[1]), int(mm[2]), int(mm[3]) if mm[3] is not None else None))
        elif s.startswith("vfs: checking the kept list"):
            check_from = t
        elif s.startswith("vfs: the kept list") or s.startswith("vfs: Data Files changed"):
            check_to = t
            vfs_list.append(s)
        elif s.startswith("textures: ") and "Session:" in s:
            tex_lines.append(s)
        elif s.startswith("textures kept: ") and "Session:" in s:
            kept_line = s
        elif s.startswith("world: read ") and " objects (" in s:
            mm = re.match(r"world: read (\S+) objects \(\d+\) in (\d+) ms(?: \(card ([\d.]+), text ([\d.]+)\))?(, for a script)?", s)
            if mm and mm[5]:
                script_reads.append((mm[1], int(mm[2]), float(mm[3]), float(mm[4])))
        elif s.startswith("distant: big objects"):
            distant_keep.append(s)
        elif s.startswith("vfs: ") and ("loose files" in s or "kept list" in s or "Data Files changed" in s):
            vfs_list.append(s)
        elif s.startswith("ai parts a frame"):
            for k, v in re.findall(r"([a-z ]+?) ([\d.]+)(?:,|;)", s.split("):", 1)[-1]):
                ai_parts[k.strip()].append(float(v))
    out.append(f"frame rate a second (play only): {summary(fps, ' fps', 1)}; under 20 fps {sum(f < 20 for f in fps)} s, "
               f"under 30 {sum(f < 30 for f in fps)} s of {len(fps)}")
    out.append("update ms: " + ", ".join(f"{k} {st.mean(v):.2f}" for k, v in upd.items() if v) if upd else "update: missing")
    out.append("draw ms: " + ", ".join(f"{k} {st.mean(v):.2f} (p95 {pct(v, 95):.2f})" for k, v in drw.items()
                                       if v and st.mean(v) > 0.05) if drw else "draw: missing")
    out.append("other ms: " + ", ".join(f"{k} {st.mean(v):.2f}" for k, v in other.items() if v and st.mean(v) > 0.05))
    out.append(f"draws a frame (outdoors, >150): {summary(draws, '', 0)}")
    out.append(f"triangles a frame (same seconds): {summary(tris, '', 0)}")
    out.append(f"slow frames: {len(slow)}, {summary(slow, ' ms', 0)}; biggest part: "
               + ", ".join(f"{k} {n}" for k, n in slow_cause.most_common(8)))
    if cells:
        cols = list(zip(*cells))
        names = ["total", "pictures", "KB", "read", "decoded", "made", "rest of .cel", "people"]
        out.append(f"cells read: {len(cells)}; mean ms: " + ", ".join(f"{n} {st.mean(c):.0f}" for n, c in zip(names, cols))
                   + f"; median total {pct(cols[0], 50)}, p95 {pct(cols[0], 95)}")
    else:
        out.append("cells read: missing")
    out.append(f"cells streamed in the background: {summary(streamed, ' ms', 0)}")
    out.append("travel: " + ("; ".join(f"{n} {ms} ms" for n, ms in travel) or "none"))
    out.append(f"saves written: {summary(saves, ' ms', 0)}")
    out.append("distant builds: " + (f"{len(distant)}, {summary([ms for _, ms in distant], ' ms', 0)}" if distant else "none"))
    out.append(f"ai slow people: {len(ai_slow)}" + ("".join("\n  " + a for a in ai_slow[:8])))
    out.append("synchronous saves (the frame held): " + ("; ".join(f"{p} {ms} ms" for p, ms in sync_saves) or "none"))
    if distant_card:
        out.append(f"distant builds' card time: {summary(distant_card, ' ms', 0)}")
    # The card (#29)
    out.append("card measured at startup: " + (("\n  " + "\n  ".join(card_probe)) if card_probe else "missing (before #29)"))
    if cell_card:
        c = list(zip(*cell_card))
        tot = sum(c[2]) or 1
        out.append(f"cells' card reads (slow cells, {len(cell_card)}): {sum(c[1]) / 1024:.1f} MB in {sum(c[2]) / 1000:.1f} s "
                   f"({sum(c[1]) / 1024 / (tot / 1000):.2f} MB/s): queue {100 * sum(c[3]) / tot:.0f}%, seek {100 * sum(c[4]) / tot:.0f}%, "
                   f"read {100 * sum(c[5]) / tot:.0f}%, open {100 * sum(c[6]) / tot:.0f}%; {sum(c[7])} of {sum(c[0])} reads "
                   f"while another ran")
    else:
        out.append("cells' card reads: missing (before #29)")
    if io_threads:
        out.append("card reads by thread (whole log):")
        for name, (n, kb, ms, q, sk, rd, op, ov) in sorted(io_threads.items(), key=lambda kv: -kv[1][2]):
            out.append(f"  {name}: {n} reads, {kb / 1024:.1f} MB, {ms / 1000:.1f} s ({kb / 1024 / max(ms, 1) * 1000:.2f} MB/s): "
                       f"queue {q / 1000:.1f} s, seek {sk / 1000:.1f}, read {rd / 1000:.1f}, open {op / 1000:.1f}; {ov} while another ran")
    out.append("threads busy (share of a core, mean of the 10 s lines): "
               + (", ".join(f"{k} {st.mean(v):.0f}% (max {max(v)}%)" for k, v in busy.items()) if busy else "missing (before #29)"))
    out.append("hud parts ms a frame (in its costly seconds): "
               + (", ".join(f"{k} {st.mean(v):.2f}" for k, v in hud_parts.items()) if hud_parts else "none logged"))
    out.append(f"hud piece jumps: {len(hud_jumps)}" + "".join("\n  " + j for j in hud_jumps[:6]))
    out.append("shaders at startup: " + ("; ".join(shaders) if shaders else "missing (before #29)"))
    out.append(f"shaders first met in play: {summary(play_shaders, ' ms', 0)}")
    if any(paced):
        n = sum(paced[:4]) or 1
        out.append(f"paced display: held 1 refresh {100 * paced[0] / n:.1f}%, 2 {100 * paced[1] / n:.1f}%, 3 {100 * paced[2] / n:.1f}%, "
                   f"4+ {100 * paced[3] / n:.1f}% of {n} frames; late {paced[4]}, clock reset {paced[5]}")
    # #30's
    if view_drawn:
        out.append(f"view drawn (10 s lines): {summary(view_drawn, '%', 0)}; setting: "
                   + ", ".join(f"{k} {n}" for k, n in view_setting.most_common()))
    else:
        out.append("view drawn: missing (before #30)")
    if tex_lines:
        mm = re.search(r"Session: (\d+) loaded \((\d+) KB\), (\d+) again \((\d+) KB, (\d+) ms\)", tex_lines[-1])
        within = [0, 0, 0, 0]
        for ln in tex_lines:
            w = re.search(r"within 10 s (\d+), a minute (\d+), 5 minutes (\d+), later (\d+)", ln)
            if w:
                within = [a + int(b) for a, b in zip(within, w.groups())]
        if mm:
            out.append(f"textures read again after being let go: {mm[3]} of {mm[1]} loads ({int(mm[4]) / 1024:.1f} of "
                       f"{int(mm[2]) / 1024:.1f} MB, {int(mm[5])} ms of loading); gone under 10 s {within[0]}, under a minute "
                       f"{within[1]}, under 5 minutes {within[2]}, longer {within[3]}")
        if kept_line:
            out.append("textures kept (#36): " + kept_line[len("textures kept: "):])
    if script_reads:
        out.append(f"cells' objects read for a script (#36): {len(script_reads)}, {sum(r[1] for r in script_reads)} ms in all "
                   f"(card {sum(r[2] for r in script_reads):.0f}, text {sum(r[3] for r in script_reads):.0f}); slowest "
                   + ", ".join(f"{r[0]} {r[1]} ms" for r in sorted(script_reads, key=lambda r: -r[1])[:3]))
    else:
        out.append("textures read again: missing (before #30)")
    out.append("distant objects kept: " + ("\n  " + "\n  ".join(distant_keep) if distant_keep else "missing (before #30)"))
    out.append("file list: " + ("\n  " + "\n  ".join(vfs_list) if vfs_list else "missing (before #30)"))
    if heap_lines:
        used = [h[1] for h in heap_lines]
        big = [h[2] for h in heap_lines]
        held = [h[3] for h in heap_lines if h[3] is not None]
        span = (heap_lines[-1][0] - heap_lines[0][0]) / 1000      # (the log's stamps are milliseconds)
        out.append(f"heap over the session ({len(heap_lines)} lines, {span / 60:.1f} min): used {min(used) / 1024:.0f}-"
                   f"{max(used) / 1024:.0f} MB (last {used[-1] / 1024:.0f}), biggest free block min {min(big) / 1024:.0f} MB"
                   + (f", distant block held {held[0] // 1024} MB at first, {held[-1] // 1024} MB at the end" if held else ""))
    if check_from is not None:
        end = check_to if check_to is not None else (slow_at[-1][0] if slow_at else check_from)
        during = [ms for at, ms in slow_at if check_from <= at <= end]
        out.append(f"file check in the background: {(end - check_from) / 1000:.1f} s"
                   + ("" if check_to is not None else " (no end logged)")
                   + f"; slow frames meanwhile {len(during)}" + (f", worst {max(during):.0f} ms" if during else ""))
    out.append("ai parts ms a frame: " + (", ".join(f"{k} {st.mean(v):.2f}" for k, v in ai_parts.items()) if ai_parts
                                          else "missing (before #30)"))
    out.append(f"linear free MB: min {min(linfree):.0f}" if linfree else "linear free: missing")
    out.append(f"heap used MB: max {max(heap):.0f}" if heap else "heap: missing")
    has31 = any("distant: far cells swapped" in ln for ln in lines)
    out.append(f"distant squares swapped (flicker count): {distant_swaps}; a far cell past the near view in {distant_part}"
               f" frames" if has31 else "distant squares swapped: missing (before #31)")
    out.append(f"threads: {threads_made} made, {libc_retries} given no C library state at first"
               if threads_made is not None else "threads: missing (before #32)")
    if world_parts:
        out.append("world update per frame (ms, mean): " + ", ".join(
            f"{k} {st.mean(v):.2f}" for k, v in world_parts.items() if v and k not in ("poses a frame", "us a pose", "actors near")))
        for k in ("poses a frame", "us a pose", "actors near"):
            if world_parts[k]:
                out.append(f"  {k}: {summary(world_parts[k], '', 1)}")
    if sound_parts:
        out.append("sounds per frame (ms, mean): " + ", ".join(f"{k} {st.mean(v):.2f}" for k, v in sound_parts.items() if v))
    if cpu_check:
        out.append(f"cpu check on the main thread (fixed work, us): {summary(cpu_check, '', 0)}")
    # (#34's)
    if fight[0]:
        out.append(f"attack on sight: looked at {fight[0]} times ({fight[1]} people, {fight[2]} creatures); {fight[3]} of the "
                   f"people's answered without the disposition ({100 * fight[3] / max(1, fight[1]):.0f}%)")
    else:
        out.append("attack on sight: missing (before #34)")
    if fight_check_on:
        out.append(f"fightcheck on: {fight_check[0]} shortcuts worked out in full as well, {fight_check[1]} disagreed"
                   + (f"; {fight_more[0]} side checks from every loaded actor, {fight_more[1]} disagreed; {fight_more[2]} rays "
                      f"past a cell walked all the same, {fight_more[3]} disagreed" if fight_more[0] or fight_more[2] else "")
                   + "".join("\n  " + d for d in fight_disagree[:5]))
    # (#40's)
    if rays:
        out.append(f"sight-line ray tests a frame: {summary(rays, '', 0)}"
                   + (f"; past a cell, no triangle looked at: {summary(rays_past, '', 0)}" if rays_past
                      else " (the cells passed by: missing, before #40)"))
    if sight_skip[0]:
        out.append(f"attack on sight, once aware: {sight_skip[0]} would attack; {sight_skip[1]} of them couldn't fight the "
                   f"player there, no line of sight traced ({100 * sight_skip[1] / sight_skip[0]:.0f}%)")
    if combat_parts:
        out.append("ai combat parts ms a frame: " + ", ".join(f"{k} {st.mean(v):.2f}" for k, v in combat_parts.items()))
    if falls:
        out.append(f"actors falling over 200 units: {len(falls)}" + "".join("\n  " + f for f in falls[:8]))
    for i, ff in enumerate(first_frames):
        out.append(f"first frame after load {i + 1}: " + ("not a slow frame" if ff is None else
                   f"{ff[0]:.0f} ms" + (f" (the arms {ff[1]:.0f} of it)" if ff[1] is not None else "")))
    for r in readahead:
        out.append(f"read ahead: {r}")
    for m in map_lines:
        out.append(f"map: {m}")
    if pose_groups:
        out.append("posing a frame, by whom (mean): " + "; ".join(
            f"{k} {st.mean(x[0] for x in v):.1f} near, {st.mean(x[1] for x in v):.1f} poses, {st.mean(x[2] for x in v):.2f} ms"
            for k, v in pose_groups.items()))
    # (#35's)
    if pose_split:
        out.append(f"posing a frame, its clock {st.mean(c for c, _ in pose_split):.2f} ms and its bones "
                   f"{st.mean(b for _, b in pose_split):.2f} ms (mean)")
    if motion:
        out.append("motion setting (posing rates a second): " + ", ".join(k for k, _ in motion.most_common()))
    if came[0]:
        out.append(f"came into view: {came[0]} times, {came[2]} of them with bones from before that frame; their bones "
                   f"{came[3] / max(1, came[1]):.0f} ms old on average")
    if offscreen_on:
        o = offscreen
        out.append(f"offscreenposes on: bones left behind {o[0]} times, worked out again {o[1]}; brought up to the clock {o[2]} "
                   f"before the view test, {o[3]} after it (none expected), {o[4]} for effects; {o[5]} checked for being left "
                   f"out wrongly, {o[6]} were (none expected)")
    for tr in terrain:
        f = lambda v: "not yet" if v is None else f"{v} s"
        out.append(f"terrain {tr['kind']} {tr['cell']}: around you {f(tr['around'])}, in front {f(tr['front'])}, all in view "
                   f"{f(tr['all'])}" + (f" ({tr['cut']})" if tr['cut'] else ""))
    if loose_folders:
        out.append("loose files opened, by folder: " + "; ".join(
            f"{k} {v[0]} ({v[1] / v[0]:.1f} ms each, {v[2]} over 50 ms)" for k, v in sorted(loose_folders.items(),
                                                                                       key=lambda kv: -kv[1][0])))
    if map_check_on:
        out.append(f"mapcheck on: {map_check[0]} places compared with the way before #35, {map_check[1]} different")
    # (#37's)
    for i, h in enumerate(hud_first):
        out.append(f"hud first drawn after load {i + 1} (ms from its first frame): " + ", ".join(
            f"{k} {'-' if v is None else v}" for k, v in h.items()))
    if theme_kept:
        out.append(f"interface theme kept at {theme_kept} loads (icons not read again)")
    if conv_folders:
        out.append("converted files opened, by folder: " + "; ".join(
            f"{k} {v[0]} ({v[1] / v[0]:.1f} ms each, {v[2]} over 50 ms)" for k, v in sorted(conv_folders.items(),
                                                                                       key=lambda kv: -kv[1][0])))
    if sum(blows):
        n = sum(blows)
        out.append(f"enemy blows: {n} (landed {blows[0]}, the dice missed {blows[1]}, out of reach {blows[2]}, too high or low "
                   f"{blows[3]}, not facing {blows[4]})" + (f"; one enemy's blows {st.mean(blow_gap):.2f} s apart on average"
                                                            if blow_gap else "") + (f"; {blow_each} logged one by one (blowlog)" if blow_each else ""))
    if script_inside:
        out.append(f"scriptprofile: {script_inside}")
    for d in data_summary:
        out.append(f"data: {d}")
    if clip_lines:
        out.append(f"clipcheck: {len(clip_lines)} lines" + "".join("\n  " + c for c in clip_lines[:25]))
    if layout_lines:
        out.append(f"layoutcheck: {len(layout_lines)} problems" + "".join("\n  " + c for c in layout_lines[:25]))
    if icons_line:
        out.append(f"icon pages: {icons_line}")
    out.extend(placed_lines)
    # (the view whole in detail: the last cell to arrive after the save's, before play went 10 s without one)
    detail_s = None
    if loaded_at is not None and detail_lines:
        last = loaded_at
        for tt in detail_lines:
            if tt - last > 10000:
                break
            last = tt
        detail_s = round((last - loaded_at) / 1000, 1)
        out.append(f"after the save loaded, the cells in view all in detail after {detail_s} s")
    # (#38) The session's parts, by its "mark:" lines: fights against the rest, and a short timeline
    parts = {"fight": None, "calm": None}
    if marks and fps_t:
        spans, start = [], None
        for tt, mk in marks:
            if mk.startswith("fight begins"):
                start = tt
            elif mk.startswith("fight ends") and start is not None:
                spans.append((start, tt))
                start = None
        if start is not None:
            spans.append((start, fps_t[-1][0] + 1))
        inside = [f for tt, f in fps_t if any(a <= tt < b for a, b in spans)]
        outside = [f for tt, f in fps_t if not any(a <= tt < b for a, b in spans)]
        parts = {"fight": round(st.mean(inside), 1) if inside else None,
                 "calm": round(st.mean(outside), 1) if outside else None}
    if launch:
        out.insert(2, f"launch: {launch}; switches: {switches or '-'}"
                   + (f"; the Vita had been on {vita_on} min before it" if vita_on is not None else ""))
    if measure_pct:
        out.append(f"always-on checks: {st.mean(measure_pct):.2f}% of the frames' time on average, at most {max(measure_pct):.2f}%")
    if marks:
        out.append(f"fps in fights {parts['fight'] if parts['fight'] is not None else '-'}, outside fights "
                   f"{parts['calm'] if parts['calm'] is not None else '-'}")
        out.append(f"timeline ({len(marks)} marks" + (", the first 60" if len(marks) > 60 else "") + "):" + "".join(
            f"\n  {tt / 1000:7.1f} s  {mk}" for tt, mk in marks[:60]))
    if clip_rounds:
        out.append(f"clipcheck: {clip_rounds} rounds found someone standing wrong")
    if bench:
        out.append("benchmark:" + "".join("\n  " + b["line"] for b in bench))
        odd = [b["pass"] for b in bench if b["like for like"] == "no"]
        if odd:
            out.append(f"  WARNING: the {', '.join(odd)} pass{'es' if len(odd) > 1 else ''} did not follow the route as "
                       "recorded (held up, skipped part of it, or stopped short): not comparable with the other runs as equal")
    # The numbers --compare puts side by side (None: not in this log)
    n = sum(paced[:4])
    report.metrics = {
        "conditions: save loaded": loaded_save,
        "conditions: frame rate setting": ", ".join(k for k, _ in view_setting.most_common()) or None,
        "conditions: travel": ", ".join(nm for nm, _ in travel) or None,
        "seconds of play": len(fps) or None,
        "fps mean": round(st.mean(fps), 1) if fps else None,
        "fps median": round(pct(fps, 50), 1) if fps else None,
        "seconds under 30 fps": sum(1 for f in fps if f < 30) if fps else None,
        "update ms (mean)": round(st.mean(upd["update"]), 2) if upd["update"] else None,
        "ai ms (mean)": round(st.mean(upd["ai"]), 2) if upd["ai"] else None,
        "draw ms (sum of parts, mean)": round(sum(st.mean(v) for v in drw.values() if v), 2) if drw else None,
        "slow frames": len(slow),
        "slow frame p95 ms": pct(slow, 95) if slow else None,
        "slow frame max ms": max(slow) if slow else None,
        "distant builds over the threshold": len(distant),
        "distant build max ms": max(ms for _, ms in distant) if distant else None,
        "cells streamed, mean ms": round(st.mean(streamed)) if streamed else None,
        "cells streamed, p95 ms": pct(streamed, 95) if streamed else None,
        "paced: frames held 2 refreshes %": round(100 * paced[1] / n, 1) if n else None,
        "paced: late frames": paced[4] if n else None,
        "view drawn % (mean)": round(st.mean(view_drawn)) if view_drawn else None,
        "distant squares swapped (flicker)": distant_swaps if has31 else None,
        "after loading: view in detail s": detail_s,
        "threads made": threads_made,
        "world: posing ms a frame": round(st.mean(world_parts["posing"]), 2) if world_parts["posing"] else None,
        "world: poses a frame": round(st.mean(world_parts["poses a frame"]), 1) if world_parts["poses a frame"] else None,
        "world: us a pose": round(st.mean(world_parts["us a pose"]), 1) if world_parts["us a pose"] else None,
        "cpu check us (median)": pct(cpu_check, 50) if cpu_check else None,
        "attack check: people answered without disposition %": round(100 * fight[3] / fight[1]) if fight[1] else None,
        "fightcheck: disagreements": fight_check[1] if fight_check_on else None,
        "first frame after the load ms": (round(first_frames[0][0]) if first_frames[0] else "not slow") if first_frames else None,
        "slow frames: worst draw hud ms": round(max(hud_slow)) if hud_slow else None,
        **{f"poses: {k} ms": round(st.mean(x[2] for x in v), 2) if v else None
           for k, v in ((k, pose_groups.get(k)) for k in ("people on screen", "people out of view", "creatures on screen",
                                                           "creatures out of view"))},
        "conditions: motion setting": ", ".join(k for k, _ in motion.most_common()) or None,
        "conditions: offscreenposes": ("on" if offscreen_on else "off") if motion else None,
        "poses: clock ms a frame": round(st.mean(c for c, _ in pose_split), 2) if pose_split else None,
        "poses: bones ms a frame": round(st.mean(b for _, b in pose_split), 2) if pose_split else None,
        "came into view: bones from before that frame %": round(100 * came[2] / came[1]) if came[1] else None,
        "offscreenposes: left out wrongly": offscreen[6] if offscreen_on else None,
        "offscreenposes: brought up after the view test": offscreen[3] if offscreen_on else None,
        "map: marker sizes ms": round(max(map_sizes), 1) if map_sizes else None,
        "mapcheck: differences": map_check[1] if map_check_on else None,
        **terrain_metrics(terrain, round((around_at - loaded_at) / 1000, 1) if around_at and loaded_at else None,
                          detail_s),
        "card: read in pieces of": read_pieces,
        "conditions: textures kept": keep_textures,
        "textures: read again after let go (session)": int(re.search(r"Session: \d+ loaded \(\d+ KB\), (\d+) again", tex_lines[-1])[1])
        if tex_lines and re.search(r"Session: \d+ loaded \(\d+ KB\), (\d+) again", tex_lines[-1]) else None,
        "textures: re-read ms (session)": int(re.search(r"again \(\d+ KB, (\d+) ms\)", tex_lines[-1])[1])
        if tex_lines and re.search(r"again \(\d+ KB, (\d+) ms\)", tex_lines[-1]) else None,
        "textures kept: taken again without a read (session)": int(re.search(r"Session: (\d+) taken again", kept_line)[1])
        if kept_line else None,
        "cells read for a script: count": len(script_reads) if script_reads else None,
        "cells read for a script: ms each": round(sum(r[1] for r in script_reads) / len(script_reads)) if script_reads else None,
        "cells read for a script: card ms each": round(sum(r[2] for r in script_reads) / len(script_reads)) if script_reads else None,
        "loose opens: textures (count)": loose_folders["textures"][0] if loose_folders else None,
        "loose opens: textures ms each": round(loose_folders["textures"][1] / loose_folders["textures"][0], 1)
        if loose_folders and loose_folders["textures"][0] else None,
        "loose opens: all folders ms each": round(sum(v[1] for v in loose_folders.values())
                                                  / max(1, sum(v[0] for v in loose_folders.values())), 1)
        if loose_folders else None,
        "hud: map picture first drawn ms": hud_first[0]["map picture"] if hud_first else None,
        "hud: weapon icon first drawn ms": hud_first[0]["weapon icon"] if hud_first else None,
        "hud: spell icon first drawn ms": hud_first[0]["spell icon"] if hud_first else None,
        "hud: magic at work first drawn ms": hud_first[0]["magic at work"] if hud_first else None,
        "interface theme kept at loads": theme_kept if any("ui: font " in ln for ln in lines) else None,
        "converted opens: cells ms each": round(conv_folders["cells"][1] / conv_folders["cells"][0], 1)
        if conv_folders and conv_folders["cells"][0] else None,
        "converted opens: fp (clothes, body) ms each": round(conv_folders["fp"][1] / conv_folders["fp"][0], 1)
        if conv_folders and conv_folders["fp"][0] else None,
        "converted opens: over 50 ms": sum(v[2] for v in conv_folders.values()) if conv_folders else None,
        "enemy blows": sum(blows) if sum(blows) else None,
        "enemy blows: landed %": round(100 * blows[0] / sum(blows)) if sum(blows) else None,
        "enemy blows: out of reach or too high/low %": round(100 * (blows[2] + blows[3]) / sum(blows)) if sum(blows) else None,
        "enemy blows: s apart (mean)": round(st.mean(blow_gap), 2) if blow_gap else None,
        # (#38: always on, so counted in any log from #38 on; before, only when its file was there)
        "clipcheck lines": len(clip_lines) if launch or any("clipcheck: on" in ln for ln in lines) else None,
        "layoutcheck problems": len(layout_lines) if launch or any("layoutcheck: on" in ln for ln in lines) else None,
        "conditions: launch": launch,
        "conditions: switches": switches,
        "conditions: Vita on before the start (min)": vita_on,
        "conditions: benchmark settings": bench_settings,
        "always-on checks % of frame time (mean)": round(st.mean(measure_pct), 2) if measure_pct else None,
        "fps in fights (mean)": parts["fight"],
        "fps outside fights (mean)": parts["calm"],
        "notes taken": sum(1 for _, m in marks if m.startswith("note ux0")) if launch else None,
        "settings changed": sum(1 for _, m in marks if m.startswith("setting ")) if launch else None,
        **{f"benchmark {b['pass']}: {k}": b[k] for b in bench for k in ("fps", "low", "average ms", "pauses", "route walked %", "held up",
                                                                       "skipped", "like for like") if b[k] is not None},
        "startup: Data Files listed in ms": startup_list,
        "file check in the background s": round(((check_to or check_from) - check_from) / 1000, 1) if check_from is not None else None,
        "heap used MB (max)": round(max(heap)) if heap else None,
        "biggest free block MB (min)": round(min(h[2] for h in heap_lines) / 1024) if heap_lines else None,
        "linear free MB (min)": round(min(linfree)) if linfree else None,
        # (#40's)
        "sight rays a frame (mean)": round(st.mean(rays)) if rays else None,
        "sight rays past a cell a frame (mean)": round(st.mean(rays_past)) if rays_past else None,
        "attack on sight: no line of sight needed %": round(100 * sight_skip[1] / sight_skip[0]) if sight_skip[0] else None,
        "ai combat: lines of sight ms a frame": round(st.mean(combat_parts["lines of sight"]), 2)
        if combat_parts["lines of sight"] else None,
        "ai combat: chasing ms a frame": round(st.mean(combat_parts["chasing"]), 2) if combat_parts["chasing"] else None,
        "fightcheck: side and ray disagreements": fight_more[1] + fight_more[3] if fight_more[0] or fight_more[2] else None,
        "actors falling over 200 units": len(falls) if launch else None,
    }
    return "\n".join(out)


def compare(paths):
    """The same numbers from several logs side by side (a build against the last ones, on the same route and settings).
    The conditions rows first: a comparison is only fair where they match"""
    cols = []
    for p in paths:
        report(p)
        cols.append(report.metrics)
    names = [os.path.basename(p)[:22] for p in paths]
    # (#38) A benchmark pass that didn't follow the route as recorded walked a different route: said first, above the table
    warn = [f"{n}: {k[len('benchmark '):-len(': like for like')]}" for n, c in zip(names, cols) for k, v in c.items()
            if k.endswith(": like for like") and v == "no"]
    width = max(len(k) for k in cols[0])
    lines = [" " * width + "  " + "  ".join(f"{n:>22}" for n in names)]
    for key in cols[0]:
        cells = ["-" if c.get(key) is None else str(c[key]) for c in cols]
        if key.startswith("conditions") and key != "conditions: benchmark settings":
            cells = [c[-22:] for c in cells]
        elif key == "conditions: benchmark settings":
            # (too long for a column: said once when all agree, else in the warning above)
            cells = ["same" if len({c for c in cells if c != "-"}) <= 1 and c != "-" else c[:22] for c in cells]
        lines.append(f"{key:<{width}}  " + "  ".join(f"{c:>22}" for c in cells))
    # (#38) runs at different benchmark settings: their numbers differ for that reason too
    sets = {c.get("conditions: benchmark settings") for c in cols if c.get("conditions: benchmark settings")}
    if len(sets) > 1:
        lines.insert(0, "WARNING: these runs used different benchmark settings, so their numbers are not like for like: "
                        + "; ".join(f"{n}: {c.get('conditions: benchmark settings') or '-'}" for n, c in zip(names, cols)))
    if warn:
        lines.insert(0, "WARNING: these benchmark passes did not follow the route as recorded (held up, skipped part of it "
                        "or stopped short); their numbers are not like for like with the others: " + "; ".join(warn))
    return "\n".join(lines)


def from_zip(path, workdir):
    """(#38) Pack logs' file: each launch's log in it (a launch's whole log over its "so far" copy), then the notes and the
    benchmark's results as they are. Returns (logs written out to read, the other files' text)"""
    z = zipfile.ZipFile(path)
    logs, extra = {}, []
    for name in sorted(z.namelist()):
        data = z.read(name).decode("utf-8", errors="replace")
        if name.startswith("logs/") and name.endswith(".txt"):
            launch = os.path.basename(name)[:-4]
            whole = not launch.endswith("_so-far")
            launch = launch[:-len("_so-far")] if not whole else launch
            if launch not in logs or (whole and len(data) >= len(logs[launch])):
                logs[launch] = data
        elif name.startswith("notes/") and name.endswith(".txt") or name.startswith("benchmark/") or name in ("crash.txt", "watchdog.txt"):
            extra.append((name, data))
    os.makedirs(workdir, exist_ok=True)
    out = []
    for launch, data in logs.items():
        f = os.path.join(workdir, launch + ".txt")
        open(f, "w", encoding="utf-8").write(data)
        out.append(f)
    return out, extra


def your_notes(logs, extra):
    """(#42) The player's own notes first, whole: for each "Note this moment", when and where, its picture, and what they
    typed. What they typed stood at the end of a note's file, under the log's last 64 lines, and the note was printed cut
    at 6000 characters below the launches: it was missed, build after build. From the notes' files when there are any
    (the line can be anywhere in an older note), else from the logs' "mark: note" lines."""
    out = []
    notes = [(n, d) for n, d in extra if n.startswith("notes/") and n.endswith(".txt")]
    for name, data in notes:
        get = lambda key: next((ln[len(key):].strip() for ln in data.splitlines() if ln.startswith(key)), "")
        said = get("you said:") or "(nothing typed)"
        out.append(f"- {os.path.basename(name)[:-4]}: \"{said}\"\n    where: {get('where:')}; {get('time:')}"
                   f"\n    picture: {os.path.basename(get('picture:')) or 'none'}")
    if not notes:
        for f in logs:
            for ln in open(f, encoding="utf-8", errors="replace"):
                if "mark: note says:" in ln:
                    out.append(f"- {os.path.basename(f)[:-4]} at {ln.split(']')[0].strip('[ ')} ms: \""
                               f"{ln.split('mark: note says:', 1)[1].strip()}\"")
    if not out:
        return ""
    return "# YOUR NOTES (what the player typed: read these first)\n" + "\n".join(out) + "\n"


def main(argv):
    history = None
    if argv[:1] == ["--history"]:
        history, argv = int(argv[1]), argv[2:]
    if argv[:1] == ["--compare"]:
        print(compare(argv[1:]))
        return 0
    seen = {}
    every_log, every_extra = [], []
    for p in argv:
        if p.endswith(".zip"):
            logs, extra = from_zip(p, os.path.join(os.path.dirname(os.path.abspath(p)), os.path.basename(p)[:-4] + "-logs"))
            every_log += logs
            every_extra += extra
        else:
            every_log.append(p)
    first = your_notes(every_log, every_extra)
    if first:
        print(first)
    for p in argv:
        if p.endswith(".zip"):
            logs, extra = from_zip(p, os.path.join(os.path.dirname(os.path.abspath(p)), os.path.basename(p)[:-4] + "-logs"))
            print(f"# {p}: {len(logs)} launches' logs, {sum(1 for n, _ in extra if n.startswith('notes/'))} notes\n")
            for f in logs:
                print(report(f) + "\n")
                seen[os.path.basename(f)] = report.metrics
            for name, data in extra:
                print(f"## {name}\n{data.strip()[:6000]}\n")
        else:
            print(report(p) + "\n")
            seen[os.path.basename(p)] = report.metrics
    if history is not None and seen:
        d = os.path.join(os.path.dirname(os.path.abspath(__file__)), "history")
        os.makedirs(d, exist_ok=True)
        f = os.path.join(d, f"build{history}.json")
        json.dump(seen, open(f, "w"), indent=1, default=str)
        print(f"(the numbers kept in {f})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
