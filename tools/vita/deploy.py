#!/usr/bin/env python3
"""Put a build and converted data on a Vita over VitaShell's FTP server (Select in VitaShell), and fetch its logs.

    python tools/vita/deploy.py eboot               # build-vita/eboot.bin into the installed app (install the VPK once)
    python tools/vita/deploy.py data [folder]       # out/vita/data (or folder) to ux0:data/vitawind/data
    python tools/vita/deploy.py data out/vita/world --was out/vita/data     # ... in place of the folder sent before it
    python tools/vita/deploy.py start "Seyda Neen"  # start.txt: the cell to start in ("" removes it)
    python tools/vita/deploy.py overlay [off]       # a line over the game: frame rate, CPU work, waits, memory
    python tools/vita/deploy.py logs [folder]       # log.txt and watchdog.txt, and the compiled shaders

The Vita's address: VITA_HOST (and VITA_FTP_PORT, 1337). Only ux0:app/VWND00001/eboot.bin and ux0:data/vitawind are
written. data sends the files whose size differs or that are new, so a stopped copy goes on where it was; --all sends
every file (a file changed without changing size is otherwise missed).
"""
import ftplib
import io
import os
import posixpath
import queue
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
APP = "ux0:/app/VWND00001"
DATA = "ux0:/data/vitawind"
WORKERS = 3


def connect():
    host = os.environ.get("VITA_HOST")
    if not host:
        sys.exit("set VITA_HOST to the Vita's address (VitaShell shows it when Select starts its FTP server)")
    ftp = ftplib.FTP()
    ftp.connect(host, int(os.environ.get("VITA_FTP_PORT", "1337")), timeout=60)
    ftp.login()
    ftp.voidcmd("TYPE I")
    return ftp


def listing(ftp, folder):
    """{name: (is_dir, size)} of a folder on the Vita; None when there is none"""
    lines = []
    try:
        ftp.cwd("/" + folder + "/")
        ftp.retrlines("LIST", lines.append)
    except ftplib.error_perm:
        return None
    out = {}
    for line in lines:
        parts = line.split(None, 8)
        if len(parts) == 9 and parts[8] not in (".", ".."):
            out[parts[8]] = (line.startswith("d"), int(parts[4]))
    return out


def send(ftp, data, remote):
    ftp.storbinary("STOR /" + remote, io.BytesIO(data), blocksize=256 * 1024)


def remove(ftp, remote):
    try:
        ftp.delete("/" + remote)
    except ftplib.error_reply as e:
        if not str(e).startswith("226"):        # (VitaShell's answer to a delete that worked)
            raise


def make_folder(ftp, folder):
    try:
        ftp.mkd("/" + folder)
    except ftplib.error_perm:
        pass        # (there already: a real failure shows at the first file)


def push_tree(local, remote, everything, was=None):
    # was: the folder sent there last, when another one now replaces it (the starting area by the whole world): its files
    # of the same name and size can still differ, which a size alone doesn't show
    def changed(f, rel):
        old = was / rel / f.name if was else None
        return bool(old and old.is_file() and old.stat().st_size == f.stat().st_size and old.read_bytes() != f.read_bytes())

    ftp = connect()
    todo, total = [], 0
    folders = [Path(".")] + sorted(p.relative_to(local) for p in local.rglob("*") if p.is_dir())
    for rel in folders:
        there = posixpath.normpath(posixpath.join(remote, rel.as_posix()))
        have = listing(ftp, there)
        if have is None:
            make_folder(ftp, there)
            have = {}
        for f in sorted((local / rel).iterdir()):
            if f.is_file() and not f.name.startswith("."):
                size = f.stat().st_size
                if everything or have.get(f.name) != (False, size) or changed(f, rel):
                    todo.append((f, posixpath.join(there, f.name), size))
                    total += size
    ftp.quit()
    print(f"{len(todo)} files to send, {total / 1e6:.1f} MB", flush=True)
    jobs, errors, sent, lock = queue.Queue(), [], [0, 0], threading.Lock()
    for t in todo:
        jobs.put(t)
    began = last = time.time()

    def work():
        nonlocal last
        link = None
        while True:
            try:
                f, dst, size = jobs.get_nowait()
            except queue.Empty:
                break
            for attempt in range(4):
                try:
                    link = link or connect()
                    send(link, f.read_bytes(), dst)
                    break
                except (OSError, EOFError, ftplib.Error) as e:
                    link = None
                    why = e
                    time.sleep(1 + attempt)
            else:
                errors.append(f"{dst}: {why}")
                continue
            with lock:
                sent[0] += 1
                sent[1] += size
                if time.time() - last > 15:
                    last = time.time()
                    print(f"  {sent[0]}/{len(todo)} files, {sent[1] / 1e6:.1f} MB, "
                          f"{sent[1] / 1e6 / (last - began):.2f} MB/s", flush=True)
        if link:
            link.close()

    threads = [threading.Thread(target=work) for _ in range(WORKERS)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    print(f"sent {sent[0]} files, {sent[1] / 1e6:.1f} MB in {time.time() - began:.0f} s", flush=True)
    if errors:
        sys.exit("FAILED:\n" + "\n".join(errors[:20]))


def main(args):
    everything = "--all" in args
    args = [a for a in args if a != "--all"]
    what = args[0] if args else ""
    if what == "eboot":
        data = (ROOT / "build-vita/eboot.bin").read_bytes()
        ftp = connect()
        if listing(ftp, APP) is None:
            sys.exit("Vita-Wind isn't installed: install build-vita/vitawind.vpk with VitaShell once")
        send(ftp, data, APP + "/eboot.bin")
        got = listing(ftp, APP).get("eboot.bin")
        if got != (False, len(data)):
            sys.exit(f"the copy on the Vita is {got}, not {len(data)} bytes")
        print(f"eboot.bin: {len(data)} bytes")
    elif what == "data":
        local = Path(args[1]) if len(args) > 1 else ROOT / "out/vita/data"
        if not (local / "game.json").exists():
            sys.exit(f"{local} has no game.json: convert first (tools/vita/convert.py)")
        was = Path(args[args.index("--was") + 1]) if "--was" in args else None
        push_tree(local, DATA + "/data", everything, was)
        if was:
            # (what only the folder before had: a part of the records under a name the new one doesn't use)
            ftp = connect()
            for f in sorted(p.relative_to(was) for p in was.rglob("*") if p.is_file() and not (local / p.relative_to(was)).exists()):
                try:
                    remove(ftp, posixpath.join(DATA, "data", f.as_posix()))
                    print(f"removed {f}")
                except ftplib.error_perm:
                    pass
    elif what == "start":
        ftp = connect()
        cell = args[1] if len(args) > 1 else ""
        if cell:
            send(ftp, (cell + "\n").encode(), DATA + "/start.txt")
        elif "start.txt" in (listing(ftp, DATA) or {}):
            remove(ftp, DATA + "/start.txt")
        print("start.txt:", cell or "removed")
    elif what == "overlay":
        ftp = connect()
        on = len(args) < 2 or args[1] != "off"
        if on:
            send(ftp, b"on\n", DATA + "/overlay.txt")
        elif "overlay.txt" in (listing(ftp, DATA) or {}):
            remove(ftp, DATA + "/overlay.txt")
        print("overlay:", "on" if on else "off")
    elif what == "logs":
        out = Path(args[1]) if len(args) > 1 else ROOT / "out/vita/logs"
        ftp = connect()
        for folder, names in ((DATA, ("log.txt", "watchdog.txt")), (DATA + "/shaders", None)):
            for name, (is_dir, size) in (listing(ftp, folder) or {}).items():
                if is_dir or (names and name not in names):
                    continue
                dst = out / ("" if names else "shaders") / name
                dst.parent.mkdir(parents=True, exist_ok=True)
                with open(dst, "wb") as fh:
                    ftp.retrbinary(f"RETR /{folder}/{name}", fh.write)
                print(f"{dst} ({size} bytes)")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
