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

Run it once on "40, full view" and once on "60, view adapts". Send both logs. (From #36 there is no "60, view adapts":
the standard runs are Frame rate limit 40 and 30, at Very high, View 300%.) For #30, start the game twice before the
first run: the first start writes the kept file list, so the second start's startup time is the one to compare.

## Comparing builds (from #31 on)

The same route, the same save and both settings for every build, so one build's logs can be set against another's:

    python3 tools/perf/vita_log_report.py --compare <#29 40> <#30 40> <#31 40>
    python3 tools/perf/vita_log_report.py --compare <#29 60> <#30 60> <#31 60>

The table's first rows are the run's conditions: the save loaded, the Frame rate setting, the places travelled to. A
comparison is only fair where those match. Every number is read from what the log states. A row a build doesn't log
shows "-" (the parsers read #29's and #30's logs as before).

## Still to look into (performance)

- **Drawing the creatures** (from #40's look at Ebonheart, #39's logs): `actors` in `profile draw` was about 14.7 ms a
  frame with about 34 creatures on screen, against a 25 ms frame at 40 fps. The aim: cheaper without fewer creatures
  shown, lower animation quality or a shorter view. Not started.
- **The sight re-check in a fight** (#40's 8th suggestion, on hold): OpenMW looks again twice a second, ours every frame.
  To be weighed once #40's speed-ups are measured on the Vita (its `ai combat parts` line gives the lines of sight' share).

## Still to look into (looks and feel, from #41)

- **Hopesfire's glow** (#40's note 7, the picture in Sotha Sil): the blue streaks along the blade are the enchantment's
  shimmer laid on by the sword's own texture layout; OpenMW lays it by the angle you see each part from (a sphere map),
  so it moves evenly over the blade. Doing that here needs the direction each point of a carried item faces, which the
  converted bodies and weapons don't carry (their light is worked out at conversion). The wide beige see-through planes
  can't be explained without the sword's own model file: the converter's log describes that model's parts (`model
  report:` lines in `converter-log.txt`). #41's were wiped when the converter window put its summary in the log's
  place; from #42 the summary keeps them.
- **Your own swing's release** (found while matching #7): OpenMW plays a let-go blow on from its "max attack" mark, a
  weaker one from further on, toward "min hit". Your first-person swing always goes on from "min hit", so a full-strength
  swing of yours lands about a tenth of a second sooner than in OpenMW. Not changed in #41, so your own swings feel as
  they did.

## Optional testing files (off unless the file is there)

**From #38 these are switches on Options > Testing (TESTING.md)**: set there, a switch is on for the next start only and
then off by itself, so no file needs making or removing. `blowlog`, `clipcheck`, `layoutcheck` and `scriptprofile` are
always on from #38 (within a small time budget, their cost logged every 10 s as `measure: ...`), and their files do
nothing more. The files below still work as before for the others.

Each is an empty file put in `ux0:data/vitawind/` (any name-only file: VitaShell's "New file" makes one). The game
looks for it once, at startup; without it nothing about normal play changes. Remove it when the test is done and
restart the game.

| File | What it does | When to create it | When to remove it |
|---|---|---|---|
| `threadtest` | At startup, before the title, makes 600 short threads one after another, each opening a file, and logs `threads: test: ...`. Adds a second or two to the start. | Before the one start meant for this check (from #32). | Right after that start, before the route. |
| `fightcheck` | The fights' shortcuts checked the long way every time they are taken: #34's attack on sight shortcut against the full sum; (#40) the side check's list of those fighting against every loaded actor, and each sight line that passes a cell by walked through it all the same. Logs `diagnostic: the attack on sight's shortcut checked ...` at startup, every 10 s `fightcheck: N shortcuts worked out in full as well, D disagreed`, `fightcheck: N side checks made from every loaded actor as well, D disagreed` and `fightcheck: N rays that passed a cell by walked through it as well, D disagreed`, and a `fightcheck: DISAGREE on ...` line for each disagreement (the first 20 of each kind; none are expected, and the long way's answer is used for it). The checks cost what the shortcuts save, so fights are no faster while it is on. On the Testing page: "Check fight shortcuts". | Before one start meant for this check (from #34; #40's notes say when): a fight among many creatures, Ebonheart's shore. | After that run, before the timed routes: their numbers are taken without it. |
| `mapcheck` | The corner map's marker sizes (#35) worked out the way before #35 as well, and compared. Logs `diagnostic: the map's marker sizes checked ...` at startup, `mapcheck: N places compared with the way before #35 (T ms that way): all the same` after each load, and a `mapcheck: DIFFERENT for "..."` line for each place that differs (the first 20; none are expected, and the old count is used for it). That run keeps the old ~0.6 s pause a few seconds after each load. | Before one start meant for this check (from #35): one load outdoors is enough. | After that run, before the timed routes. |
| `offscreenposes` | #35's test file. From #36 what it tried is normal play, so the file does nothing: see `nooffscreenposes`. | - | Delete it whenever convenient. |
| `nooffscreenposes` | (#36) Switches off what is normal from #36: every person's and creature's bones are worked out at their own rate, in view or not, as before #36. Logs `diagnostic: every actor's bones worked out at its own rate as before #36 (nooffscreenposes)` at startup. Without the file the log says `world: the bones of those out of view left behind their animation's clock (offscreenposes, normal from #36)` and keeps its `offscreenposes:` safety counts each second (both "wrongly" counts 0 expected). | For one comparison run at 40, after the ordinary #36 runs, from the same save. | Right after that run. |
| `smallreads` | (#36) Files are read from the card in the C library's 1 KB pieces, as before #36, not 64 KB. Logs `diagnostic: files read in the C library's 1 KB pieces as before #36 (smallreads): loading slower`. Loading is expected to be slower with it. | For one comparison run (a fresh start and its first load is enough), after the ordinary #36 runs. | Right after that run. |
| `fixedcellorder` | (#36) The cells around the player are read in the fixed order before #36 (north, east, south, west, then the corners; the ring by distance and the walking direction) and not nearest and in front first. Logs `diagnostic: cells read in the order before #36 (fixedcellorder)`. | For one comparison run, after the ordinary #36 runs: a fresh load and a walk. | Right after that run. |
| `nokeeptextures` | (#36) Pictures are let go as soon as no cell holds them, as before #36, not kept for a reload. Logs `diagnostic: textures let go as soon as no cell holds them, as before #36 (nokeeptextures)`. Only reloads and loads elsewhere are affected. | For one comparison run with a same-place reload and a load elsewhere, after the ordinary #36 runs. | Right after that run. |
| `blowlog` | (#37) A line for each blow an enemy aims at you: `combat: blow <who> (<weapon>, speed <n>): <how it ended>; <distance> apart (reach <n>), <height> above (within <n>), chance <n>%, <ms> after its last`. How it ended: landed, the dice missed, out of reach, too high or low, not facing. Without the file the 10 s summary `combat: enemy blows in ...` is written anyway (it is cheap); the file adds the line for each. Nothing about the fight changes. | Before one start meant for fights (from #37): fight a few enemies of different kinds, with different weapons, on level ground and from a height. | After that run, before the timed routes. |
| `clipcheck` | (#37) Every 5 s, each person and creature within 4000 units of you is measured against the floor and walls around it, and a line is logged for anything that looks wrong: `clipcheck: <who> (person/creature, flies/swims) at x y z, <n> from you: a surface <n> above its feet; <n> below the floor under it; <n> over the floor; its model <n> into the ground ...; no floor under it`. Informational only: nothing is moved. Costs a little every 5 s. | Before one start meant for this check (from #37): go where you saw the clipping (the Vivec bridge with the ordinator, netches), and stand near them for 10 s. | After that run, before the timed routes. |
| `layoutcheck` | (#37) Text drawn over other text, or past the screen's edge, logged once a session as `layoutcheck: "<text>" at x,y w x h and "<text>" ... cross by w x h; this screen's buttons: ...`. See UI_QUALITY.md. Costs a little on every frame with text. | Before one start meant for looking at the menus (from #37): open every screen you can (title, Load, Options pages, inventory, map, journal, dialogue, barter, the rest menu...). | After that run, before the timed routes. |
| `scriptprofile` | (#37) The script that was slowest the first time a frame's scripts took over 8 ms (in your logs: boneScript) is timed command by command from then on: `scripts: inside <name>, <n> runs over <s> s, <ms> a run: <command> <share>% (<n> a run, <ms> each), ...` with each slow-script line. Only that script is timed; the others cost nothing more. | Before one start meant for this check (from #37): play 3 minutes in Vivec. | After that run, before the timed routes. |
| `reloadicons` | (#37) Switches off what #37 changes: the interface's font, frames and 19 icon pages are let go and read again at every load, as before #37. Logs nothing more; without the file the log says `ui: the theme kept from before ...` at each load. | Only if the HUD's icons look wrong after a load: one run to compare. | Right after that run. |
| `showfar` | Removed in #34: does nothing now. (#32: drew the far cells reddish and the distant land greenish.) | - | Delete it whenever convenient. |
| `nohills` | Removed in #34: does nothing now. (#33: drew the distant land without its hill test.) | - | Delete it whenever convenient. |
| `autoshot` | (older) A picture saved after the load, for scripted checks. | Only when asked. | After. |

## Build #45 (built by GitHub from this branch)

Known-good baseline: **build #41** (6037e10), the last build played; #42 to #44 haven't been played yet, and this build
holds them too. The rest of the OpenMW 0.52 and 0.53 list in HANDOVER.md, each read in OpenMW's own commits. No save or
conversion changes: no re-conversion needed beyond #42's (its converter log only).

### Changes
1. **Spells aimed ahead of you** (#9345): a spell thrown at you from more than 512 units is aimed where you will be, as
   Morrowind does (1.25 times your speed, level with the ground). They were aimed where you stood, so a sidestep always
   dodged them. Arrows are not led, as in OpenMW. Our spells' own flying speed is unchanged. (`mwmechanics/movingtarget.hpp`)
2. **The Sound effect is heard** (#9082): its noise loops as loud as its magnitude while it is on you, a loaded save
   included. It was never played here at all.
3. **Creatures with no casting animation** (#8257; the centurion spider's heal) move as in their first attack and cast at
   once. They stood still and cast after 0.6 s.
4. **Paralyzed** (#9101): you no longer crouch, stand up, or ready or put away a weapon or magic. Menus still open.

### Looked at, nothing changed
- Already so here: guards go only for hostile creatures (#9023), GetCastPenalty's sign (#9083), the crossbow's release and
  follow-through in one (#9321), a knockdown while readying (#9258: the weapon or hands count as out from the press).
- Nothing here it applies to: eating from a dragged stack (#9342), a magnitude of 0 shown for a spell cast in a pause
  (#9382: rolled as it lands here).
- Not taken: ToggleAI kept over a load (#9137), a console command for testing; a load turns the AI back on here.
- **Left for later: #6117**, fighters picking the nearest of several foes again each frame. Here each keeps its foe till
  that fight ends, and the quest fights were tuned on that; they need game data to re-check, which isn't here.

### Checked on the PC
New `castcheck` (the aim standing, moving, near and after a teleport; the cast's animation and timing; the noise; the
buttons while paralyzed), also run by GitHub. `combatcheck`'s 72 s fight is the same line for line as before (no spells in
it). All 26 earlier checks pass.

### Only the Vita can show
- The Sound effect's noise: whether it is too loud, and that it stops when the effect ends.
- How much harder casters are to dodge at a distance.

## Build #44 (prepared, not yet built)

Known-good baseline: **build #41** (6037e10). Fixes taken from OpenMW's 0.52 and 0.53 change lists, each checked against
OpenMW's own code before it went in. No save or conversion changes; no re-conversion needed.

### Changes
1. **Jail terms as OpenMW serves them** (#9449): the screen fades out, you're taken to the prison, then a small "in
   prison" panel and bar while the days pass, one each frame, so quest scripts see every day go by (here they all
   passed at once). Each day now counts as a day's sleep, as in OpenMW: health, magicka and fatigue come back and spell
   effects run their course (a term here restored nothing). Days are the bounty over `iDaysinPrisonMod` (it was a
   fixed 100). A script's GoToJail during a talk waits for the talk to close, as OpenMW's does.
2. **Levitating over lava** (#9257): only someone standing on lava is hurt; the player levitating or flying, flying
   creatures, levitating people and those falling past it no longer are.
3. **Falling speed** (#9409): the fastest fall is Morrowind's 4005.5 units a second (it was 3000). Fall damage goes by
   the height fallen, so it is unchanged; a long fall just lands a little sooner.
4. **Soul Trap** (#4973, #9435): cast on a person or a creature with no soul, it says "Invalid target" and doesn't stay
   on them; it still counts as a hostile spell, as in OpenMW.
5. **Sneak training** (#9384): time spent sneaking unseen builds up even with nobody near, and trains Sneak once
   someone comes into range without noticing; it is lost on being seen or standing up.

### Checked against OpenMW and already the same here (nothing to do)
Knockdown by the damage before armour (#9154); Position's angle converted twice for anyone but the player (#9247);
elemental shields burning archers (#9361); Calm keeping allies out of a fight (#9328); autocalc spells for every copy
of an NPC (#9273, ours are per NPC record); saves written to a temporary file first (#8254); the save list skipping
leftover temporary files.

### Checked on the PC
New `jailcheck` (a made-up 5-day term run frame by frame: one day a frame, the fade and bar times, GetPCInJail all
through, healed and rested, the release message, a term waiting for a talk, one term for two GoToJails).
`gravitycheck` gains the fall speed (fails on the old code at 3000, passes at 4005.5); both now run on GitHub too.
All 26 earlier checks pass; Vita-only files checked against the Vita's headers. `bug-jail-term` (game data) waits 8 s
now, for its 99 days a frame each.

### Only the Vita can show
- The jail panel (it needs a game in progress, so the title-screen preview can't reach it): a guard's "Go to jail".
- Nothing else should look different.

## Build #43 (built: run 50)

Known-good baseline: **build #41** (6037e10, the last one tested in full). Each change below is its own commit, so any one
can be undone alone. Nothing changes the game's rules, saves or converted data: the same picks, bytes and values,
found or read faster. No new conversion needed.

### Changes
1. **Your notes on the picture.** The text typed with "Note this moment" is now written across the top of its
   picture, as the file's second line, and first in the report tool's output (`components/debug/notestamp.cpp`).
2. **Script hitches.** Scripts that look up a named object (GetDisabled, OnDeath, ...) went through every slot added
   since the last index rebuild, up to 6000: 0.13 to 0.18 ms a lookup, and 11 to 26 ms script frames. New slots now go
   into a table once; the choice of which object a name means is unchanged (`World::findRef`). Index rebuilds, 9 to 20 ms
   every 30 to 40 s in #41, now happen only when a lot has changed.
3. **Launch, about 3 to 4 s shorter** (game data took 14.4 s in #41):
   - the people's data parts were read twice (once only to count them): now once (about 1.4 s);
   - the game data's JSON is parsed into large blocks, freed at once (22% faster on the PC, `components/misc/jsonarena.cpp`);
   - the 93 skeleton files were counted with a look at the card each (about 12 ms a look, 1.2 s): now about 15 looks;
   - the card's read method was measured at every launch (0.5 s): now on each build's first launch, kept in
     `ux0:data/vitawind/card.txt`;
   - autocalc NPCs' spells: NPCs with the same stats and race share one working out.
4. **Cell loads.** Packed files (cells, people, skeletons) were inflated a few bytes per read; the stream now inflates
   16 KB ahead and hands small reads out of that, and skeleton keys are read 64 at a time. A Balmora cell's people took
   1.4 s of its 2.1 s load in #41.
5. **Measurements, for the next logs:** the sound update's parts each second (`profile sound:`); the graphics setup's
   parts at launch (1.8 s unexplained in #41); the autocalc time; the script profiler moves on to the next slowest
   script after a minute.

### Checked on the PC
New checks, each against the way before it, now also run by GitHub on every push: `notestamp_check`, `findrefcheck`
(80,000 lookups against a plain search: 0 differ; 0.33 against 3.6 us), `gameloadcheck` (the same data read with and
without the blocks), `zstreamcheck` (the Vita's stream code: 34,000 reads, every byte right), `skelcountcheck` (0 to 300
files counted right), `skelreadcheck` (24,467 skeleton values as written, through the Vita's stream), `autocalccheck`
(1569 NPCs' and 3000 player picks the same as before). All earlier checks pass. Vita-only files checked against the
Vita's headers.

### Only the Vita can show
- Launch time (the `game data in` line), cell loads (`people` in the `cell: ... read in` lines), script hitches.
- Nothing else should look or play differently.

## Build #42 (built: run 49)

The first build after the handover (HANDOVER.md): if it isn't liked, go back to #41. Every change follows OpenMW. The
converter changes (its log only), so convert again only to get Hopesfire's report.

### Changes
1. **Light patches on Seyda Neen's beach** (#41's notes 4 and 5). The sun and sky's shine on the water (the "sun road")
   was drawn at the water level, but the converter draws the open sea 4 units under it. On shore ground between the
   two, where no water shows, the shine still lay over the ground, brighter or fainter as the view turned. It now lies
   on the sea as drawn (`source/engine.cpp`, `kSeaDrawnUnder`).
2. **Seeing through cave roofs while levitating** (#41's note 1). The view now starts 1 unit ahead of the eye, as
   OpenMW's (`near clip = 1`), not 5: its corners reach 1.54 from the eye, and the head's own sphere keeps every roof
   and wall the body stops at at least 4 away. #41's extra rule (the eye kept 10 under a roof) isn't OpenMW's and isn't
   needed now, so it's gone. A spot where the rock you see hangs lower than the rock you bump into can still be seen
   through, as in OpenMW.
3. **The converter's log keeps its report lines.** The window put its short summary in the log's place at the end and
   wiped #41's Hopesfire report with the rest; the summary now ends with the `model report:` lines, and the line naming
   any sounds or voice lines your install doesn't have (build 41 found no voice file for 15 different lines, mostly greetings: whether
   they are absent from the install, that line says).

Left as it is: the sea floor's straight edge where a cell with land meets one without (#41's notes 2 and 3). OpenMW
draws a cell without land the same way (its default texture, plain colour, at -2048), so the edge is there too.

### Checked on the PC
- `tools/test/sunroad_check.py` (new): the sun road's depth is the converter's, outside only.
- `tools/test/ceilingcheck.py`: against the near plane read from the source; the eye's least room is 4.0 (jumping under
  a roof), 5.1 flying along under a slope, 6.0 under a flat roof, all past 1.54; passages and walking as before.
- `tools/test/converterlog_check.py` (new): the window's own conversion step with a made-up converter; the summary keeps
  the report and the missing-sounds line and nothing else.
- All of #41's checks again: gravitycheck, seafloor_check, windup_check, modelreport_check, combatcheck, posecheck,
  swimcheck, picturecheck, actordata_check, canfight_check, fightterm_check, maplabels_check, report_check, omwfogcheck,
  loosecheck.

### Only the Vita can show
- Seyda Neen's beach without the patches; the sea's shine as before out on the water.
- Cave roofs while levitating; nothing new flickering far off (the depth test's precision with the nearer start).

## Build #41 (tested on the Vita)

Benchmark (save_001, settings as #40): 39.1 fps at the 40 limit (1% low 28), 29.9 at 30, reload 39.8, load elsewhere
39.9; the whole route walked, nothing held up or skipped: the same as #40. Notes: cave roofs better but still seen
through in places (#42 2); the sea floor's edge (left, as OpenMW); light patches on Seyda Neen's beach (#42 1). Only rats
were fought, so the wind-up wasn't seen; the guar and the Vivec ordinator weren't visited. The Hopesfire report was
wiped from the converter's log (#42 3). `tools/perf/history/build41.json`.

### As prepared

Four fixes from #40's play notes and a report for a fifth, each its own commit. The converter changes, so this build is
converted again.

### Changes

1. **No creature left hanging in the air** (`mwphysics/movementsolver.cpp`; #40's guar by the Vivec cantons). A creature
   whose ground hadn't loaded yet is held where it is until it has (since #36, so it doesn't fall through the world). The
   guar was held for about a minute: it waited for cells to the west that were never going to load, since you weren't
   heading there. Now it waits only for a cell next to you, so one that is really coming in, and for at most 15 s; after
   that it falls as anything else. Once it has stood on the ground it isn't held again.
   - **The ordinator on the Vivec bridge** (his fall at 308.8 s in #40's log): he stood in the cell east of the one he
     was listed in. When you walked away that cell was put away, his walkway with it, and he fell. Now someone whose own
     ground cell is put away stays where he is, as OpenMW stops everyone in a cell that isn't loaded, and he is on his
     walkway again when it comes back. The log says `held ... the cell it stands in isn't loaded` once for each.
2. **No seeing through a cave ceiling while levitating** (`movementsolver.cpp`; #40's note in Ebonheart's Underground
   Caves). Your head was kept out of the ceiling, but the eye's view starts a little in front of it, and the corners of
   that view reached through a low or sloping roof. Now, while you're off the ground, the eye keeps 10 units from any
   surface, by moving you down a little. On the ground, walking and running in low passages is as before.
3. **A sea floor where the game has no land** (`tools/convert/terrain.py`, `convert_cell.py`; #40's note 6). Out at sea,
   cells without land data had no ground at all: you could swim down forever, and the world map's tiles for them looked
   different. OpenMW gives such a cell a flat floor at depth 2048, drawn, walked on and on the maps. The converter now
   does the same, with the default ground picture, and draws it cheaply (512 triangles a cell, against 8,192 for land).
   Cells with land keep their own heights exactly: the converter had also been letting a cell without land flatten the
   shared edge of its neighbour, which is fixed.
4. **Enemies wind up by how hard they mean to hit** (`mwmechanics/aicombat.cpp`, `tools/convert/actors.py`; #40's 7th
   suggestion), as OpenMW. Each blow gets a strength from 0 to 1. The enemy draws back between its animation's "min
   attack" and "max attack" marks until it reaches that strength, and lets go; a weaker blow skips part of the swing
   before the hit. So a hard blow comes a little later and a weak one sooner (by how much is set by the game's own
   animation marks, a few tenths of a second, at the weapon's speed). The strength also sets the damage, the fatigue spent and the follow-through, as before.
   A blow that misses, or swings at nobody, follows through as the weakest, as in OpenMW (it was a random one). A
   creature's own attacks (bites, claws) have no wind-up, as in OpenMW, and their strength is OpenMW's for that case:
   0.1 more than a roll, at most 1. #40's weapon speed and pauses, the levitation rule and every exception are unchanged.
   The converter now keeps those marks (as an extra group beside each blow); with data converted before #41, enemies
   fight exactly as in #40.
5. **Hopesfire's model described in the converter's log** (`tools/convert/modelreport.py`; #40's note 7), informational
   only: nothing converted changes. Near the start of `converter-log.txt`, lines beginning `model report:` give the sword's
   record, whether its model came from the game or a mod laid over it, and each of its parts: its size, picture, colours,
   how it is blended, whether it is drawn on both sides, what moves it, the nodes it hangs from. That says where the
   wide beige planes come from. It can't stop a conversion: a model it can't read is only said so.

### Checked on the PC

- `tools/test/gravitycheck.py`: 9 new cases with made-up cells loading and unloading around a guar and an ordinator: the
  guar isn't held for a cell that isn't coming; is held while one next to you comes in, and falls once it has; is never
  held over 15 s; the ordinator stays on his walkway while his cell is out and is there when it's back; one stepping off
  a ledge still falls. All earlier cases as before.
- `tools/test/ceilingcheck.py` (new): a made-up cave with a flat roof, a 45° sloping roof, passages 150 and 130 high
  (levitating) and 132 high (walking), and a jump under a low roof. The eye keeps its 10 units everywhere (it came within
  4 to 6 units without the fix: 3 checks fail on #40's code), and you get just as far along every passage as before.
- `tools/test/seafloor_check.py` (new): made-up land and sea cells through the converter: land kept exactly (shared edges
  too); the sea cells' floor drawn flat at 2048 to the edges, near and on the horizon; the game's own collision finds it
  at all four corners and a swim straight down stops on it; the world map shows it as deep sea.
- `tools/test/combatcheck.py`: with old data (no marks) the whole 72-second fight is #40's frame for frame except the
  dagger bandit's follow-through after swings at nothing (196 of 22,392 lines, its animation only). A new run with the
  marks: every blow let go and landing when OpenMW's rules say, within a frame; strengths spread over 0 to 1; the bandits
  still back off from a levitating player and come back. Breaking the release or the skip on purpose fails these rules.
- `tools/test/windup_check.py` (new): the converter keeps the marks from made-up text keys in the form of the game's, a
  blow without them is kept as before, and marks out of order are left out.
- `tools/test/modelreport_check.py` (new): a made-up sword (a blade, and a see-through plane that adds its light, turned
  to the eye and scrolled): every part's lines as above; an item with no model, a missing or unreadable model, or no item
  of that name is only said, never stops the conversion.
- All other checks as before: posecheck, swimcheck, picturecheck, actordata_check, canfight_check, fightterm_check,
  maplabels_check, report_check, omwfogcheck, loosecheck. (instancecheck needs the game's own files.)
- No screen changes. Only the Vita shows the real Vivec bridge, the cave, the sea floor and how the fights feel.

### Expected, not measured (estimates)

- Frame rates as #40's. Out at sea the new floor adds a few hundred triangles a cell; on the benchmark's route, none.

### Before installing

**Convert again** (the sea floor and the wind-up marks are in the converted data). On the Vita, replace
`ux0:data/vitawind/data` with the new one. Saves and settings are elsewhere and stay; #40's saves load as they are. If
you install the VPK before converting, fixes 1 and 2 work at once; the sea floor and the wind-up wait for the new data
(until then enemies fight as in #40).

### Test (TESTING.md)

1. The benchmark once, as for #40, to compare.
2. If you can: the guar's spot by the Vivec cantons, and the ordinator's bridge, walking away and back; levitating in
   Ebonheart's Underground Caves against the roof; swimming down out at sea past where the ground stopped, and the map
   there; a fight with a few people with weapons.
3. Options > Testing > Pack logs; send `vitawind-logs.zip`, and the converter's `converter-log.txt` (in the folder it
   made) for Hopesfire's report.

## Build #40 (tested on the Vita)

Fights compared with OpenMW's source (the findings shown and agreed first): the slowdown at Ebonheart, the weapon's speed,
and a levitating player. Nothing about the drawing, the loading or the saves changes.

Tested (logs b40-0001 to 0003, `tools/perf/history/build40.json`): the benchmark at 40 fps 39.2 fps, 1% low 29 (#39: 39.0
and 28), no pauses, the route walked whole; 30 fps 30.0. Ebonheart's shore: about 27 to 38 fps against about 20 to 25 in
#39, the AI about 4 ms a frame against 10 to 13. Your notes led to #41: a guar held in the air, the ordinator's fall when
you walked off, seeing through a cave ceiling while levitating, no sea floor where the game has no land.

### Changes

Speed-ups (the same fights, worked out with less work: tools/test/combatcheck.py, below, finds every frame the same):

1. **"Could I fight there?" before the sight line** (`mwmechanics/combat.cpp`): a creature that would attack on sight asks
   whether it could fight you where you are before tracing its line of sight, as OpenMW does. #39's Ebonheart log: about
   40 fish and dreugh under you, once you were out of the water, each traced a line through the land every frame (about
   460 ray tests a frame, about 8 ms). The log's new line `ai: N would attack on sight; M of them couldn't fight the
   player there, no line of sight traced` counts them.
2. **The list of those fighting made once a frame** (`mwmechanics/actors.cpp`): every idle creature and person asked "is
   someone of my side in a fight?" by looking at every loaded actor (up to 132 actors near Ebonheart in #39's log: over
   17,000 looks a frame). Now the
   few fighting are listed once a frame and each asks only of them.
3. **Sight lines skip the cells they don't pass** (`mwphysics/physicssystem.cpp`): a line of sight was walked through every
   loaded cell's collision, a step at a time, even one it never comes near. One that passes a cell by more than two of
   its grid squares now skips it (the walk could find nothing there). `profile draw` ends with `rays past a cell N`.

Measurement (nothing about play changes):

4. **Where a fight's time goes**: `ai combat parts a frame (the same frames): can it fight there, fleeing, lines of sight,
   chasing, combat moves, the rest`, timed one frame in eight as the AI's other parts.
- **The ordinator's fall** (`mwphysics/movementsolver.cpp`): `world: X falls from Z (floor F) at x y in "cell" (grid)`.

Gameplay, as OpenMW:

5. **Weapons swing at their speed** (`mwmechanics/aicombat.cpp`, `mwrender/animation.cpp`): an enemy's blow, its wind-up
   and follow-through play at the speed of the weapon it holds (a 2.5 dagger two and a half times as fast as a 1.0
   longsword; fists and a creature's own attacks at 1). The pause before its next blow is OpenMW's: 0.1 s plus up to
   0.99 s at random, counted down a quarter second at a time once the blow is over: 0.25 to 1.25 s, about 0.8 on average,
   the same at every speed (it was about 0.8 at speed 1, but the weapon's speed changed the pause, not the swing). The
   blows' timing in your logs (`combat: enemy blows ...`) will show the difference.
6. **A levitating player out of reach** (`mwmechanics/canfight.hpp`, `combat.cpp`): outdoors, a creature that can't fly,
   or a person, gives the fight up on a player levitating higher over it and over the land than its attack reaches; one
   that has traded blows with you backs off instead, and both come back once you're down. Cliff racers and other fliers
   follow you up. Archers and throwers with something left to shoot or throw, and casters with a spell that reaches,
   reach far enough to fight on (OpenMW's 3000 for a bow's arrow at speed 1); one out of arrows fights with its fists,
   so it is treated as the others. The land's height is the land's alone, not a building's (OpenMW's). And as in OpenMW,
   one whose side is merely in a fight joins it only where it could fight you (one whose side you struck joins at once,
   as before). The log says `gives up: it can't fight the player there (in the water, on it, or levitating out of its
   reach)`.

Not changed:

- **The wind-up by the blow's strength** (#40's 7th suggestion): OpenMW holds a blow's wind-up longer for a harder one,
  between its animation's "min attack" and "max attack" marks. The converter doesn't keep those marks for the third-person
  animations (it does for the first person's), so it can't be matched exactly without a converter change and converting
  again. Left for a later build.
- **The sight re-check in a fight** (the 8th): on hold, see "Still to look into".
- Every existing exception stays as it was: fish never flee onto the shore (#37), a creature that can't get any closer
  stands still, a fish fights one in its reach and its sight (#27).

### Checked on the PC

- `tools/test/combatcheck.py` (new): the game's own fight code on a made-up shore, 31 creatures and people (fish,
  dreugh, kagouti, guar, cliff racers, two bandits with a fast dagger and a slow hammer, people, a guard, a follower), the
  player going a set way for 72 s: on land, wading, swimming, levitating over the sea and the land, walking on the water,
  on a ledge, behind a wall. After speed-ups 1, 2 and 3, all 22,392 lines of its frame-by-frame record were the same as
  #39's (and the sight line ray tests over the run down from 93,495 to 64,506, 51,548 of those skipping a cell). With
  the `fightcheck` switch on, 45,000 side checks and 51,000 skipped rays worked out the long way too: 0 disagreed. Its
  rules for 5 and 6: the bandits' blows wind up in 0.20 and 0.56 s and their animations run at 2.5x and 0.9x, the
  pauses 0.25 to 1.25 s (0.87 on average over 82 blows); a kagouti and a dreugh give up on the levitating player, the
  bandits and a dreugh that swung back off, all come back afterwards, a cliff racer follows. Those rules fail on #39's
  code. A second run adds two archers: the one with arrows keeps fighting and shooting a levitating player, the one
  out of arrows backs off like the bandits and comes back (a run of its own: more actors throw everyone's dice
  differently, so the first run stays as it was checked).
- `tools/test/canfight_check.py`: the rule against OpenMW's own, written out from its source, over all 256 creature
  movement flags and a person, in every place (now levitating too): 3,084 answers, 0 different.
- Only the Vita can say how much faster Ebonheart is, and how the fights feel.

### Expected, not measured (estimates)

- Ebonheart's shore with many fish: the AI's `choices` from about 8-13 ms to a few, so about 19 fps to about 23 (the
  creatures' drawing, about 15 ms there, is unchanged: "Still to look into").
- Elsewhere: little change; frame rates on the benchmark's route the same.

### Before installing

No converting needed: install the VPK over #39. Saves and settings stay as they are.

### Test (TESTING.md)

1. The benchmark once, with your usual save and route (the same as #39's, to compare).
2. Play as usual. If you can: Ebonheart's shore with the slaughterfish, levitating over them and over land creatures, and
   fights with fast and slow weapons (a dagger and a war axe or hammer).
3. Options > Testing > Pack logs; send `vitawind-logs.zip`.

## Build #39 (tested on the Vita)

World fixes and faster loading. Combat is #40's (compared with OpenMW's source first, the findings shown before any change).

Tested (logs b39-0001 to 0003, `tools/perf/history/build39.json`): the benchmark like for like with #38's second run
(same save, route and settings): 40 fps pass 39.0 fps, 1% low 28, the same as #38; 30 fps pass 30.0. Loading: a
clothing or body file opened in 19.4 ms (#38: 85.6), a loose file 16.0 ms (45.4); the view in full detail 10.1 s after
the load (15.1); a cell streamed in 753 ms on average (847). Play: the ordinator stands on the Vivec bridge's walkway
again, slaughterfish and land creatures keep to their ground, an OpenMW save's interiors map and items came over. Your
own play's log (b39-0002) found the Ebonheart slowdown, about 19 fps among 40 fish: #40's subject.

### Changes

- **Fewer slow file openings** (the SD card searches a folder from its start each time a file is opened, so a file in a
  folder of thousands takes longer). #38's benchmark logs: the clothing and body pieces (`data/fp`, 3,537 files in one
  folder) took 85.6 ms an opening, 9.4 s in all; the loose textures (`Data Files/Textures`, 4,731 files) 178 ms, 4.1 s;
  the cells, already split into 64 folders, 12 ms.
  - The pieces now go in 64 folders as the cells do (`tools/convert/level.py`, `components/files/datapath.hpp`
    `fpPath`). Data converted before still reads (the game looks for `fp/layout.txt`).
  - The converter packs the loose pictures (Textures, Icons, BookArt) into `vitawind-pictures.bsa` in the copied
    `Data Files` (`tools/convert/picturepack.py`), read as Morrowind's own archives are, from one index. A loose picture
    found later, and `data/files`, still win over it (`components/vfs/manager.cpp`). The log says how many come from it,
    and over how many old loose copies, which can be deleted.
  - The first start says in the log when a converted folder holds old files the conversion didn't make.
- **The ordinator in the Vivec bridge** (`mwphysics/movementsolver.cpp`): his cell came in before the deck's, so he fell
  from the walkway onto the floor inside the deck, and the saves kept him there. Now someone new to the loaded cells is
  held where the level placed them until the cells round them are in, and someone standing under a floor at the height
  they were placed at, with room over it, is put back on it (it mends saves that hold him in the deck). A merchant behind
  a counter, someone who has stood on a floor since, and interiors are left as they were.
- **Creatures and the water** (same file): a fish or slaughterfish doesn't swim up into water shallower than its depth (50
  under the surface) or onto land, and a land creature doesn't walk into water deeper than it wades (64); one already
  in the wrong place can still go the right way. Creatures that both swim and walk are unchanged.
- **Animations' pace** (`mwrender/animation.cpp`): a walk, run or fly cycle follows how fast the creature moves, climbs
  and dives included, or how fast the AI asks it to move when that is more (as OpenMW). A cliff racer diving at you, or
  hovering against you to bite, covered little ground and flapped at half speed. #35's and #36's animation work is
  unchanged (the clocks still run every frame; only the bones of the unseen wait).
- **OpenMW saves bring the interiors' map over** (`mwstate/omwsave.cpp`, `mwgui/mapwindow.cpp`): OpenMW's explored areas
  of every interior, made the game's own the first time you're in each (the map's area is only known then), and kept in
  the save till then. A map the game already has of an interior is never laid over. Your Vita saves are unchanged: only
  a save brought over from OpenMW carries them. save33: 905 interiors, about 150 KB more in each save till visited.
- **The benchmark** gives the average frame time, not the middle one (the report tool reads both).

### Expected, not measured (estimates)

- Loading: the clothing and body pieces' 9.4 s of openings down to about 1.3 s, the loose pictures' 4.1 s to almost
  nothing. Spread over the loading threads, so the land and people come in sooner, not the whole load shorter by 12 s.
- Frame rate: unchanged (the new checks run once per actor as it comes in, and on a creature's step only near water).

### Before installing

Convert again (both file changes need it). On the Vita, delete `ux0:data/vitawind/data` before copying the new `data`,
or at least its `fp` folder: old pieces left beside the new folders would still be searched. The old loose pictures in
`ux0:data/vitawind/Data Files` (the `Textures`, `Icons` and `BookArt` folders) can be deleted too, to free space: the new
`Data Files` has them in its archive. Your saves and settings are elsewhere and stay.

### Test (TESTING.md)

1. The benchmark once, with your usual save and route.
2. Play as usual: the Vivec bridge (the ordinator on the walkway), slaughterfish near the shore, cliff racers diving,
   and an interior you explored in OpenMW (an OpenMW save, loaded once, then saved here).
3. Options > Testing > Pack logs; send `vitawind-logs.zip`.

## Build #38 (tested on the Vita)

Testing made easier: no hand-made files, one file to send. TESTING.md is the guide. Combat and the land are #39's.

### Changes

- **Logs kept per launch** (`components/debug/logkeep.cpp`): each start moves the last launch's log, a crash's included,
  into `logs/` under the build, launch number and date; the folder is kept under 100 MB (the oldest deleted, the newest
  5 always kept).
- **Self-describing logs**: the launch's name, the switches on, how long the Vita had been on (`launch: the Vita on for
  ...`); `mark:` lines for menus, cells, swimming, fights, setting changes and notes (`mwbase/activitymarks.cpp`,
  `components/settings/settings.cpp`).
- **The Testing page** (Options' sixth tab, `mwgui/systemmenus.cpp`): Run the benchmark, Benchmark save, Record the route,
  Pack logs (`components/debug/logpack.cpp`: one zip), and the comparison switches for the next start only
  (`components/debug/testswitch.cpp`). "test launch" by the title's build number while one is on.
- **Measurements always on** within budgets (`components/debug/measure.cpp`): clipcheck (at most 3 actors a frame, a round
  every 5 s, each actor told at most once a minute; fliers and swimmers no longer reported as "no floor"), layoutcheck
  (only when a frame's text changed, at most every 15 frames), the blow log, the slow-script timing; their cost every
  10 s.
- **Note this moment** (game menu, `mwbase/momentnote.cpp`): a half-size picture read from the screen (the Vita's first
  working screenshot, `platform/vita/gxm.cpp`), position, the nearest 24 actors and how they stand, the last 10 s of
  frames, the last 64 log lines, and optionally what you noticed.
- **The automatic benchmark** (`testdrive/benchmark.cpp`): a recorded route replayed on a copy of a save at 40 and 30,
  then a reload and a load elsewhere (the pass with the checks off dropped after the first full run measured them at
  0.12%; a route recorded with its times is replayed at the player's own pace and view); real frame times and the play
  log; nothing of yours written while it runs (`g_benchmarkGuard` in saves, the save list and `settings.txt`). The route is followed by the benchmark's
  own steering along the recorded line. Each walking pass reports the share of the route walked, the hold-ups and the
  points skipped; one that skipped any, was held up more than twice or stopped short is marked NOT LIKE FOR LIKE, and
  the report tool warns before comparing it.
- **The weapon is no longer put away by itself** (`mwmechanics/combat.cpp`): it was after 20 s without a fight, and when a
  menu opened. Now only the button and a script's PayFine put it away.
- **OpenMW import** (`mwstate/omwsave.cpp`, separate commit): an emptied body or container stays empty (Almalexia's in
  Sotha Sil's dome came back with her things: 254 containers, 266 creatures and 8 people in save33 were the same);
  faction reactions changed in play are carried over. The interior map's explored parts are #39's.
- **The report tool** reads Pack logs' zip, the #38 lines, fights against the rest, a timeline, the benchmark's passes,
  and keeps a build's numbers in `tools/perf/history/` (`--history`).

### Expected, not measured (estimates)

- The always-on checks cost well under 1 % of the frames' time (the `measure:` line will say; the benchmark's second
  pass, with them off, shows the difference).
- Starting the game: under 0.1 s more for moving the last log; Pack logs a few seconds for a large log.

### Test (TESTING.md)

1. Set up the benchmark once (record a route, choose a save), then run it from the title. Twice if you can, restarting
   the Vita before the second.
2. Play as usual. Use Note this moment for anything odd, and check that your weapon stays out.
3. Load an OpenMW save that had emptied containers or bodies (Sotha Sil's dome) and look at Almalexia.
4. Options > Testing > Pack logs; send `vitawind-logs.zip`.

## Build #37 (tested on the Vita)

Fixes from #36's test, measurements for #38's combat and loading work, and the interface check (UI_QUALITY.md). Combat
timing and behaviour are unchanged apart from the water fixes. Each change is its own commit.

### Changes

- **Creatures and the water, as the data really is** (`tools/convert/build_game.py`, `mwmechanics/canfight.hpp`): #36's
  converter kept a creature's movement only when it could swim or fly, so a guar, a kagouti or a nix-hound read as having
  none, and the water rule let them chase you in deep water (your Part 4). The converter now records every creature's
  movement (with a mark that it did); data converted before #37 is read as #36 meant it (no movement recorded: a
  walker). A creature that can only swim (a slaughterfish, a dreugh) no longer gives up and backs onto land.
  `tools/test/actordata_check.py` runs the converter and the game together on 96 made-up creatures, with #36's data and
  #37's; it fails on #36's code. **Reconverting is needed for the converter part**; until then the game's reading of old
  data covers the walkers.
- **Swimming with a weapon out** (`mwrender/animation.cpp`): people chasing you with a weapon out played the land run
  in deep water; they swim now (the weapon's own swimming animation where the skeleton has one). `tools/test/swimcheck.py`,
  on the game's own animation code; it fails on #36's code.
- **The HUD's icons** (`mwgui/widgets.cpp`): the font, the frames and the 19 icon pages (4.75 MB) were let go and read
  again at every load (2.5 to 5.8 s in your logs), so the weapon, spell and effect icons came late. They are kept when
  the game loaded is from the same folder, and a page something is drawing from is read next. New line after each load:
  `hud: first drawn after the load (from the HUD's first frame): map picture <ms>, weapon icon <ms>, spell icon <ms>,
  magic at work <ms>`. Switch off: `reloadicons`.
- **Save deletion on the title** (`mwgui/loadingscreen.cpp`): Load game, then Square on a save, then the same "Delete
  ...?" question as in play. A starting point, or a save being written, can't be deleted.
- **Title screen**: the build number is part of the name line (it was drawn under it); the Options' brightness bar moves
  its preview as in play.
- **Very high is 300 / 300 / 300** (Small things 300 %, was 310 %). A settings file with #36's Very high is moved to it
  once (`settings: #36's Very high ... from #37` in the log); any other setting is left as it is (`tools/test/picturecheck.py`
  checks all 49,140). Small things are drawn 10 m nearer at the farthest; the difference is hard to see.
- **View distance moves Small things and People** to its own value (as you asked in #36).
- **Measurements** (cheap, or behind a testing file): the enemy blow summary every 10 s (`combat: enemy blows in ...`;
  `blowlog` for a line each), `clipcheck`, `layoutcheck`, `scriptprofile`, converted files' opens by folder
  (`io: converted files by folder: cells ..., fp ...`), and the data's summary at startup (`data: creatures by how they
  move: ...`, `data: weapons: ...`). The converter's log ends with how many files each folder holds.
- **The report tool** reads #36's padded time stamps (it showed "-" for #36's logs) and all of #37's lines;
  `tools/test/report_check.py` checks it against real #36 lines and #37's formats; it fails on #36's report tool.
- **Interface preview on the PC** (`tools/test/uipreview.py`, UI_QUALITY.md): the title, its Load list, the delete
  question and the title's Options drawn at 960 x 544 with `layoutcheck` on, in CI. Its first catch: under Continue, a
  long place name ran under New game and Load game; menu choices' second line is now cut to the choice's width with "...".
- **The `terrain:` line after each crossing** no longer repeats every frame (#36 wrote "after crossing into ... 0.0 s"
  many times).

### Expected, not measured (estimates)

- The HUD's icons in place within about a second of the game showing after a load from the title or the menu (they were
  re-read from scratch, 2.5 to 5.8 s); the first start's first load unchanged when the title was left within ~3 s.
- No change to frame times or loading from the measurements (the blow summary is a few additions per blow; the data
  summary runs once).

### Benchmark: clean 30 and 40 fps runs (about 20 minutes)

1. Settings: Quality Very high (300 / 300 / 300), Motion as you have it, Frame rate limit 40 for the "40" runs, 30 for
   the "30" runs. **No testing files** in `ux0:data/vitawind/`.
2. **Restart the Vita fully before each run** (hold the power button, Restart), then start Vita-Wind.
3. Wait on the title screen for 20 s (the background file check finishes by then).
4. Continue (save_009). Once in, don't touch anything for 30 s (the land's timing).
5. Walk your usual Vivec route for about 3 minutes.
6. Quit with **Quit without saving**, so save_009 stays the same for every run.
7. Order: 40, 30, 40, 30, restarting before each; name the logs log37-40a, log37-30a, log37-40b, log37-30b.
8. **The cache test, right after log37-40b** (before log37-30b): quit, start Vita-Wind again *without* restarting the
   Vita, and do the same 40 run: log37-40-norestart. Then restart the Vita and do log37-30b. If opening files is slow
   for want of the card's cache, this run loads faster than log37-40b.

### To test (after the benchmark, any order)

1. **The water** (needs reconverting for the full effect): a kagouti or a nix-hound after you while you swim (it should
   give up, or back off if you had traded blows); a slaughterfish or a dreugh (it should come after you, and not back
   onto land); people with weapons out following you into deep water (they should swim, not run).
2. **The HUD after loading**: load from the title and from the menu; the weapon, spell and effect icons should appear
   with the rest. The log's `hud: first drawn ...` line says when.
3. **Deleting a save on the title**: Load game, Square on a save you don't need, Yes; and once No.
4. **Fights with `blowlog`** (one start): different enemies and weapons, on level ground and from a ledge above them.
5. **`clipcheck`** (one start): the Vivec bridge where the ordinator was, and netches.
6. **`layoutcheck`** (one start): open every screen and menu you can.
7. **`scriptprofile`** (one start): 3 minutes in Vivec.
8. **Build number**: the title's corner says "vita-wind  build 37"; the log's first line `Vita-Wind build 37`.

Compare (`--compare` with log36-40 and log36-30): `after loading: around you / in front / all in view s`, `converted
opens: cells ms each` and `fp (clothes, body) ms each` (the fast and slow pattern), `hud: ... first drawn ms`, `interface
theme kept at loads`, the frame times and slow frames.

## Build #36 (tested on the Vita)

Results (your logs, first load of save_009): around you 5.1 s and all in view 9.9 s in the fast pattern (#35: 12.3 and
19.4 s); some loads came in a slow pattern (10.5 and 16.2 s) in which *opening* files was much slower (clothes and body
parts 6.1 to 6.3 s against 0.65 s), the cause still under investigation (#37's measurements). Same-place reload: 8.2 s
with textures kept, 9.9 s without. offscreenposes off: posing 1.09 to 3.03 ms a frame.

Each change is its own commit, so each can be measured apart; each new behaviour has a switch-off file (see the table)
for a comparison run.

### Why full detail took 19.4 s in #35 (investigation)

**Confirmed, from the logs and the code:**
- No timer is involved. The 25 cells around you are read one at a time on one thread, and the last of them was in at
  19.4 s.
- Most files were read from the card in **1 KB pieces**. The C library's file buffer (newlib's) is sized from what the
  card says its block size is, and the Vita's SDK said nothing, so it fell back to 1 KB; every read then goes to the
  card a kilobyte at a time. The game's own card test has measured this in every log since #31: **1.96 MB/s through
  the C library against 10.4 MB/s** for the direct reads the archives use. Cells, people, clothes, loose files, icons,
  sounds, the world map and the interface's font all went through it. (The SDK has since fixed this upstream with 64 KB;
  our CI's SDK evidently doesn't have the fix yet. Its own table on the Vita: 1 KB 2.6 MB/s, 16 KB 9.9, 64 KB 11.1.)
- The first cell is read at 0.85 s but appears only at 3.9 s, when the loading screen ends. The second is read while
  the icons (9.5 MB), the sounds and the world map's picture (513 KB taking 4.6 s) are read too, at 0.37 MB/s. The rest
  came at 0.35-0.9 s each.
- The 8 cells next to yours were always read in the same order (north, east, south, west, then the corners), whichever
  way you faced; the ring beyond by distance and the walking direction.

**Suspected:** some runs land in a "slow pattern" where everything just after the load is 2-3 times slower (a clothes
file 5.1 s to open against 0.27 s). Why is not known; the background file check had finished long before, and the
startup card test doesn't predict it.

### Changes

- **Files read in 64 KB pieces** (`platform/vita/stdio.cpp`): every file opened for reading gets a 64 KB buffer, so
  the card is asked for 64 KB at a time. Readers that set their own buffer keep it. Switch off: `smallreads`.
- **Nearest and in front first** (`mwworld/scene.cpp`): the cells around you are read in the order of how near they
  are and how much they are in front of you, then the ring beyond the same way. Switch off: `fixedcellorder`.
- **The land measured three ways** (a new `terrain:` line after each load, door and crossing): *around you* (the 9
  cells), *in front* (cells within 60 degrees of where you face) and *all in view*, with the kind of load (the first of
  the game, a reload in the same place, a load elsewhere, a door). `io: loose files by folder` says where loose-file
  opening time goes.
- **Pictures kept for a reload** (`mwrender/objects.cpp`): a picture no cell holds any more is kept, up to 32 MB in
  all, while at least 40 MB of graphics memory stays free (oldest let go first, and at once when memory is short), and
  taken back without a card read when a cell asks for it again. The `textures kept:` line counts it. Switch off:
  `nokeeptextures`.
- **offscreenposes is normal play.** What #35's test file did is now how the game runs, whatever the People's movement
  setting (the PC check runs at each of its posing rates). Its safety counts stay in the log for the next builds.
  Switch off: `nooffscreenposes`.
- **Creatures and the water** (`mwmechanics/canfight.hpp`): as in OpenMW, a creature that can only fly (a cliff racer)
  or only walk (a guar, a kagouti) can't fight you while you swim, and one that can only walk can't fight you while you
  walk on the water; one in reach and in sight still can. It gives up then, or backs off if one of you has swung at the
  other. Creatures that can swim (a mudcrab, a dreugh, a slaughterfish) and those on two legs (daedra, undead) follow as
  before. The slaughterfish's own rule is unchanged (it also bites a player in reach and in sight who isn't wading:
  this engine's since #27; OpenMW's lets it bite only a wading one). Before, only creatures that can only swim were held
  back, and a cliff racer dived after you. The log says `combat: X gives up: it can't fight the player there` or
  `combat: X flees (it can't fight the player there)`.
- **Picture settings:** Keep it smooth removed (the view never closes in by itself; Frame rate limit alone holds the
  speed); View distance up to 400% and the master: Small things and People follow it in proportion and can still be set
  apart; Small things no longer multiplied by View behind the scenes. Your settings are converted once, the picture the
  same (300/300/300 becomes 300/310/300). See VITA.md, Picture.
- **Extras:** the build number on the title screen, in the game menu and in the log's first line (with the commit). The
  log's stamps count from the game's start: they were the console's own clock wrapped at 100,000,000 ms, which a Vita
  left on for 28 hours passed mid-session (98,032,845 then 1,425,537: it seemed to restart). The big-memory notes now
  go through the log's own writer: they wrote straight to the file from any thread and cut into other lines (a line's
  start lost, or a line twice).
- **Vivec's slow first frame (investigation):** the two slow scripts each read another cell's objects from the card on
  their first run (`vivec__jeanne__trader`, 117 objects, 302-339 ms, and `old_mournhold__bazaar_sewers`, 199 objects,
  294-337 ms; setting them out took only 14-15 ms of it). Those reads go through the C library, so 64 KB pieces should
  shorten them (estimate). `world: read X objects` now says the card's part and the text's, and `, for a script`; the
  report adds `cells read for a script`. The sky's first drawing (0.49 s) is not looked into yet.

### Expected, not measured (estimates)

- Cells, people and clothes reading faster from the card; how much depends on how much of their time was the reading
  (against opening the files and setting them out), so full detail sooner by an unknown share.
- Same-place reloads reading few pictures again (#35's long session: ~900 pictures, 18 MB, ~5 s of card time).
- The update about 2 ms a frame cheaper at 40 with offscreenposes (as #35's run).
- Picture settings: the same picture and speed as #35 at Very high.

### To test

Settings for every timed run (#36): Quality **Very high** (View 300%, Small things 310%, People 300%, Smoothest), Far
detail off. The Picture page should show 300 / 310 / 300 after the first start. (From #37: 300 / 300 / 300.)

1. **Ordinary runs (no testing files):** the ring route from save_009 once at Frame rate limit **40** and once at
   **30**. Before each, start the game fresh and load save_009 (*the first load of the game*); after standing still,
   load save_009 again from the menu (*a reload in the same place*); then load a save made somewhere else (*a load
   elsewhere*), then go back to save_009 and do the route. The `terrain:` lines time all three.
2. **Comparison runs**, one file at a time, at 40, from the same save, after the ordinary runs (create the file before
   starting the game, delete it right after the run): `smallreads` (a fresh start and the first load is enough),
   `fixedcellorder` (a fresh load and a walk), `nokeeptextures` (a reload in the same place and a load elsewhere),
   `nooffscreenposes` (the route).
3. **offscreenposes in normal play:** longer play outside the route, fights, crowds (Vivec, Balmora's market), turning
   quickly, round corners, creatures over hills, and each People's movement setting once (Light, Smooth, Smoothest).
   Watch for anyone missing, popping in late or posed wrongly. The log's `offscreenposes:` "wrongly" counts should stay 0.
4. **Creatures and the water:** swim with a cliff racer, a guar or a kagouti after you (they should give up, or back
   off if you had traded blows); with a mudcrab, a slaughterfish or a dreugh (they should still come); with a daedra or
   a skeleton (they should still come).
5. **Settings:** move View distance and see Small things and People move with it, then back; set Small things on its
   own; check the presets.
6. **Build number:** the title screen and the game menu say build 36; the log's first line says `Vita-Wind build 36`.

Compare (`--compare` with #35's 40 run): `after loading: around you s`, `in front s`, `all in view s` (#35's "full
detail" was 19.4 s for all in view; around you 12.3 s), `card: read in pieces of`, the loads' kinds, `textures kept:
taken again without a read`, `cells read for a script`, the posing and update ms, and the slow frames. **Note:** #35's
runs used offscreenposes only in the one test run, and "60, view adapts" no longer exists, so compare #36's 40 run with
#35's offscreenposes run for the frame times, and with #35's ordinary 40 run for the loading.

## Build #35 (tested on the Vita)

Tested: the ring route from save_009, once at 40 and once at 60 (one each this time, not two), once at 40 with
`offscreenposes` and once with `mapcheck`; and a long session in Vivec in normal play.

**Results, confirmed (from the logs):**
- **The corner map's pause is gone.** Its first drawing took 9-13 ms, down from 570-590 ms. `mapcheck` compared 95
  places with the way before #35: 0 different.
- **`offscreenposes`, at 40, against the ordinary run at 40:** posing 2.62 to 0.78 ms a frame; the whole world update
  12.43 to 10.33 ms; seconds under 30 frames a second 8 to 4; late frames 544 to 313. Its safety counts were all 0
  (nobody drawn on an old pose, nobody left out wrongly), and no problem was seen in play. One run each, so the frame
  counts are an indication.
- **Full detail after the load came at 19.4 s in every run**, the nine cells around you at 12.3 s. #36's investigation
  found why (see #36).
- In the long session: reloading in the same place read about 900 pictures (18 MB, about 5 s of card time) that had
  been in memory a moment before; the first frame after the load in Vivec took 1.2 s (two scripts 0.64 s, the sky's
  first drawing 0.49 s).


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
