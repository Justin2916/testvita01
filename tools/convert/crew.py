"""How many processes convert cells, and the processes themselves: their number can change while they work (the converter's
window, tools/converter/app.py), one that dies (out of memory) costs its two cells and not the run.
"""
import os
import re
import struct
import sys
import zlib
from collections import deque
from pathlib import Path

# A worker takes some 300 MB (kit.py; each loaded the whole game for itself once, 2 GB and more, and a PC with many threads ran
# out of memory: issue 145). They are counted at WORKER_MB each, with the main process's share (1.2 GB) and some room for the
# rest of the PC kept free. Each is replaced after CHUNKS chunks of cells, whatever may have piled up in it.
CHUNKS = 200
CHUNK = 2
WORKER_MB = 400
KEEP_FREE_MB = 2200


def free_mb():
    """Free physical memory in MB (Windows, macOS and Linux; None elsewhere)."""
    if sys.platform == "darwin":
        try:
            import subprocess
            said = subprocess.run(["vm_stat"], capture_output=True, text=True).stdout
            page = int(re.search(r"page size of (\d+)", said)[1])
            # (what it calls inactive, speculative and purgeable is given up as soon as something asks)
            pages = sum(int(re.search(rf"Pages {k}:\s+(\d+)", said)[1]) for k in ("free", "inactive", "speculative", "purgeable"))
            return pages * page // (1024 * 1024)
        except Exception:
            return None
    if os.name != "nt":
        try:
            for line in Path("/proc/meminfo").read_text().splitlines():
                if line.startswith("MemAvailable:"):
                    return int(line.split()[1]) // 1024
        except Exception:
            pass
        return None
    try:
        import ctypes

        class MemStatus(ctypes.Structure):
            _fields_ = [("len", ctypes.c_ulong), ("load", ctypes.c_ulong), ("total", ctypes.c_ulonglong),
                        ("avail", ctypes.c_ulonglong), ("tpage", ctypes.c_ulonglong), ("apage", ctypes.c_ulonglong),
                        ("tvirt", ctypes.c_ulonglong), ("avirt", ctypes.c_ulonglong), ("aext", ctypes.c_ulonglong)]
        m = MemStatus()
        m.len = ctypes.sizeof(MemStatus)
        ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m))
        return m.avail // (1024 * 1024)
    except Exception:
        return None


def most_jobs():
    """This computer's processor cores (60 at most: Windows waits for no more than 63 things at once)."""
    return min(60, max(1, os.cpu_count() or 2))


def jobs_with_room(free):
    """How many the free memory has room for, with something left for the rest of the computer."""
    return min(most_jobs(), max(1, (free - KEEP_FREE_MB) // WORKER_MB))


def default_jobs():
    """As many workers as the threads allow (two left over), and the free memory: WORKER_MB each."""
    env = os.environ.get("VITAWIND_CONVERT_JOBS")
    if env:
        return max(1, int(env))
    n = max(1, most_jobs() - 2)
    free = free_mb()
    if free is not None:
        n = min(n, jobs_with_room(free))
    return n


def jobs_wanted(now):
    """The number asked for while it runs: in the file VITAWIND_JOBS_FILE names, if any."""
    path = os.environ.get("VITAWIND_JOBS_FILE")
    try:
        return min(most_jobs(), max(1, int(Path(path).read_text()))) if path else now
    except (OSError, ValueError):
        return now


def _work(pipe, init, init_args, work):
    init(*init_args)
    while True:
        chunk = pipe.recv()
        if chunk is None:
            return
        pipe.send(sum(bool(work(item)) for item in chunk))


def pack(paths, jobs):
    """compress(path) for each in `jobs` processes: thousands of small files, which threads take turns at."""
    from concurrent.futures import ProcessPoolExecutor
    with ProcessPoolExecutor(jobs_wanted(jobs)) as pool:
        for k, _ in enumerate(pool.map(compress, paths, chunksize=50)):
            if k % 500 == 0:
                print(f"  packed {k}/{len(paths)}", flush=True)


def compress(path):
    """Lossless: 'MWZ1', u32 original size, zlib stream (source/components/files/zfile.cpp inflates on load)."""
    data = path.read_bytes()
    if data[:4] == b"MWZ1":
        return
    packed = zlib.compress(data, 7)                # (9 is no smaller here, and takes five times as long)
    if len(packed) + 8 < len(data):
        path.write_bytes(b"MWZ1" + struct.pack("<I", len(data)) + packed)


def share_out(items, sizes, jobs, init, init_args, work, step):
    """work(item) for every item in `jobs` processes (jobs_wanted: fewer or more as it goes), each started with
    init(*init_args). step(done, share of the work, processes) after each chunk, by the items' sizes. Returns how many of
    them returned true."""
    from multiprocessing import Pipe, Process, connection
    chunks = deque((items[i:i + CHUNK], sum(sizes[i:i + CHUNK])) for i in range(0, len(items), CHUNK))
    whole, worked = max(1, sum(sizes)), 0
    crew = {}                                  # its end of the pipe -> [process, the chunk it has, chunks done, leaving]
    good = done = 0
    most = most_jobs()                         # (lowered when one dies: there was no room for that many)
    dead = 0                                   # ... those that died since one last finished a chunk

    def hire():
        here, there = Pipe()
        p = Process(target=_work, args=(there, init, init_args, work), daemon=True)
        p.start()
        there.close()
        crew[here] = [p, None, 0, False]
        give(here)

    def give(pipe):
        one = crew[pipe]
        staying = sum(not c[3] for c in crew.values())
        one[1] = chunks.popleft() if chunks and one[2] < CHUNKS and staying <= jobs else None
        one[3] = one[1] is None
        try:
            pipe.send(one[1] and one[1][0])
        except OSError:
            pass                               # (gone already: the wait below sees it)

    while chunks or crew:
        jobs = min(most, jobs_wanted(jobs))
        while chunks and sum(not c[3] for c in crew.values()) < jobs:
            hire()
        for pipe in connection.wait(list(crew), timeout=1.0):
            one = crew[pipe]
            try:
                good += pipe.recv()
                done += len(one[1][0])
                worked += one[1][1]
                one[2] += 1
                dead = 0
                give(pipe)
                step(done, worked / whole, jobs)
            except (EOFError, OSError):
                one[0].join()
                del crew[pipe]
                pipe.close()
                if one[1]:
                    done += len(one[1][0])     # (its cells are left to the main pass)
                    worked += one[1][1]
                    most = max(1, min(most, jobs) - 1)
                    print(f"  a process ended by itself ({one[0].exitcode}), out of memory perhaps: on with {most}", flush=True)
                    dead += 1
                    if dead >= 5:              # (none gets anywhere: the main pass does the rest)
                        chunks.clear()
    return good
