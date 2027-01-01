# Interface quality control

New text or a new piece of the interface has more than once been put on top of something already there (the title's
build number under the name line in #36, among others). From build #37 every change that adds or moves anything on a
screen goes through the steps below before it is committed. This is a standing practice for every build and every
session working on this project, not a one-off.

## The steps, for every change that touches a screen

1. **Know the space it goes into.** Before placing anything, read the code that draws the rest of that screen and
   write down what is already at those coordinates (the Vita's screen is 960 x 544; `Brand::kW`, `Brand::kH`). A
   corner that looks empty in one state may hold a hint, a count or a name in another (a long save name, a long place,
   another language, the largest HUD size).
2. **Make text fit by construction.** Text whose length isn't fixed (names, places, translations, numbers) is cut to its
   room with `fitted` (mwgui/brand.cpp, "..." after it) or wrapped with `uiWrap`, never left to run on. Two pieces of
   text that could share a line are one string, or have their widths measured with `uiTextWidth` against each other.
3. **Run the interface preview on the PC** (below) for screens it can reach, and look at its pictures, not only its
   verdict. Add a scene to `tools/test/uipreview.py` when the change is on a screen it doesn't reach yet and could.
4. **Say what was checked and how.** The review package for the user names the screens changed, what the preview showed,
   and what only the Vita can show. "Checked in the PC preview" and "seen on the Vita" are different claims.
5. **On the Vita**, the layout check (below, always on from #38) logs any overlap the preview couldn't reach; the report
   tool lists those lines (`layoutcheck` in `tools/perf/vita_log_report.py`).

## The PC preview: `tools/test/uipreview.py`

```sh
python tools/test/native/build.py        # the PC build, after any change to source/
python tools/test/uipreview.py           # every scene; pictures in build/uipreview/<scene>/
python tools/test/uipreview.py --scene saves
```

- The PC build runs the Vita's own screens at 960 x 544, draws them in software, presses the buttons each scene lists
  and saves a picture at each `SHOT`. `layoutcheck` is on: the run fails if text crosses text or the screen's edge.
- No Morrowind is needed: the files it looks for are stand-ins made for the run. **The text is drawn as blocks of the
  system font's width, not the game's own font**: the pictures show where things are and about how wide, not how they
  look. The Magic Cards font is narrower than the blocks, so the preview errs toward finding too much, not too little.
- Scenes today: `nodata` (the setup screen), `title`, `saves` (the title with three saves, one with a very long name and
  place; the Load list; the delete question), `options` (the title's Options pages), `testing` (#38: Options > Testing at
  the title, with a benchmark ready, Pack logs pressed, a switch set, the list's end, All off), `testlaunch` (the title
  with a switch on: "test launch" by the build number).
- A screen inside the game (the HUD, the inventory, a menu in play) needs converted game data: with it,
  `tools/test/run_test.py <case> --native --shots <folder>` on a case that has `# screen: one` (for example
  `vita-picture`). Not in CI, which has no game data.
- CI runs `uipreview.py` with the other PC checks.

## On the Vita: the layout check (always on from #38)

| | |
|---|---|
| What it does | When a frame's text differs from the last frame checked (at most every 15 frames), every piece of text is noted with the box it takes; text crossing other text by more than a third of a line, or going past the screen's edge, is logged once per session as `layoutcheck: ...`, with that screen's buttons to say where. |
| What it costs | Its time is counted in the `measure:` line every 10 s (with the other always-on checks); the benchmark's second pass runs without them. |
| Before #38 | It needed the `layoutcheck` file in `ux0:data/vitawind/`; from #38 the file does nothing and can be deleted. |
| What it can't see | A picture or a frame under text, and what a scrolled list hides. Text under a solid box (a question over a screen) is left out. |

## What the checks can't replace

Neither check sees colour, contrast, a picture drawn over text, or whether something reads well. The pictures from the
preview are for looking at; the user's eyes on the Vita are the last check.
