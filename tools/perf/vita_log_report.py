"""What a Vita-Wind log says about performance: one report a log, the same measurements every time, so that builds can
be compared (BUILD_PERFORMANCE_HISTORY.md). Only what the log states: a measurement the log lacks is reported missing.

    python3 tools/perf/vita_log_report.py <log.txt> [more logs...]
"""
import re
import statistics as st
import sys
from collections import Counter, defaultdict

NUM = r"(-?[\d.]+)"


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
    for ln in lines:
        m = re.match(r"\[(\d+)\] (.*)", ln)
        if not m:
            continue
        t, s = int(m[1]), m[2]
        if s.startswith("fps "):
            f = float(s.split()[1])
            mm = re.search(r"linearFree (\d+)KB heapUsed (\d+)KB", s)
            # (seconds of play: the loading screens' seconds left out, by the frame rate a loading second has)
            if f >= 5:
                fps.append(f)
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
            parts = dict((k, float(v)) for k, v in re.findall(r"(\w+) ([\d.]+)", s.split(" ms,")[0][len("profile draw:"):]))
            if sum(parts.values()) < 200:
                for k, v in parts.items():
                    drw[k].append(v)
        elif s.startswith("profile other:"):
            for k, v in re.findall(r"(\w+) ([\d.]+)", s[len("profile other:"):]):
                other[k].append(float(v))
        elif s.startswith("view distance"):
            mm = re.search(r"(\d+) draws (\d+) triangles", s)
            if mm and int(mm[1]) > 150:          # (outdoors and in towns: menus and interiors have fewer)
                draws.append(int(mm[1]))
                tris.append(int(mm[2]))
        elif s.startswith("slow frame:"):
            mm = re.match(r"slow frame: ([\d.]+) ms \(update ([\d.]+)", s)
            if mm:
                slow.append(float(mm[1]))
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
    out.append(f"linear free MB: min {min(linfree):.0f}" if linfree else "linear free: missing")
    out.append(f"heap used MB: max {max(heap):.0f}" if heap else "heap: missing")
    return "\n".join(out)


if __name__ == "__main__":
    for p in sys.argv[1:]:
        print(report(p) + "\n")
