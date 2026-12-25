# Performance benchmarks

Measured from the game's log on a Vita (PCH-1000 or 2000 as noted). The one-second profile lines (`profile per frame`,
`profile draw`, `display`) give the per-part times. A script reading them is in the audit's history: for each part, the
mean and the 95th percentile over the session's one-second samples.

## Baseline: build #25 (log 8ca71548)

Session: a save in Raven Rock, travel to Vivec (Arena, Foreign Quarter, Temple), walking in the cantons and the Ascadian
Isles. Frame limit 30. 802 one-second samples.

| Measure | Mean | p95 |
|---|---|---|
| Frames a second (displayed) | 28.7 (median 30) | p5 13.8 |
| Main thread update (ms a frame) | 13.2 | 18.5 |
| AI | 3.75 | 5.6 |
| Scripts | 2.26 | 3.1 |
| Sound upkeep | 1.81 | 2.6 |
| Other | 2.10 | 1.5 |
| Draw: opaque | 4.39 | 6.5 |
| Draw: HUD and menus | 2.71 | 8.5 |
| Draw: blended | 2.23 | 3.6 |
| Draw: cull | 1.42 | 4.7 |
| Draw: distant land | 1.22 | 2.5 |
| Draw: wait for the GPU | 0.23 | 1.7 |
| Draws a frame | 709 | max 1349 |
| Triangles a frame | 268k | max 525k |
| Cell read on core 1 (ms) | 732 | |
| … of which "the rest of the .cel" | 541 | |
| … of which textures read / made | 113 / 9 | |
| … people | 66 | up to 450 |
| Linear memory free, lowest | 41 MB | |
| Heap used, highest | 86 MB | |
| Save written (writer thread) | 7–9 s | |

What it says: CPU-bound (the GPU wait is small), and streaming is slowed by geometry decoding, not by textures.

## Build #26 (waiting for a log)

Expected: `save: … written` in about 1–2 s; `ai: <id> took …` and `distant: …` lines name the remaining spikes.

## Build #27 (tested with #26, on reconverted data)

Expected:
- `cell: … read in` drops from about 730 ms to about 200 ms a cell, with "the rest of the .cel" from about 540 to under
  100.
- Draws a frame outdoors drop by a third or more: the mean of 709 and the 1349 maximum in Vivec. Triangles rise a little,
  because a culled quarter-cell holds more than a culled chunk did.
- The opaque part of the draw drops from 4.39 ms: fewer draws, each costing less.
- The converter's own log (beside the made folder) gives each step's time on the user's PC. The world step's end should
  no longer wait on a single process, and "Copying Morrowind's own sounds and pictures" should take next to nothing.

**Measured (log 03f33ef4, uncapped):**
- Draws 819 → 396 (−55% at matched view distance), each 6.15 → 3.87 µs, opaque 4.29 → 1.40 ms.
- The rest of the .cel 541 → 283 ms.
- Saves on the writer 7.9 → 1.9 s.
- The HUD rose to 3.63 ms. Cell reads became card-bound.

Details, and what each comparison is worth, are in BUILD_PERFORMANCE_HISTORY.md.

## The route (from #29's tests on)

1. Start the game, load the same save in Balmora each time, and stand still ~30 s.
2. Walk around the town outdoors for a minute, turning the camera in a couple of full circles.
3. Use Barilzar's Mazed Band to teleport to the Vivec Temple, then stand still ~30 s while it loads.
4. Walk outside for a minute or two (the Temple plaza, or toward the Palace or the next canton), turning the camera in a
   couple of full circles.
5. Make one New save on the Saves screen, then quit through the menu.

Run it once on "40, full view" and once on "60, view adapts". Send both logs. For #30, start the game twice before the
first run: the first start writes the kept file list, so the second start's startup time is the one to compare.

## Comparing builds (from #31 on)

The same route, the same save and both settings for every build, so one build's logs can be set against another's:

    python3 tools/perf/vita_log_report.py --compare <#29 40> <#30 40> <#31 40>
    python3 tools/perf/vita_log_report.py --compare <#29 60> <#30 60> <#31 60>

The table's first rows are the run's conditions: the save loaded, the Frame rate setting, the places travelled to. A
comparison is only fair where those match. Every number is read from what the log states. A row a build doesn't log
shows "-" (the parsers read #29's and #30's logs as before).

## Optional testing files (off unless the file is there)

Each is an empty file put in `ux0:data/vitawind/` (any name-only file: VitaShell's "New file" makes one). The game
looks for it once, at startup; without it nothing about normal play changes. Remove it when the test is done and
restart the game.

| File | What it does | When to create it | When to remove it |
|---|---|---|---|
| `threadtest` | At startup, before the title, makes 600 short threads one after another, each opening a file, and logs `threads: test: ...`. Adds a second or two to the start. | Before the one start meant for this check (from #32). | Right after that start, before the route. |
| `fightcheck` | The attack on sight's shortcut (#34) checked against the full sum every time it is taken. Logs `diagnostic: the attack on sight's shortcut checked ...` at startup, `fightcheck: N shortcuts worked out in full as well, D disagreed` every 10 s, and a `fightcheck: DISAGREE on ...` line for each disagreement (the first 20; none are expected, and the full sum is used for it). The check costs what the shortcut saves, so the game is no faster than #33 while it is there. | Before one start meant for this check (from #34): play the route once with it. | After that run, before the timed routes: their numbers are taken without it. |
| `mapcheck` | The corner map's marker sizes (#35) worked out the way before #35 as well, and compared. Logs `diagnostic: the map's marker sizes checked ...` at startup, `mapcheck: N places compared with the way before #35 (T ms that way): all the same` after each load, and a `mapcheck: DIFFERENT for "..."` line for each place that differs (the first 20; none are expected, and the old count is used for it). That run keeps the old ~0.6 s pause a few seconds after each load. | Before one start meant for this check (from #35): one load outdoors is enough. | After that run, before the timed routes. |
| `offscreenposes` | A test to try (#35), not normal play: the bones of people and creatures not drawn the frame before are left behind their animation's clock (worked out again 4 times a second all the same), and brought up to it before anything shows or reads them. The clocks, and so everything that plays and when (idles, walking, deaths, scripts' animations, footsteps and creatures' noises), run as ever. Logs `diagnostic: the bones of those out of view left behind ...` at startup and an `offscreenposes:` line each second: how often bones were left, brought up before the view test, after it (none expected), for effects, and how many were checked for being left out of the view wrongly and were (none expected). | Only after the ordinary #35 runs: one run at 40 with it, from the same save. | Right after that run. Without it the game is exactly as without Step B. |
| `showfar` | Removed in #34: does nothing now. (#32: drew the far cells reddish and the distant land greenish.) | - | Delete it whenever convenient. |
| `nohills` | Removed in #34: does nothing now. (#33: drew the distant land without its hill test.) | - | Delete it whenever convenient. |
| `autoshot` | (older) A picture saved after the load, for scripted checks. | Only when asked. | After. |

## Build #35 (prepared, not yet built)

Each change is its own commit, so each can be measured apart.

**Changes:**
- **The corner map's first-use pause (0.57-0.60 s, a few seconds after every load; #31 had it too).** #34's timing
  showed the world map picture arrives at once (its thread ended 0 ms after it said it was done, joined in 0.0 ms,
  handed over in 0.0 ms) and the whole pause is the corner map's first drawing with it: 570-589 ms. Strongly suspected,
  from the code: that drawing works out each place's marker size (how many exterior cells carry the place's name), each
  place compared with every cell, both names lower-cased again each time: some hundreds by some thousands. Now the
  exterior cells' names are counted once and each place looks its own up (`mwgui/maplabels.hpp`): the same counts by
  construction (the same lower-casing and the same comparison either way), for any cells a plugin or mod adds.
  `tools/test/maplabels_check.py` (in CI) compares the two over awkward names (case, empty names, interiors of the same
  name, the same place twice, spaces, apostrophes, accented bytes, a mod's cells after the game's) and 300 made-up
  worlds up to Morrowind's size: every count the same; three deliberately broken versions are caught. Logs `map: the
  places' marker sizes worked out in T ms (P places, C cells, O of them outdoors)`; the `mapcheck` file checks it on the
  Vita (see the table). If the pause stays, this line and `map: the minimap's first drawing with the picture N ms` say
  whether it was this.
- **Posing measured (measurement only).** Posing is two jobs (`actorAnimate`, now `actorAdvance` and `actorPoseBones`,
  the same code moved, called in the same order): the clock (what plays and how far in, loops, idles picked, walking pace,
  blinking, the torch's arm, the legs under a blow; footsteps, creatures' noises, deaths, scripts and the AI read it)
  and the bones for it (only drawing, spells' effects on a bone and the tests read them). `profile poses a frame` adds
  each group's `clock` and `bones` microseconds a pose; a new `profile poses:` line gives the Motion setting and its
  rates, and how many people and creatures came into view each second and how old their bones were then.
- **`offscreenposes` (a test to try, off unless the file is there).** With the file, the bones of those not drawn the
  frame before are left behind their clock, which moves on exactly as ever, and worked out again 4 times a second; the
  renderer brings them up to the clock before its view test for anyone near the view (a box grown 256 units, past what a
  body moves in a quarter of a second, and no hill test), and before drawing; a spell's effect on a bone and a creature's
  sprays bring them up first too. So nobody is drawn on an older pose, and the clocks (and with them everything the
  game does) are as without it. Once a second each, someone left out is checked by bringing their bones up anyway: if
  they would have been drawn they are, and it is counted (none expected). Without the file nothing changes.
  `tools/test/posecheck.py` (in CI) runs the game's own animation code on made-up skeletons and 24 actors through 6000
  frames of random events (scripts' PlayGroup and LoopGroup, groups waiting, walking at changing speeds, a blow while
  walking, torches, deaths, idles, the head turning, long frames), once posing as before and once leaving the bones
  behind as `offscreenposes` does: 144,000 clocks and 48,000 reads of the bones, the same bit for bit. Three deliberately
  broken versions are caught (a reader not bringing the bones up, the bones changing the clock, the clock reading the
  bones).

**To test:** first the ordinary runs without `offscreenposes`: the ring route twice at 40 and twice at 60 from save_009,
for a clean comparison with #34. Then one run at 40 with `offscreenposes` (create it before starting, delete it right
after), watching for anyone missing, popping in late or in a wrong pose: turning quickly in a crowd, round building
corners, creatures coming over a hill or out of the distance. One run with `mapcheck` (any time; one load outdoors is
enough). Compare (`--compare`): the worst "draw hud" slow frame (#34: 583-590 ms at 40), `map: marker sizes ms`, the
posing's clock and bones, and with `offscreenposes` the posing's ms, `offscreenposes: left out wrongly` and `brought up
after the view test` (both 0 expected).

**Expected, not measured:** the map pause gone (a few ms instead of ~0.6 s). With `offscreenposes`, about 1.5 ms less a
frame at 40 and about 1 at 60 (the bones of those out of view were ~2 ms at 40 in #34); the `profile poses` lines will
say.

## Build #34 (tested on the Vita)

Tested: the ring route from save_009, twice at 40 and twice at 60, and once at 40 with `fightcheck`; and #31's VPK once
at 40 on the same save and route, the same day. All six runs ended cleanly.

**Confirmed (#33's runs against #34's, `--compare`):**

| | 40: #33 | 40: #34 | 60: #33 | 60: #34 |
|---|---|---|---|---|
| fps (mean) | 36.5, 37.0 | 38.1, 38.1 | 50.2, 49.8 | 53.7, 54.0 |
| seconds under 30 fps | 23, 23 | 11, 9 | 7, 7 | 3, 3 |
| update ms a frame | 15.28, 14.99 | 11.85, 12.24 | 13.38, 13.44 | 10.60, 10.42 |
| AI ms a frame | 4.76, 4.66 | 1.56, 1.63 | 4.72, 4.78 | 1.56, 1.59 |
| slow frames, p95 ms | 68.9, 54.6 | 38.7, 39.9 | 69.4, 66.7 | 71.9, 233.4 (few slow frames: the load's first frame counts) |
| paced: late frames | 915, 874 | 459, 501 | - | - |
| view drawn % (60 adapts) | - | - | 122, 123 | 212, 181 |
| first frame after the load ms | 2498, 2594 | 194, 233 | 2595, 2603 | 240, 233 |
| worst "draw hud" slow frame ms | 662, 687 | 590, 583 | 676, 665 | 604, 581 |

- **The attack on sight's shortcut:** the AI from ~4.7 to ~1.6 ms a frame on both settings, more than the 2-3 ms
  estimated; at 60 the view drew much farther with the time freed. Every person on the route was answered without the
  disposition (none there has a Fight high enough to need it); creatures, whose sum has no disposition, take the full
  sum as before. The `fightcheck` run: 134,430 shortcuts worked out in full as well, 0 disagreed.
- **The first frame after a load:** from ~2.5 s to ~0.2 s. Every run: `8 pieces taken from the read-ahead, 0 read now;
  waited 0 ms`. Most of what is left is the scripts' first run (~0.16 s).
- **The world map picture's hand-over:** `ended 0 ms after that ... the join 0.0 ms, handed over in 0.0 ms` in every
  run, and `the minimap's first drawing with the picture 570-589 ms`. The suspected cause (waiting for the thread) is
  **disproved**; the pause is in that drawing (see #35).
- **Who the posing is for, at 40:** people on screen 0.34-0.36 ms a frame, people out of view 1.08-1.13, creatures on
  screen 0.08-0.09, creatures out of view 0.89-1.03: about 80 % for those not drawn. Out of view, people and creatures
  were posed ~0.75 times a frame each (~30 a second).

**#31 again, the same day (40, one run):** update 14.95 ms a frame (#31's first test, 13.92; #32's, 15.31; #33's, 15.28
and 14.99), AI 4.59, fps 37.0, 19 s under 30, first frame 2648 ms, worst "draw hud" 600 ms (the map's pause was there
in #31 too).

**Suspected, not proven:** the same #31 build was ~1 ms a frame slower than when first tested, and within ~0.3 ms of
#33, so most of the "posing slowdown since #32" seems to come from something other than the code (one run each; what
differed is not known). The ~0.3 ms left is within the runs' spread.

**Still open:** the map's first-use pause (#35's change); the scripts' first run after a load (~0.16 s); whether the
arms looked right from the first frame (not checked by eye this round); a person with a Fight high enough to need the
full sum wasn't met on the route (the PC check covers it); why those out of view are posed ~30 times a second (#35's
`profile poses:` line gives the Motion setting).

### What #34 changed

**Changes:**
- **The water diagnostics removed.** #32's far-water counting (`water:`) and `showfar` look, and #33's hill counting
  (`hills:`) and `nohills` switch, are gone; the drawing code is #31's again, line for line. Kept: #25's seafloor fix
  (Vivec's canals) and #31's distant flicker count. The two files do nothing now (see the table).
- **The #33 icon hold removed.** The inventory's icon pages read straight after a load in a fixed order, as in #32:
  #33's hold made no measurable difference to loading. #33's world update timing and creature report stay.
- **The attack on sight, cheaper.** Four times a second each, every person is rated: Fight + distance bonus + mood
  bonus (from their disposition) >= 100. The disposition (race, factions, diseases, weapon drawn, Charm) was 2.4-3.6 ms
  a frame in towns. The mood bonus is at most 50 x |fFightDispMult| (disposition is 0 to 100), so a Fight too low to
  reach 100 even at disposition 0 (with a point to spare for rounding) is "no" whatever the disposition: it isn't
  looked up. The game's own settings are read each time (mods respected); odd settings (not ordinary numbers) use the
  full sum; a werewolf player counts in both. Only the people's loop uses it: dialogue's ShouldAttack, guards choosing
  a creature, crimes and the test driver keep the full sum. Every 10 s: `ai: attack on sight looked at N times (P people,
  C creatures); S of the people's answered without the disposition (X%)`. `tools/test/fightterm_check.py` (in CI)
  compares the shortcut with the full sum over every Fight -5..160 and beyond, every disposition 0..100, distances 0 to
  20000, werewolf or not, and 16 sets of settings (default, modded, negative, tiny, huge, not numbers), with several
  compilers and rounding modes: 0 disagreements. The `fightcheck` file checks it on the Vita (see the table).
- **The first frame after a load (2.5 s in 9 of #33's 12 runs).** The first-person arms (hands, bracers, pauldrons: 8 to
  10 pieces at 170-370 ms each) were read on the main thread in the first frame, the last loading picture frozen
  meanwhile. They are now asked for on the clothes' thread as soon as the first-person skeleton is read, during the
  load; the first build takes what that read, waits for the rest of that lot rather than reading it twice, and reads
  anything else itself as before (nothing goes missing). The lot is kept until the first build takes it (others' pieces
  are let go after 10 s). Logs `viewmodel: N pieces for the first build read ahead on a thread during the load`, then
  `viewmodel: the first build after the load: T pieces taken from the read-ahead, R read now; waited W ms for the
  read-ahead, asked for A ms before`. Where the thread is busy (or on the PC), the first build reads them as before.
- **The world map picture's freeze (0.6-0.7 s about 5 s after every load).** The picture is read on a thread at the
  lowest priority on the loading core; after it said it was done the main thread waited for it to end, and it had to
  wait for the cells' thread on that core (Suspected: #33's freeze ended ~10 ms before that thread finished its cell).
  The main thread now takes the picture once the thread has ended, looking each frame; the map screen still waits
  for it when opened before it is in. The zoomed map's detail tiles the same. Logs `map: the world map picture in: its
  thread said it was done X ms after it started, and ended Y ms after that (F frames went on meanwhile); the join J ms,
  handed over in H ms` and `map: the minimap's first drawing with the picture N ms`: a Y of hundreds of ms with no
  slow frame confirms the cause.
- **Who the posing is for (measurement only).** Each second: `profile poses a frame: people on screen N near, P poses
  T ms (U us each); people out of view ...; creatures on screen ...; creatures out of view ...` (on screen: drawn the
  frame before). Nothing about who is posed or how often changes.

## Build #33 (tested on the Vita)

**Results (hardware, two runs at 40 and two at 60):**
- Loading: the icon hold made no measurable difference; loads still fall into ~14 s or ~20 s, whatever the build.
- The world update's parts: posing is most of it (40: 2.53 of 2.68 ms outdoors, ~17 poses a frame at ~150 us each); the
  cpu check stayed at 166-170 us, so the console wasn't slower. The posing slowdown since #32 stays unexplained.
- Balmora with the town in view at 40: 28.2-29.7 ms a frame (update ~16, drawing ~11.3, between them 1-2.5). The
  attack on sight was ~3.1 ms of the update's AI there (14-15 dispositions a frame).
- Freezes: the first frame after the load 2.5 s in 9 of 12 runs (the first-person arms read then); the world map
  picture 0.66-0.73 s about 5 s after every load (all in the HUD's map part).
- Water: water investigation set aside; its diagnostics removed in #34.
- The creature report: as built, reading only.

**Changes:**
- **The world loads first.** The inventory's icon pictures (9.5 MB) no longer read while the cells around the player
  are still coming in: a page something is drawn from (the HUD's weapon and spell, a menu opened early) is read at once,
  the rest wait until the cells in view are loaded, or 45 s at most. Indoors nothing waits. Logs `ui: icon pages: N
  read, A of them asked for first; the rest waited M ms for the cells in view`. The world map's picture (0.5 MB, the
  corner map) is left as it was: holding it back would leave the corner map empty for seconds, for little gain.
- **The world update's parts, measured.** #32's world update took ~1.7x as long as #29-#31's on the same save and route
  on both settings (40: 2.88 -> 5.12 ms, Balmora; 1.37 against 0.90 in Vivec), not explained by the changes. Each second:
  `profile world: weather W choosing C actors A (posing P: N poses a frame, U us each) doors D the rest R ms a frame;
  K actors near; cpu check X us`. The cpu check is the same small sum each second on the main thread: if it is slower
  in one build than another, the console or the main core was slower, not the game's code.
- **The water patches' test.** #32's `showfar` look put every wrong patch in the distant land. The leading idea (not
  confirmed): its hill test leaves a square's ground out while that square's big objects are still drawn, so their parts
  under the water show where the sea should be. Each second outdoors: `hills: distant squares behind a hill H a frame
  (in F of T frames), O of them with their big objects in sight, S at the sea's level`. The `nohills` file (see the
  table) draws the distant land without the test: if the patches go with it, the idea is confirmed and a fix follows in
  a later build. Nothing about the picture changes without the file.
- **The creatures placed by scripts, reported.** #32 found 6565 in the save, 6278 waiting for their cell (139 ms of
  every save). When a save loads: `save: creatures placed by scripts: ... (report only: nothing changed)`, then the most
  common kinds and the cells with the most. Reading only: nothing in the save is removed or changed.

**To test:** the ring route on both settings, twice each (#32's view-detail time varied 13 to 20 s on one build), then
the water look with `showfar` and `nohills` together, at the places the patches showed.

## Build #32 (tested on the Vita)

**Results (hardware):**
- Thread test: 600 of 600 threads made and opened a file, 0 refused (3553 ms). The route: 111 threads, 0 retries. The
  long-session crash fix works as built; a long session is still to be played to confirm it.
- Quit without saving: no save written, clean exit (502 ms).
- Water: with `showfar` every wrong patch was greenish, the distant land's; the far-cell swap count was 0 then.
- Save: "placed" was 139 ms of the rest: 6565 creatures placed by scripts, 6278 waiting for their cell; 138 dropped
  things waiting, 890 kinds of dead counted.
- Not explained: the world update ~1.7x #31's (40: Balmora 2.88 -> 5.12 ms, Vivec 0.90 -> 1.37; 60: 1.69 -> 2.78,
  0.72 -> 1.10), seconds under 30 fps at 40 15 -> 28. AI and drawing unchanged. Measured in #33.
- View in detail after the load: 13.4 s at 40, 20.0 s at 60 (#31 19.9 both): normal variation, nothing in #32 changed it.

**Changes:**
- The long-session crash (#30's two in towns): every game thread hands back its C library state as it ends (VitaSDK's
  `vitasdk_delete_thread_reent`). The library holds 256 of them; a thread that ended never gave its own back, and once
  the table was full one thread was given none and crashed opening a file. A thread given none asks again and logs
  `threads: the C library had no state for <name>, given it on asking again`. The `heap:` line is followed by
  `threads: N made so far, M given no C library state at first`, and the exit logs the session's.
  Hardware check: an empty file `ux0:data/vitawind/threadtest` makes 600 threads at startup, each opening a file, and
  logs `threads: test: ...` (all 600 should open it, 0 refused). Delete the file after.
- The game menu's Quit asks: Save and quit (as before, to the autosave), Quit without saving (no save written, every save
  on the card left as it is; logs `quit: without saving`), or Cancel.
- The far cells' water, measured only: `water: far cells' water drawn in N frames, out to D units (depth told apart to S
  units there ...); pieces left out over drawn seabed L, in F frames`, each second outdoors while it is drawn. A
  diagnostic look: an empty file `ux0:data/vitawind/showfar` draws the far cells reddish and the distant land greenish
  (off without the file).
- The save's last part ("the rest", 146 ms every save in #31) split into old cells, effects, placed, dropped and dead
  counts, with `save: parts' sizes: ...`.

**The view's detail after a load (investigated, nothing changed):** #31's logs on both settings: the 8 cells round the
player in 12.8 s after the save loaded, then the 16 past them one at a time, the last 19.9 s after it. For the first
~13 s the cell loader shares the card with the inventory's icon pages (9.5 MB read at 0.87 MB/s), the sounds, the world
map and the first-person view: one cell read at 0.54 MB/s with every read overlapping another, against ~3 MB/s alone
afterwards. The report's `after the save loaded, the cells in view all in detail after N s` gives it for each log.

## Build #31 (tested on the Vita)

**Changes:**
- The title's Quit, and every other way out, stops the background Data Files check and waits until the thread has
  ended before anything it reads is torn down (#30's title Quit crashed in `mw-vfscheck`). A quit during the check
  logs `vfs: the background check stopped before its end, in N ms`.
- The biggest-free-block probe is back to once every 5 minutes on the Vita. The `heap:` line stays once a minute and
  gives the last probe's value, with `(probed N s ago)` when that probe is older.
- The flicker count, measurement only: `distant: far cells swapped for their square N times; a far cell drawn past the
  near view's end in M of F frames`, once a second outdoors (an earlier note here said every 10 s: it was always each
  second, its counts for that second).
- CI keeps `vitawind-elf` (the game with its symbols) for crash dumps. It can also rebuild an earlier commit, by hand,
  and check it against the build that was played.

**What to watch:** the title Quit while the check runs (right after the title appears on a second start). The flicker
count in Sadrith Mora and along the route, on both settings.

**Tested on the Vita (the route on both settings, and a title Quit during the check):**
- The title Quit during the check: `vfs: the background check stopped before its end, in 461 ms`, then a clean exit.
  One run: fixed on hardware.
- Against #29 and #30 the same: 40 fps mean 37.4 (#30 37.3), 60's 51.1 (50.9); AI 4.6-4.7 ms; draw 9.5 ms at 40 and
  6.8 at 60. The 2.6 s first frame after the load (the first-person view's meshes, 2.08 s) as in #29 and #30.
- Memory: the biggest free block never under 113 MB (#30 106-108), heap at most 96 MB, the distant block held.
- The flicker count: 256 swaps at 40 (Balmora 123, Vivec 133, a far cell past the near view in nearly every frame), 12
  at 60. Not yet set against what was seen (no marked moments).
- Not tested: the long-session crash (the route makes ~160 threads; the crash needs over 256, a long session).

## Build #30 (waiting for a log)

**Expected (Unverified):**
- No distant build over ~20 ms once `distant: big objects kept in memory` is logged.
- The loose files from the kept list in well under a second, against 4.8–14.1 s.
- The quit's long frame shown as "save", not as the HUD.
- `textures:` and `ai parts` lines to decide the next steps.

**What to watch (asked for #30's tests):**
- Memory through the whole session: the `heap:` line, now once a minute on the Vita, with `distant block <KB>`. That
  shows whether the block is held and when it is given back. A give-back under pressure logs
  `distant: big objects' block (N KB) given back for the heap`. The report sums this as "heap over the session".
- First start against second start: the `vfs: ... loose files ...` line. The first launch lists the card; later launches
  use the kept list. The background check logs when it starts and when it ends. The report gives how long it took and
  the slow frames meanwhile.
- Distant land while the read is still going, and after a give-back: it must look the same. Cells whose bytes haven't
  arrived yet are read from the card, as before. The finish line counts cells built each way.
- The overhead of the instruments. The AI parts are timed 1 frame in 8 (a clock read per part). The texture counters
  are a few adds under the lock the cache already takes. Neither should show in the frame times.

## Build #29 (tested: results in BUILD_PERFORMANCE_HISTORY.md)

The route above. #29's tests were the first on it. `tools/perf/vita_log_report.py` reads them
the same way every time.

**Expected (Unverified):** no 1.7 s freeze after the New save. Fewer combiner states first met in play from the second
start on. Paced 40: about half the frames held 1 refresh and half 2, few late. The card and HUD lines say where the
time goes; their numbers aren't predicted.
