"""The converter window's log keeps what the conversion reports for a later look (#42): #41's Hopesfire report
(tools/convert/modelreport.py, lines "model report: ...") was written, then wiped when the window put its short summary
in the log's place. Runs the window's own Conversion.run with a made-up converter in place of level.py (it prints a few
lines, a report among them, and leaves converted.txt), and a made-up Morrowind with nothing to copy.
    python tools/test/converterlog_check.py
Exit 0 when the summary has the step times and the report's lines, and nothing else of what it said."""
import sys
import tempfile
import textwrap
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "converter"))
import app  # noqa: E402


def main():
    ok = True
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        game = tmp / "Morrowind"
        (game / "Data Files").mkdir(parents=True)
        fake = tmp / "fake_level.py"
        fake.write_text(textwrap.dedent("""
            import os, pathlib
            out = pathlib.Path(os.environ["VITAWIND_OUT"])
            print("ESM loaded: 1 files")
            print("model report: Hopesfire (WEAP, record w_hopesfire): its model w\\\\w_hopesfire.nif, from the game's files")
            print("model report:   NiTriShape 'Blade': 120 vertices")
            print("  3 sounds not found in your Morrowind install (harmless, those play silent): ['vo\\\\d\\\\m\\\\hlo_dm227.mp3']")
            print("  placed 0/10")
            print("something only the full log needs")
            (out / "converted.txt").write_text("done")
        """), encoding="utf-8")
        conv = app.Conversion(game, tmp / "made", [], jobs=1)
        conv.command = lambda: [sys.executable, "-u", str(fake)]
        if not conv.run():
            print(f"converterlog_check: the made-up conversion failed: {conv.error}")
            return 1
        text = conv.log.read_text(encoding="utf-8")
        rules = [
            ("the summary as before: its time and the steps' times", text.startswith("Converted in ") and "s on the Mac)" in text),
            ("the report's lines kept, in order",
             "model report: Hopesfire (WEAP" in text and text.index("model report: Hopesfire") < text.index("model report:   NiTriShape")),
            ("the sounds the install hasn't, kept", "sounds not found in your Morrowind install" in text and "hlo_dm227" in text),
            ("nothing else of what it said", "something only the full log needs" not in text and "ESM loaded" not in text),
        ]
        for name, good in rules:
            print(f"  {'ok  ' if good else 'FAIL'} {name}")
            ok &= good
        if not ok:
            print(text)
    print("converterlog_check: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
