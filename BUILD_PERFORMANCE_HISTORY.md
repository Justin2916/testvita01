# Build performance history

One entry a tested build, newest first, from the console's own log. Numbers come from
`tools/perf/vita_log_report.py <log>`, which takes the same measurements from every log. A measurement the log doesn't
contain is marked **missing**, never estimated.

**How to read the comparisons:** builds were tested in different places, at different frame-rate settings and different
view distances. A difference between two builds is only called an improvement where it holds with those matched (see
"matched" rows), or where it is too large for the setting to explain.

Labels: **Confirmed** (shown by a Vita log), **Code-verified** (read in the source, not measured), **Suspected**,
**Unverified** (a proposal whose effect isn't known yet).

---

## #29: measurement, card reads, saves, shaders, cliff racers, paced 40 fps (waiting for a log)

Each change is its own commit and can be measured apart. No reconversion needed. Nothing below is measured yet.

| Commit | Change | Measured by | What would show it worked |
|---|---|---|---|
| aef2c4c | This history, the audit's Part 2, the ranked plan, `tools/perf/vita_log_report.py` | — | — |
| 13081bd | **Card reads timed apart** (queue for the archive's lock, seek, read, open, overlap with another thread's read), per cell, per thread every 10 s, inside slow AI turns and distant builds; **threads' busy time**; **the card measured at startup** (stdio against `sceIoPread`, spread and in a run), the faster way chosen for the session | `cell: X card ...`, `io: <thread> ...`, `threads busy:`, `vfs: card measured ...`, `vfs: archives read by ...` | The split says where cell reading's time goes. If `sceIoPread` was chosen: cells' MB/s up, the queue share near zero |
| 8d9c2ad | **HUD timed by part** (nine parts), its pieces, the minimap's markers; a frame whose pieces jump logs its parts | `hud parts a frame:`, `hud: N pieces this frame` | Names the part behind the ~9 ms seconds. No fix yet |
| bf5cff7, 02a81c1 | **New save on the Saves screen written by the writer thread**; the writer never replaces or drops a player's save; a New save's number stays taken while it is written | `save: ... queued for the writer thread`, then `written ... on the writer thread` | No "draw hud ~1700 ms" slow frame after a New save |
| 077a76d | **Combiner shaders made ready at startup** from the states this console has met before | `gxm: N of M known combiner states made ready at the start in X ms`, `gxm: a combiner state first met in play ..., ready in X ms` | From the second start on, few or no states first met in play; startup longer by the first line's ms |
| c0db770, f11af05 | **Creatures culled by a box as big as their pose** (the farthest bone, scaled, plus 60 units, at most 2048) | Visual: cliff racers up close | No vanishing. Possible cost: a few more creatures drawn at the view's edge (`profile draw` actors ms) |
| 6cae272 | **Display > Frame rate: "60, view adapts" or "40, full view"**; capped frames paced on the screen's refreshes, the game's clock stepping with them | `display: ... (capped 40) ...; held 1 refresh a, 2 b, 3 c, 4+ d, late e, clock reset f` | At 40: about half held 1 refresh and half 2, few at 3+, few late, `view distance` steady at the setting |

**The 40 fps pacing, modelled (Unverified: a simulation, not the Vita):**
`tools/perf/pace_sim.py`. With frames taking 15–23 ms, what a frame shows was at most 1.6 ms off
when it is seen, against 4.9 ms the way #28 paces. With 3% of frames at 40 ms it was 7.5 ms against 28 ms.

**Regressions to watch for:**
- Startup longer by the card measurement (about 1–2 s) and the shaders made ready (the log gives both).
- If `sceIoPread` is chosen and proves slower in play than the probe suggested: the `io:` lines will show it. The probe
  can be overridden in a later build.
- Creatures drawn a little more often near the view's edge.
- A New save shows in the list and says "Game saved." about 2 s later than before, once it is on the card.

---

## #28: fewer, cheaper draws; geometry decoded in cached memory (with #27); converter window

- **Log:** 03f33ef4 (1029 s of play). **Converter log:** 22cade10.
- **Settings:** frame rate uncapped / aim 60 (the user). Reconverted data (outdoor merge chunks 4096).
- **Route:** start in Raven Rock, Factor's Estate. Travel to Raven Rock outdoors (first visit), then Vivec (High Fane,
  Temple, Foreign Quarter), Balmora, Moonmoth Legion Fort, Balmora. Console used at Moonmoth (typing waits excluded).
- **Changes in:**
  - #27: decoding in cached memory;
  - #28: 4096 merge chunks, per-draw state caching, the texture-only fast path, the converter window, copying during
    conversion.

| Measurement | #25 (8ca71548) | #28 (03f33ef4) | Verdict |
|---|---|---|---|
| Frame rate, mean / median (play seconds) | 29.7 / 30.0 | 46.7 / 46.0 | Not comparable: #25 ran at a 30 cap, #28 uncapped |
| Seconds under 30 fps | 277 of 794 (35%) | 64 of 1029 (6%) | Better, partly the setting |
| Update (game logic), ms a frame | 11.78 | 9.94 | Better (AI 3.76 → 2.99, sound 1.81 → 1.32); places differ |
| Draw parts, sum, ms a frame | 13.7 | 9.8 | Better |
| Opaque draw, ms | 4.29 | 1.40 | **Confirmed** better |
| Draws a frame, outdoors | 819 (max 1349) | 396 (max 1045) | **Confirmed** better |
| matched, view 60–80%: draws / opaque ms / µs a draw | 920 / 5.66 / 6.15 | 415 / 1.60 / 3.87 | **Confirmed**: −55% draws, −37% cost a draw |
| matched, view 280–320%: draws / opaque ms / µs a draw | 734 / 4.52 / 6.16 | 382 / 1.51 / 3.95 | **Confirmed**, same picture |
| Cull, ms | 1.42 | 0.88 | Better (fewer batches) |
| HUD, ms (p95) | 2.39 (8.53) | 3.63 (9.14) | **Worse**: now the largest draw part (see below) |
| GPU wait, ms | 0.23 | 0.32 | Still CPU-bound |
| View distance at its 60% floor | 110 of 802 s | 610 of 1039 s | **Changed by the 60 fps aim**, see below |
| Cell read, mean ms (median, p95) | 732 (622, 1531) | 879 (447, 2138) | Mixed: see below |
| … "the rest of the .cel" | 541 | 283 | **Confirmed** better (#27); not the hoped-for <100 |
| … pictures read | 113 ms for 206 KB | 433 ms for 448 KB | Not comparable (Solstheim, first visits) |
| … people | 66 | 139 | Not comparable (more people per cell here) |
| Saves | 7.9 s on the writer thread | 1.7–2.0 s | Better (#26); main-thread saves still freeze |
| Linear memory free, min | 40 MB | 65 MB | Better |
| Heap used, max | 84 MB | 103 MB | Up 19 MB (longer session, more places) |

**Observed improvements (Confirmed):**
- Draw submission: −55% draws and −37% CPU per draw at matched view distance; opaque −72%.
- Cell decoding ("the rest of the .cel") −48%.
- Saves −75% when written by the writer thread.

**Observed problems, with their evidence:**

1. **Reading from the card is the loading bottleneck (Confirmed).** Arriving in Raven Rock took 35.8 s:
   - ext_m24_19: pictures 111 (6535 KB) read in 18935 ms. That is 0.34 MB/s; the card manages about 11.8 MB/s (vitasdk
     newlib's own measurement).
   - The first interior read 2387 KB of pictures in 7793 ms at startup, with nothing else streaming. That is about
     90 ms a texture.
   - Background streams took 1.6–6.1 s a cell (p95 3.3 s).
   - The cause is not known yet (Suspected): seeks deep into the 300 MB+ archives, contention with other threads, or the
     stdio path. The log can't tell them apart: instrumentation is proposed.
2. **The HUD costs ~9 ms a frame when it draws ~900 pieces (Confirmed).** 187 play seconds had 900–950 UI draws at a
   mean 9.0 ms; at 100–500 UI draws it is 0.9–1.5 ms. The jump happened in Balmora with no menu open and no logged
   event (116 → 904 draws between two seconds), then held for three minutes standing still. **Missing:** which HUD
   element.
   - *Correction (code-verified, during #29):* "ui draws" counts pieces (each glyph, rectangle and picture), not GPU
     draws. The 2D layer already sends pieces that share a texture in one draw. The cost is CPU time in some HUD part,
     about 9 µs a piece, so "batch the HUD's draws" was the wrong fix. #29 measures the parts first.
3. **At aim 60 the view distance is pinned at its floor (Confirmed, code-verified).** The controller shrinks the view
   while a frame takes over 19 ms and grows it only under 13.5 ms of work. With ~20 ms of CPU work a frame it sat at 60%
   for 59% of play, and moved 23 times by 20 points or more in a second. That is visible pop-in. Under #25's 30 cap the
   view mostly stayed at 300%.
4. **Main-thread saves still freeze 1.7 s (Confirmed, code-verified).** The frozen saves assemble (0.3 s), pack (0.9 s)
   and write (0.4 s) on the main thread: "draw hud 1685 ms" right after "Game saved".
   - *Correction (Confirmed, from the log, during #29):* the autosaves (door, rest, travel, timed, the menu's) already go
     to the writer thread. The two frozen saves were a New save from the Saves screen (save_007, Moonmoth Legion Fort)
     and the save on quit (the line before "exit").
5. **Shaders compile on first use (Confirmed).** Arrival in Raven Rock compiled 3 pixel shaders, about 300 ms each, in
   one 1747 ms frame. They are kept on the card after that, so it happens once an install per new shader.
6. **AI spike after a cell streams in (Confirmed, cause Suspected).** "Afer Flaccus_guard took 455.8 ms (ai 0, package
   -1)" in Raven Rock, 0.5 s after ext_m23_19 arrived. Suspected: a first-time file read (an animation or library) on the
   main thread while the card is busy. **Missing:** card time inside the AI turn.
7. **Distant land builds hitch (Confirmed).** 8 builds took a mean 139 ms (max 251 ms) on the main thread, each with one
   card read. A read of 1 KB took 67 ms while the streaming thread was reading.
8. **Startup takes about 50 s (Confirmed):**
   - Data Files indexed in 4.8 s.
   - 19764 converted files counted in 7.4 s.
   - game.json read in 18.0 s.
9. **A cliff racer vanishes up close (user report; cause code-verified, not measured).** Creatures are culled with one
   fixed box, 160 × 160 units around their placement, whatever their size. A cliff racer's wings and flying body reach
   outside it, so up close the box can leave the view while the creature is still on screen.

**Converter (22cade10, macOS arm64, 6 cores, 4 used):**
- 6 min 58 s in all. The world took 893 process-seconds.
- The serial steps took 185 s: characters 15, conversations 21, effects 47, map 27, packing 30, finishing 9.
- Copying took 0 s (it now runs during the world).
- Packing ran 3.3× the reference Mac's time, against 1.4× for the rest. Suspected: zlib level 7 on fewer processes.

**Outstanding questions and measurements:**
- Card read time per file, split into lock wait, seek and read, by archive versus loose.
- Which HUD element draws ~900 pieces.
- Per-core busy time: how idle is core 1 between stream jobs?
- Card time inside AI turns and distant builds.
- A fixed benchmark route for every build, so that builds compare like for like (proposed in OPTIMIZATION_ROADMAP.md).

---

## #25: baseline (log 8ca71548)

- **Settings:** 30 fps cap. **Route:** Vivec cantons and travel (see PERFORMANCE_BENCHMARKS.md).
- **Measurements:**
  - Update 11.78 ms (AI 3.76, scripts 2.19, sound 1.81).
  - Draw 13.7 ms (opaque 4.29, HUD 2.39, blend 1.99, cull 1.42, distant 1.22).
  - 819 draws, 311k triangles.
  - 29.7 fps mean, 35% of seconds under 30.
  - GPU wait 0.23 ms.
  - Cell read 732 ms: the rest of the .cel 541.
  - Saves 7.9 s on the streaming core.
  - Linear free min 40 MB, heap max 84 MB.
- **Identified then:** decoding in uncached GPU memory (fixed in #27); the per-draw cost (#28); the save writer on the
  streaming core (#26).

## Earlier logs (trend only)

These came from earlier builds whose numbers can't be tied to a build or a place. The logs before 8ca71548 lack the cell
read split. Their per-frame update shows 3–5 ms, against 10–12 since, which suggests lighter places or different
instrumentation. Draws were 330–450 a frame in four of them and about 815 in bcbb953a. They are listed so that a trend
isn't read into them.

| Log | Date | fps mean | draws a frame (outdoors) | triangles |
|---|---|---|---|---|
| 94037ac5 | 12-21 | 58.6 | 398 | 133k |
| 779bad29 | 12-21 | 58.9 | 332 | 87k |
| cf059800 | 12-21 | 55.0 | 444 | 128k |
| da70f31e | 12-21 | 55.4 | 447 | 89k |
| bcbb953a | 12-22 | 50.2 | 815 | 305k |
