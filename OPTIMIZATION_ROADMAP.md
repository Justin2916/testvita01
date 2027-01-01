# Optimisation roadmap

Ranked by expected benefit for the risk and work. The reasoning behind each item is in PERFORMANCE_AUDIT.md (section in
brackets). Status: **done** (in a build), **this pass** (written, waiting for a build), **next**, **proposed** (major
change: needs a go-ahead first), **measure** (needs Vita data before anything is changed).

| # | Item | Benefit | Work | Risk | Status |
|---|---|---|---|---|---|
| 1 | Decode cell, actor and scenery geometry in cached memory, copy to GPU memory once (3.1) | large: cells arrive sooner; less hitching after travel | small | low | done (#27) |
| 2 | Save writer off the streaming core (3.2) | medium: arrival streaming | tiny | low | done (#26) |
| 3 | Spike logging: AI per person, distant reads, cell load split (3.11, 3.3) | finds the next targets | small | none | done (#25, #26) |
| 4 | Explain and fix the 50–100 ms AI spikes after arrival (3.11) | medium: removes visible hitches | ? | low | measure (#26 log) |
| 5 | Draw alpha-tested batches after the opaque ones (3.10) | GPU and battery | small | low | measure, then next |
| 6 | NEON kernels for culling and matrix products (3.6) | 1–3 ms a frame | medium | low | next |
| 7 | Link-time optimisation (3.7) | a few % CPU | tiny | low (slower CI) | next |
| 8 | Static per-cell uniform blocks (3.4 c) | 1–2 ms a frame | medium | medium | next |
| 9 | Menu text caching and 2D batching (3.8) | 1–5 ms in menus | medium | low | next |
| 10 | Merge loaded cells' statics by texture at conversion (3.4 a) | fewer draws: 1–3 ms a frame | small | low (needs reconvert) | done (#27): outdoor merge chunks 2048 → 4096, small-texture threshold 400 → 1000 triangles |
| 11 | Precomputed draw records per batch (3.4 b) | 2–3 ms a frame | large | medium | first part done (#27): the per-draw state the layer rebuilt is cached (see below); the flat draw list is the next step |
| 12 | Command lists recorded on core 1 (deferred contexts) and a pipelined frame (3.5) | 5–7 ms a frame before #27's draw work; to be measured again | large | high | after the #27 log (see below) |
| 13 | Cell geometry in CDRAM (3.10) | GPU vertex fetch | small | medium (CDRAM budget) | measure |
| 14 | Pathfinding on core 1 (3.11) | 1–2 ms in towns | medium | medium | next |
| 15 | Sound upkeep breakdown and cut (3.12) | up to 1.8 ms | small | low | measure |
| 16 | Parameter buffer and partial render check (3.10) | GPU | tiny | low | measure |

## The order

1. **This pass:** item 1. Then read the #26 / #27 logs for items 4, 15 and 16: what the new log lines say.
2. **Low risk, measurable:** 6, 7, 5 and 9, each judged against the log's per-part timings.
3. **Medium:** 8 and 14.
4. **Major (each to be agreed first):** 10, then 11 and 12. Item 12 is the largest gain and the largest risk. It only makes
   sense after 11, because recording on another core needs the draw state to be data rather than globals.

## Build #27: what went in

- **Item 1:** geometry decoded in cached memory.
- **Item 10:** the converter merges outdoor objects in quarter-cell chunks on the Vita, so a texture is at most 4 batches
  a cell rather than 16, and a texture under 1000 triangles in a cell is one batch. Terrain keeps its 2048 chunks and
  Mournhold's sky interiors keep theirs. This needs a reconversion.
- **Item 11, first part:** in the graphics layer (legacygpu.cpp) each draw:
  - no longer looks up its vertex program in a map when it's the same as the last;
  - reuses the last texture sampler when the texture, wrap and filter are the same, saving four GXM calls per unit;
  - no longer resends the fragment program and its colours when a batch's combiner state comes out the same as the
    last draw's (each batch rebuilt it from scratch, so every draw resent it).
  In the renderer (setBatchState), a batch that differs from the last only in its texture binds the texture and
  nothing else.
- **Converter:**
  - copies Morrowind's own files while the world converts;
  - starts the biggest cells first, so the end of the world step doesn't wait on one slow town;
  - the window fits the screen: the choices scroll, and the state and buttons stay at the bottom.

**Item 12, why it waits for the #27 log:** recording on core 1 needs two things. First, the graphics layer's state
(about 40 globals) must become per-context. Second, the world must stay unchanged while core 1 reads it, which means
either a flat draw list built on core 0 or a frame of delay with double-buffered transforms. Neither can be tested here
on a Vita, and a mistake freezes the GPU. #27 cuts the per-draw cost and the draw count. If the log still shows more
than about 4 ms of submission in Vivec, item 12 is next, starting with the flat draw list (item 11's second part).

## Testing without a Vita here

The PC build (`tools/test/native/build.py`) compiles everything but the Vita-only files, and its scripted cases need
converted data. Every change is compile-checked here. Its effect is measured from the console's log after a CI build,
compared with the baseline in PERFORMANCE_BENCHMARKS.md.

---

## After #28: the five highest-value improvements (ranked by impact)

From PERFORMANCE_AUDIT.md Part 2 and BUILD_PERFORMANCE_HISTORY.md. The expected gains are **Unverified** estimates
until a log shows them. Nothing here is started; each is to be agreed first.

### 1. Card reads: find the cause, then read each cell's textures in one pass

- **What limits it now (Confirmed):** textures arrive at 0.3–1.8 MB/s against ~11.8 MB/s the card can do. Raven Rock's
  first cell took 22 s, 19 of them reading 6.5 MB of textures. Background cells take 1.6–6 s. The same card waits show
  up as 67–455 ms hitches when the main thread reads anything while streaming runs.
- **What I'd change, in order:**
  - (a) The card instrumentation (audit section 9, items 1–3). It decides between the fixes below. Lightweight.
  - (b) Archive reads by `sceIoPread`: a positional read on its own file handle, with no shared seek state and no lock,
    and nothing buffered in between. A cell's texture requests sorted by archive and offset, so the card reads forward.
    The main thread's remaining card reads (distant big objects, creature libraries while a cell joins) handed to the
    stream thread.
  - (c) Only if (a) shows that seeks dominate: the converter writes each region's textures into a pack in the order a
    cell asks for them (Morrowind's own DDS bytes, unchanged), so a cell's textures are one sequential read. This
    needs a reconversion and more space on the card.
- **Why it's better:** it removes waiting rather than making the waiting faster. Today the reads are slower than the
  card by 7–35 times.
- **Expected:** cell arrival from 8–22 s to 1–3 s; background streams from 1–6 s to under 1 s; the distant and AI
  hitches gone, since the main thread stops reading the card.
- **Complexity:** (a) and (b) small, (c) medium. **Risk:** low. Reads either return the same bytes or the read fails,
  as now.
- **How to verify:** the new split lines, the `cell: … read in` and `world: streamed … in` times, and travel times on
  the benchmark route.

### 2. Keep what was loaded, and fetch what's about to be needed

- **What limits it now (Code-verified):** a texture is freed the moment no loaded cell uses it, and a cell's geometry
  the moment it leaves. Going indoors and back out, or doubling back, reads everything again from the card, while
  65–120 MB of linear memory stands free (Confirmed).
- **What I'd change:**
  - A texture cache that keeps unused textures up to a budget (24–32 MB to start) and lets the oldest go first, or all
    of them when memory runs low (the existing memory-low hook).
  - The outdoor 3 × 3 kept, geometry and textures, through a visit indoors when memory allows.
  - Prefetching file bytes on core 1 for what's likely next: the outdoor cells behind the exit door while indoors, and
    the cells in the direction of movement and of the camera outdoors. Plain memory only, no graphics state.
- **Why it's better:** it removes repeated work instead of speeding it up.
- **Expected:** coming back outside right after going in: near-instant instead of seconds. Turning toward a direction
  that's still loading: its bytes already in memory.
- **Complexity:** medium. **Risk:** memory. It's bounded by a budget and gives way to the memory-low hook. To be watched
  through the `cellmem:` and linear-free lines.
- **Depends on 1:** prefetching only pays once reads are efficient. The cache pays without it.
- **How to verify:** a new "texture cache: N kept, N reused, N KB" line, and the time from an exit door to the cells
  being whole.

### 3. Cells drawn before their textures are in, and a steady view distance

- **What limits it now (Code-verified):** a cell is drawn only once every texture it uses has been read, so its ground
  waits on its last texture. At aim 60 the view distance swings between 60% and its maximum as the frame cost changes
  (Confirmed: 23 jumps of 20 points or more), which is the likely pop-in when turning.
- **What I'd change:**
  - Join a cell's geometry as soon as it's decoded, with each texture standing in as a flat colour (its average,
    computed by the converter into a small table) until the real one arrives. Terrain textures first, then buildings,
    then the rest.
  - Keep distant land and the horizon fixed whatever the frame cost (0.8 ms a frame), and let the controller trim only
    object detail and the scenery rings, in slower steps.
- **Why it's better:** the ground and the buildings are there within the decode time, and the horizon stops moving with
  the frame cost.
- **Expected:** a newly needed cell's ground in about 0.3 s instead of 1–19 s. No horizon pop when turning. Visible
  flat colours for a moment while textures arrive.
- **Complexity:** medium (a texture slot a batch points at, filled in later; the renderer already binds by pointer).
  **Risk:** low–medium, mostly visual.
- **Pairs with 2:** the cache's entries are those slots.
- **Your decision needed:** at aim 60, should a steady full view count for more than holding 60 fps? (Alternatively, an
  aim of 40 with the full view.)

### 4. The main thread's frame: HUD, saves, first-use shaders

- **What limits it now (Confirmed):**
  - The HUD averages 3.6 ms a frame, and 9 ms in the 187 seconds it drew ~900 pieces.
  - Menu, rest and timed saves freeze for 1.7 s.
  - New shaders compile on the main thread (~300 ms each).
- **What I'd change:**
  - Draws by HUD part logged, then the heavy part batched: quads that share a texture in one draw, laid-out text kept
    between frames. The minimap is the suspect.
  - Every save but the one on quit handed to the writer thread, as the door autosave already is.
  - Every known combiner shader compiled during the first loading screen.
- **Expected:** HUD 3.6 → ~1.5 ms on average, and 9 → ~1.5 ms in the heavy seconds. The save freeze from 1.7 s to
  ~0.3 s. No 1–2 s arrival frames from shaders.
- **Complexity:** small–medium. **Risk:** low. A save written later is still atomic: the .tmp and rename are unchanged.
- **How to verify:** `profile draw: hud`, `slow frame` causes, and the "save: … written … on the writer thread" lines.

### 5. Core 1 as a producer: immutable work packets, core 0 consumes

- **What limits it now (Suspected):** core 0 does about 20 ms of work a frame. Core 1 runs only stream jobs, and is
  probably idle or waiting on the card much of the time. **Missing:** thread busy time.
- **What I'd change:** after measuring thread busy time, move work that reads only immutable data and returns plain
  results through a queue core 0 drains once a frame:
  - distant cell builds and the horizon table;
  - path searches (the answer used a frame later);
  - CPU skinning of the meshes still skinned on the CPU (double-buffered);
  - shader compiles.
  No graphics state from core 1: it writes plain memory behind a frame fence, and core 0 makes every GXM call.
- **Expected:** 1–3 ms a frame off core 0 in towns, and no 140–250 ms distant-build frames. To be measured. Some
  candidates may prove too small to justify the queue.
- **Complexity:** medium for each candidate. **Risk:** races. Avoided by giving each packet the data it needs and no
  shared mutable state. A result arriving a frame late is acceptable for all four.
- **How to verify:** thread busy lines, `profile per frame` AI and draw parts, and `distant:` lines.

### What goes together

- 1 before 2's prefetching. 2 and 3 share the texture slots.
- 4 and the instrumentation (audit section 9) don't depend on anything, and suit the next build along with 1(a) and
  1(b).
- 5 needs the thread busy measurement first.

### Smaller items noted

- **Startup, ~50 s:**
  - game.json written by the converter in a form read without parsing (18 s → a few s);
  - the converted-file count cached against the data's stamp (7.4 s);
  - the Data Files index cached likewise (4.8 s).
- **Creature culling boxes sized by the creature's own bounds:** the cliff racer report. A bug fix, small.
- **Culling reuse:** the visible lists kept while the camera and the cells stand still (0.9 ms a frame).
- **Converter:**
  - serial steps of 185 s could run beside the world step where they don't depend on it (effects, map, distant land);
  - packing at zlib level 6;
  - files left unpacked when unchanged since the last conversion.

---

## Build #29: what went in (agreed after the #28 investigation)

Each part is a commit of its own (BUILD_PERFORMANCE_HISTORY.md lists them with the log lines that measure them).

- **1(a) Card instrumentation: done.** Every read split into queue, seek, read and open, with overlap. By cell, by thread,
  inside AI turns and distant builds. Threads' busy time.
- **1(b) The read path: chosen by measurement, per session.** At startup the card is measured both ways, stdio (seek and
  read under the archive's lock) and `sceIoPread` (positional, no lock). `sceIoPread` is used only where it was clearly
  faster. Sorting a cell's reads by offset and per-region texture packs (1(c)) wait for #29's split: if seeks dominate,
  they are next; if the queue dominates, `sceIoPread` alone should show it.
- **4, HUD: measured only.** The pieces are already batched by texture (a correction to the plan above). The fix follows
  once a log names the part.
- **4, saves: done for New save.** The autosaves were already on the writer. The save on quit stays synchronous.
- **4, shaders: done.** States are made ready at startup from those met before.
- **The cliff racer: fixed.** Cull boxes are sized by the pose.
- **3, the view distance: the user's choice.** Display > Frame rate: "40, full view" (paced, the view fixed) or
  "60, view adapts" (as before). Cells drawn before their textures (the rest of 3) and item 2 are not in #29.
- **5, the second core: not started**, as agreed. #29's `threads busy:` lines are the measurement it needs.

**Next, from #29's log:** which of seek, queue and read dominates cell reading; the HUD part; core 1's idle share. Then
the choice between 1(c), 2 and 5.

## Build #30: what went in, and what waits

**In:**
- The distant big objects kept in memory (read once in the background).
- The Data Files list kept between starts (checked in the background every start).
- The measurement fixes listed in BUILD_PERFORMANCE_HISTORY.md's #30 entry.

**Waiting for #30's logs:**
- **A kept-textures cache:** decided by the `textures: ... read again` counts, sized from the heap and linear memory the
  logs show free, not a fixed number.
- **The second core:** SECOND_CORE_PLAN.md, a design and synchronization plan for review. It is decided by `ai parts` and
  a proposed physical-idle probe.
- **The quit save's 1.6 s** (put together 274 ms, packed 926, card 413). The new `zlib N of it` says which half of
  "packed" to work on. Options, none of them changing what is written or how (to a .tmp, renamed over the last good
  save):
  - zlib on core 2 fed by the main thread's printing, in a bounded pipeline: the same bytes, the two halves overlapped.
  - A direct writer for the biggest sections in place of cJSON's printing.
  - More sections kept as text between saves when unchanged, as the journal and the talk already are.
