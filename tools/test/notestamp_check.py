"""A note's words where they are seen first (#42): across the top of its picture and as its file's second line
(source/components/debug/notestamp.cpp, called by mwbase/momentnote.cpp). They stood at the end of the file, under the
log's 64 lines, and were missed. Builds tools/test/native/notestamp_main.cpp with that file alone and runs it on made-up
pictures and notes. The report tool's notes-first section is checked on a made-up Pack logs zip.
    python tools/test/notestamp_check.py
Exit 0 when every rule holds."""
import importlib.util
import io
import re
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "tools" / "test" / "native"
spec = importlib.util.spec_from_file_location("nativebuild", HERE / "build.py")
nb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nb)
SIZE = 54 + 480 * 3 * 272


def main():
    out = nb.BUILD / "notestamp"
    out.mkdir(parents=True, exist_ok=True)
    exe = out / "notestamp.exe"
    # (without the PC build's forced header, which sends the memory card's paths to a folder here: these are plain paths)
    flags = list(nb.CXXFLAGS)
    if "-include" in flags:
        i = flags.index("-include")
        del flags[i:i + 2]
    r = subprocess.run(nb.zig("c++", str(HERE / "notestamp_main.cpp"), str(ROOT / "source/components/debug/notestamp.cpp"),
                              "-o", str(exe), *flags), capture_output=True, text=True)
    if r.returncode:
        print("notestamp_check: did not build\n" + r.stderr[-3000:])
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        p = subprocess.run([str(exe), tmp], capture_output=True, text=True)
    text = p.stdout
    got = {m[0]: dict(zip(("size", "text", "band", "untouched", "white"), map(int, m[1:])))
           for m in re.findall(r"^(\w+) size (\d+) text-rows (\d+) band-rows (\d+) untouched-rows (\d+) white (\d+)", text, re.M)}
    flag = lambda k: re.search(rf"^{k} (\d)", text, re.M) and re.search(rf"^{k} (\d)", text, re.M).group(1) == "1"
    s, l, o = got.get("short", {}), got.get("long", {}), got.get("odd", {})
    rules = [
        ("a short note: stamped, one line of white text in a dark band at the top", flag("short-ok") and 0 < s.get("text", 0) <= 8
         and 10 <= s.get("band", 0) <= 16 and s.get("white", 0) > 100),
        ("... the rest of the picture untouched, the file the same size", s.get("untouched") == 272 - s.get("band", 0) and s.get("size") == SIZE),
        ("a long note: wrapped over several lines, never more than a third of the picture",
         flag("long-ok") and l.get("text", 0) > 16 and l.get("band", 0) <= 272 // 3 + 6 and l.get("untouched", 0) >= 272 * 2 // 3 - 6),
        ("letters the font hasn't: stamped all the same (shown as ?)", flag("odd-ok") and o.get("white", 0) > 100),
        ("a file that isn't a picture is left alone", re.search(r"^not-a-picture 0", text, re.M) is not None),
        ("the words as the file's second line, a line break in them made a space",
         "file:Note this moment: build 42\nyou said: the same spot with the camera moved\npicture: x.bmp\nwhere: Seyda Neen\n<end>" in text),
        ("nothing typed: said so on the second line", "empty:Note this moment: build 42\nyou said: (nothing typed)\nwhere: x\n<end>" in text),
    ]
    # the report tool: the notes first, whole, whatever their length and wherever the line is
    sys.path.insert(0, str(ROOT / "tools" / "perf"))
    import vita_log_report as vr
    with tempfile.TemporaryDirectory() as tmp:
        zp = Path(tmp) / "vitawind-logs.zip"
        with zipfile.ZipFile(zp, "w") as z:
            z.writestr("logs/b42-0001_x.txt", "[ 100] mark: note says: from the log\n")
            z.writestr("notes/b41-0001_x_note-01.txt", "Note this moment: build 41\npicture: ux0:data/vitawind/notes/n1.bmp\n"
                       "where: Seyda Neen (outside)\ntime: day hour 15\n" + "  log line\n" * 900 + "you said: old style at the end\n")
            z.writestr("notes/b42-0001_x_note-01.txt", "Note this moment: build 42\nyou said: new style second line\nwhere: Vivec\n")
        buf = io.StringIO()
        old = sys.stdout
        sys.stdout = buf
        try:
            vr.main([str(zp)])
        finally:
            sys.stdout = old
        rep = buf.getvalue()
    rules += [
        ("the report opens with the notes", rep.startswith("# YOUR NOTES")),
        ("... an old note's words from its end, past 6000 characters, with where and its picture",
         '"old style at the end"' in rep and "Seyda Neen" in rep and "n1.bmp" in rep),
        ("... a new note's from its second line", '"new style second line"' in rep),
    ]
    ok = True
    for name, good in rules:
        print(f"  {'ok  ' if good else 'FAIL'} {name}")
        ok &= bool(good)
    if not ok:
        print(text[-3000:])
    print("notestamp_check: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
