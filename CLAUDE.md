# Notes for Claude Code sessions on this repository

## Interface changes: follow UI_QUALITY.md

Any change that adds, moves or re-words something on a screen follows **UI_QUALITY.md** before it is committed: know what
already occupies that space, make variable-length text fit by construction (`fitted`, `uiWrap`), run
`python tools/test/uipreview.py` after `python tools/test/native/build.py` and look at its pictures, and say in the
review which screens were checked on the PC and which only the Vita can show. Add a scene to `tools/test/uipreview.py`
when a changed screen can be reached from the title without game data.
