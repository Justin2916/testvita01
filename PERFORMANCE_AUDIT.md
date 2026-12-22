# Vita-Wind performance audit

What the engine spends the Vita's time and memory on, what is known to be wasteful, what is suspected, and what needs
measuring on a console. Numbers come from the game's own log (`ux0:data/vitawind/log.txt`); the baseline is in
PERFORMANCE_BENCHMARKS.md, the plan in OPTIMIZATION_ROADMAP.md.

Each finding is marked:

- **Known**: seen in the code or proven by the log.
- **Suspected**: likely from the code, not yet measured.
- **Needs profiling**: can only be settled on a Vita (Razor, or the engine's own timers added for it).

## 1. The architecture as it runs on the Vita

Vita-Wind is not OpenMW and doesn't use vitaGL. It is a standalone engine (derived from MW3DS) that runs Morrowind from
data converted on a PC (`tools/vita/convert.py`, `tools/converter`) plus Morrowind's own archives read at run time.

| Part | Where | Notes |
|---|---|---|
| Game loop, AI, scripts, physics, sound positions, culling, draw building | core 0 (main thread) | `engine.cpp`, `mwbase/session.cpp` |
| Cell streaming (read, decode, build), NPC dressing, people, distant pictures, sky pictures, map pictures | core 1 (`CORE_STREAM`) | one thread per job (`mwworld/scene.cpp`) |
| Audio mixing (high priority), sound file loading, icon decoding, save writing | core 2 (`CORE_AUDIO`) | `platform/vita/audioout.cpp`, `mwsound`, `mwstate` |
| Drawing | GXM, directly | a citro3d-shaped layer (`platform/vita/legacygpu.cpp`) turns the 3DS renderer's calls into GXM; `platform/vita/gxm.cpp` owns the context, shaders and surfaces |
| GPU memory | main memory `USER_RW_UNCACHE` and CDRAM | `platform/vita/gpumem.cpp`; both are uncached for the CPU |
| Textures | DXT kept compressed, swizzled by the transfer engine | `gxm.cpp textureCreate` |
| Shaders | Cg, compiled once on the console (libshacccg) or shipped in the VPK | pixel shaders are generated from the 3DS's texture combiner state (`platform/combinershader.hpp`) |
| World geometry | converted per cell to `.cel` (batches of quantized, delta-coded vertices), collision, actors `.act`, distant land `distant.bin` | |

Clocks are already the highest an app can set: CPU 444 MHz, bus 222, GPU 222, crossbar 166 (`platform/vita/boot.cpp`).

## 2. Where the time goes (baseline, build #25, Vivec and the Ascadian Isles)

- **The CPU is the limit, not the GPU (known).** The frame waits for the GPU's previous frame 0.23 ms on average (`draw:
  wait`), over 2 ms in only 37 of 802 one-second samples. The GPU finishes well before the CPU has built the next frame.
- **The main thread's update: 13.2 ms a frame** (p95 18.5). AI 3.8, scripts 2.3, sound 1.8, other 2.1, world 0.9, fx 0.6.
- **The main thread's drawing: about 14 ms a frame.** Opaque 4.4, HUD 2.7 (p95 8.5), blended 2.2, cull 1.4, distant 1.2,
  layers 1.1, actors 0.8. About 700 draws (max 1350) and 270k triangles (max 525k) a frame.
- **Cell streaming: 732 ms a cell on average on core 1, 541 ms of it "the rest of the .cel"** (not its textures: 113 ms
  read and 9 ms made). People 66 ms on average, up to 450 ms.
- **Saves: 7–9 s on core 1** under the streaming thread, slowing the cells after an arrival (fixed in build #26).

## 3. Findings

### 3.1 GPU memory read by the CPU (known, fixed in this pass)

The Vita's GPU memory is mapped uncached for the CPU (`USER_RW_UNCACHE`, CDRAM). Writing to it streams out through the
write buffer and is fine. Reading it is a full memory round trip per load, around 100–200 ns against 1–4 ns for a cache
hit. Several paths wrote data there and then read it back to work on it:

- `readBatches` (every cell): `fread` into the vertex buffer, then `unplane`, three `undelta16` passes and `unpackInts`,
  each a read-modify-write of the whole buffer in uncached memory. That is about 1.2 MB of geometry a cell, read and
  written four or five times, two bytes at a time. This fits the 541 ms "rest of the .cel".
- `readShared` (format 11 colour sets): `unplane` in place.
- `readBatchBuffers` (every person's mesh): the placement tint and the copy to `m.src` read the vertices back.
- `gpuSkinMesh` (every skinned mesh): reads every vertex field by field to pack it.
- `cellMerge` (every scenery cell): copied uncached to uncached, rescaled UVs in place, and read the indices back.
- `World` collision from a placed mesh: read every vertex and index back.

**Fix:** `GpuStage` (`platform/gpumem.hpp`), a malloc'd cached buffer. Data is read and decoded there, then copied to GPU
memory in one sequential pass. If there's no room, the old in-place path runs as before. Expected: the decode work drops
from hundreds of ms to tens of ms a cell, so cells arrive sooner after travel and while walking. This needs confirming
with the log line `cell: … read in N ms: … the rest of the .cel N`.

### 3.2 Saves on the streaming core (known, fixed in build #26)

The save writer ran on core 1 below the streaming thread, taking 6–9 s and slowing the cells around an arrival. It now
runs on core 2, below the sound loader and the icon thread. The log line `save: … written` shows the time.

### 3.3 Other main-thread stalls found and fixed (known; builds #25 and #26)

| Stall | Cause | Fix |
|---|---|---|
| 10–16 ms a frame in Vivec | `findRef` re-sorted 100k refs after every cell | index plus added-slot ranges |
| 100 ms journal frames | text fitted one letter at a time; every word re-measured on a rewrap | halving; word width cache |
| 1.5 s first outdoor frame | world map picture read on the main thread | read on core 1 |
| 2.8 s first outdoor frame | sky pictures | read on core 1 |
| white water squares | hill culling of the seafloor; scenery cells past the view leaving holes | |

### 3.4 Draw submission (known from code; cost needs profiling)

`C3D_DrawElements` (`legacygpu.cpp`) is the only path to `sceGxmDraw`. Per draw it:

- looks up the vertex program by state key and the fragment program by combiner state (cached on change);
- checks three pointers against the GPU pools (`gpuMemOwns`);
- sets depth, cull and depth range (cached);
- binds up to two textures;
- reserves the vertex default uniform buffer and copies up to 21 rows (336 bytes) when the uniforms changed, which is
  every draw that moves the model matrix;
- rebuilds the fragment constants from the combiner state when it changed.

At about 700 draws, opaque drawing costs 4.4 ms, around 6 µs a draw. GXM itself takes about 1–2 µs a draw. The rest is the
3DS-shaped state layer above it (renderingmanager → citro3d calls → GXM).

**Opportunities:**

**Correction (#27 work):** loaded cells were already merged by texture, but within the terrain's 2048-unit chunks and
by object size (detail distance). That gave up to 16 batches of each texture a cell, and that split is the cause of the
draw count. #27 merges in 4096 chunks on the Vita (OPTIMIZATION_ROADMAP.md, item 10). It also caches the per-draw state
the layer rebuilt (item 11).

- **(a) Fewer draws (known).** Distant scenery cells are merged (`cellMerge`), but loaded cells keep a batch per texture
  and material within each chunk, so 700–1350 draws a frame. Merging statics that share a texture across a loaded cell at conversion
  would cut draws directly, and Project Atlas's texture sheets (`--mods`) help the same way. The converter already
  supports Atlas.
- **(b) Thinner per-draw state (suspected).** Converting combiner state to GXM per draw could become precomputed
  per-batch draw records (program pair, textures, uniform block offsets) built once when a cell loads. The renderer would
  then just walk them. That is a refactor of the render path, so it's in the roadmap with its justification, not done.
- **(c) Static uniforms (suspected).** World batches don't move, yet their 336-byte uniform block is copied every draw.
  GXM can bind a uniform buffer from memory (`sceGxmSetVertexUniformBuffer`) instead of reserving and copying the default
  one. Per-cell blocks written once would save the copy and the reserve. This needs the shaders' uniforms split into
  per-frame (view, fog, light) and per-object parts.

### 3.5 Multithreaded command building (hardware-specific; major change, proposal only)

GXM has deferred contexts (`sceGxmCreateDeferredContext`, `sceGxmBeginCommandList` / `sceGxmEndCommandList`,
`sceGxmExecuteCommandList`). Command lists can be recorded on other cores and run on the immediate context. Cores 1 and 2
are idle most of the frame (core 1 between cells, core 2 after audio mixing). Recording the opaque and distant passes'
command lists on core 1 while core 0 runs the update for the next frame could take about 5–7 ms off the main thread.

- **Cost:** the renderer's state today is global (`s_bound`, `s_unif`, the combiner state), and would have to become
  per-recorder; the frame would also need a pipeline (update frame N+1 while frame N is recorded), which adds a frame of
  latency.
- **Risk:** moderate to high. Deferred contexts have their own memory callbacks and synchronisation rules, and a mistake
  hangs the GPU.
- **Expected gain:** the biggest single CPU saving available. The main thread's 27 ms frame in Vivec could drop to about
  20 ms.
- **Needs:** a Vita for every step, and Razor or the engine's timers to confirm.

### 3.6 Float math and NEON (known compiler behaviour; gain needs profiling)

The build uses `-O3 -mfpu=neon` but not `-ffast-math`, deliberately, so that the Vita matches the PC test build. GCC does
not auto-vectorise single-precision float loops with NEON on ARMv7 unless `-funsafe-math-optimizations` is set, because
NEON flushes denormals. So no float loop in the engine is vectorised: culling, matrix products, CPU skinning, particles
and the AI's distance checks all run scalar on VFP.

- **Options:**
  - Hand-written NEON for the few hot kernels: frustum tests over a batch list, matrix × matrix, the sky and particle
    vertex generation. This keeps the PC results the same.
  - `-funsafe-math-optimizations` for those files only.
- **Gain:** unknown until measured. Culling alone is 1.4 ms a frame (p95 4.7).

### 3.7 Link-time optimisation (known missing; gain small)

No `-flto`. LTO would let `C3D_*` calls inline into the renderer and the hot helpers inline across files. Expected a few
percent of CPU time; costs a slower CI build. The Wolfenstein Vita port builds with it.

### 3.8 The HUD's 2D drawing (known cost; partly fixed)

HUD drawing averages 2.7 ms a frame (p95 8.5) for some 200 2D quads. The panel record/replay (`displayPanelReplay`) keeps
the play HUD from being rebuilt every frame. The menus have no such cache, and their text is laid out every frame. Ideas:

- cache laid-out text runs by (string, scale) into vertex runs;
- batch all 2D quads that share the font texture into one draw.

This needs profiling per screen. The log's `ui draws top N` gives the counts.

### 3.9 Pixel shaders (known; done in build #25)

They are compiled with `SHARK_OPT_UNSAFE` + fast math + fast int, keeping full-precision texture coordinates. The colour
math was already `half`. The GPU isn't the limit (3.0), so this mostly saves battery.

### 3.10 GPU-side suspicions (needs profiling)

These matter once the CPU is no longer the limit:

- **Alpha-tested batches** (`discard`) defeat the SGX's hidden surface removal for everything under them. Drawing all
  alpha-tested batches after the opaque ones keeps hidden surface removal working for most of the scene. Check
  `batchPass` and the opaque sort order.
- **Vertex buffers in uncached main memory rather than CDRAM.** The GPU reads CDRAM faster. Textures already go to CDRAM
  (`texToVramLater`). Moving the loaded cells' geometry to CDRAM could cut vertex fetch time, within CDRAM's 128 MB budget.
- **Parameter buffer at the default 16 MB.** At 525k triangles it may overflow into partial renders. GXM's
  partial-render notifications or Razor would show it.
- **Triangle counts** up to 525k a frame at 30 fps. Distant land and scenery LOD could be coarser past a distance.

### 3.11 AI and scripts (known cost; cause partly known)

- **AI:** 3.8 ms a frame in towns. Spikes of 50–100 ms just after an arrival are not yet explained. Build #26 logs any
  person whose turn takes 10 ms or more.
- **Scripts:** 2.3 ms. The interpreter is a tree walker (`mwscript`).
- **Candidates:**
  - pathfinding searches on core 1;
  - per-actor work at a lower rate when far from the player (some is already every 8th frame);
  - bytecode for hot scripts.

### 3.12 Sound on the main thread (suspected)

`sound` is 1.8 ms a frame on the main thread. Mixing is already on core 2, so this is position, volume and occlusion
upkeep per playing sound. It needs a breakdown before changing anything.

### 3.13 Memory (known)

At the lowest point linear free was 41 MB and heap use 86 MB. `GpuStage` adds one transient buffer the size of the
largest batch a reader is working on (tens to a few hundred KB), freed when the read ends.

### 3.14 Long sessions (suspected)

- Linear and heap fragmentation over hours. The log's `cellmem` lines per visit track it.
- No leak has been found so far. The texture cache's bytes can go "negative" when the main thread frees textures during a
  stream read. That is only a counter, but worth watching.

---

# Part 2: investigation after #28 (log 03f33ef4)

What limits the engine once #27 and #28 work, mapped from the code and from the #28 log. The measurements and
build-to-build comparisons are in BUILD_PERFORMANCE_HISTORY.md. Labels: **Confirmed** (a Vita log shows it),
**Code-verified** (read in the source, not measured), **Suspected**, **Unverified** (a proposal's effect).

## 4. The performance chain now

| Stage | Cost in #28 | Label |
|---|---|---|
| Main thread, update | 9.9 ms a frame: AI 3.0, scripts 1.9, sound 1.3, viewmodel 1.3, world 0.9 | Confirmed |
| Main thread, draw | 9.8 ms a frame: HUD 3.6 (9 ms at ~900 UI draws), opaque 1.4, blend 1.1, cull 0.9, distant 0.8, layers 0.7, actors 0.6 | Confirmed |
| GPU | waits 0.3 ms a frame: not the limit | Confirmed |
| Frame | ~20 ms of CPU work. At aim 60 that is over budget, so the view distance sits at its 60% floor | Confirmed |
| Loading | cell reads limited by the card, 0.3–1.8 MB/s for textures against ~11.8 MB/s possible | Confirmed |
| Hitches | first-use shader compiles, main-thread saves (1.7 s), distant builds and AI turns waiting on the card | Confirmed |
| Startup | ~50 s: Data Files index 4.8 s, file count 7.4 s, game.json 18 s | Confirmed |

**Where #28 moved the bottleneck:** draw submission is no longer the largest draw cost. The HUD is. Frames are now
limited by update and draw about equally, and loading is limited by the card, not by decoding.

## 5. Terrain and streaming, as they work

- **Near terrain is part of each cell's .cel** (Code-verified, `convert_cell.py terrain_shapes`): full-detail chunks of
  2048 units in walkable cells, coarse chunks with skirts in horizon cells. A cell's terrain, objects and textures
  arrive together, as one stream job on core 1.
- **Order inside a job** (Code-verified, `objects.cpp cellLoad`, the log's split): every texture of the cell is read and
  made first, then the .cel's geometry, then its people. The cell is drawn once all of it is in, so the ground waits on
  the last texture.
- **Distant land** (Code-verified, `objectpaging.cpp`): a pre-lit height grid of the whole island, 8 samples a cell
  side, kept in memory, plus simplified big objects read from the card. It's built on the main thread, up to 4 cells a
  frame and 1 card read a frame, in grid order (not by view or distance). It fills the place of neighbours not loaded
  yet (the #26 fix). It's already a cheap, instant placeholder for terrain: the pop-in when a cell arrives is the switch
  from this grid to the textured cell.
- **Which cell streams next** (Code-verified, `scene.cpp`): the 3 × 3 first, the nearest edge first, biased by the
  direction of movement once moving, not by where the camera looks. Then the scenery rings by the same score. One job at
  a time.
- **Nothing is kept** (Code-verified): a texture is freed when no loaded cell uses it (`TextureCache::release`), and a
  cell's geometry when the cell leaves. Going indoors and back out reads the outdoor 3 × 3 again from the card, though
  the log shows 65–120 MB of linear memory free.
- **The view distance controller** (Code-verified, `camera.cpp`, `console.cpp`). At aim 60 it closes the view while a
  frame takes over 19 ms and opens it under 13.5 ms of work. In #28 it held the 60% floor for 59% of play and jumped
  20 points or more 23 times (Confirmed). The fog and detail distances move with it. **Suspected:** this is the pop-in
  "when changing view direction". Turning toward a town raises the frame cost, the view closes in, and turning away
  opens it out again.

## 6. The card

- **Confirmed:** texture reads run at 0.34 MB/s (Raven Rock: 6535 KB in 18935 ms) to 1.8 MB/s (#25).
  - At startup, with nothing else streaming, they ran at 0.3 MB/s: about 90 ms a texture of 28 KB on average.
  - A 1 KB distant-land read took 67 ms while the stream thread was reading.
- **Code-verified:** every archive read goes through one `FILE*` per archive under one lock (`vfs/manager.cpp`): a seek
  and a read. The main thread, the stream thread and the sound loader queue on that lock for Morrowind.bsa.
- **Code-verified (vitasdk newlib, 2026-12-13):** stdio now buffers card files in 64 KB. Before that it used 1 KB, which
  the newlib authors measured at 2.6 MB/s against an 11.8 MB/s ceiling for sceIoRead. Even the old path doesn't explain
  0.3 MB/s.
- **Suspected, not yet distinguishable:**
  - (a) the cost of seeking deep into 300 MB+ archives on the card's file system;
  - (b) a seek discarding the 64 KB buffer, so a 28 KB texture reads 64 KB;
  - (c) waiting on the lock or the card behind another thread.
  The log has no split. Section 9's instrumentation separates them.

## 7. Rendering after #28

- **Confirmed:** 396 draws a frame on average outdoors, 3.9 µs of CPU each. Opaque costs 1.4 ms.
- **Code-verified:** culling tests every batch box every frame (339 drawn, 1677 culled in Balmora: 0.9 ms). A cell
  level test exists, but there is nothing between cell and batch, and no reuse while the camera stands still.
- **The HUD** (Confirmed): about 9 ms a frame at ~900 UI draws, 1 ms at ~150. The kept-HUD path (`drawHudKept`)
  redraws the minimap part (`HUD_MAP`) every frame. **Suspected:** the minimap's markers or labels, drawn a piece at a
  time with texture changes between them. **Missing:** draws by HUD part.
  - *Correction (code-verified, #29):* on the Vita the HUD is `drawPlayHud` (mwgui/playhud.cpp), not the kept bottom-screen
    HUD. Its "ui draws" are pieces (glyphs, rectangles, pictures). The 2D layer joins pieces that share a texture into
    one GPU draw, so the cost is CPU time per piece or in a part's own work. #29 logs time and pieces by part.
- **Creature culling** (Code-verified): a fixed 160 × 160 box around the placement for every creature
  (`renderingmanager.cpp`). It's too small for large or flying creatures (the cliff racer report).
- **Shaders** (Confirmed): a combiner state seen for the first time compiles on the main thread, about 300 ms each.
  They are kept on the card afterwards.

## 8. The cores

- **Core 0:** all game logic and all GPU submission.
- **Core 1:** stream jobs (cells, people, dress, map, sky) and distant land's scenery cells. **Suspected:** mostly idle
  or waiting on the card between jobs. **Missing:** busy time per thread.
- **Core 2:** the audio mixer, the sound loader, icons, and the save writer (#26).
- **What could move off core 0 without touching graphics state** (immutable work packets in, results out by a queue the
  main thread drains once a frame):

| Work | Main-thread cost now | Data it reads | Result | Label |
|---|---|---|---|---|
| Card reads still on the main thread (distant big objects, creature libraries while a cell joins, first-use animation files) | 67–455 ms hitches | files | bytes | Confirmed cost, cause Suspected |
| Save packing and writing for all saves | 1.3 s of a 1.7 s freeze | the save image (already a packet) | a file | Confirmed, Code-verified |
| Distant cell builds and the horizon table | 0.8 ms a frame plus 140 ms builds | the in-memory grid | a vertex block (written to GPU memory, drawn by core 0) | Code-verified |
| Path searches | part of AI's 3.0 ms | the path grid (read-only once loaded) | a path, a frame later | Suspected share |
| CPU skinning of the few meshes skinned on the CPU | part of "actors" and "viewmodel" | the pose and the bind mesh | vertices, double-buffered | Suspected share |
| Shader compiles of new combiner states | ~300 ms once each | source text | a program binary (registered by core 0) | Confirmed |

Graphics state stays on core 0: core 1 writes plain memory (vertex blocks, buffers) behind a frame fence, and core 0
makes every GXM call.

## 9. Instrumentation that would settle the open questions

(#29 adds items 1–6. Item 7, the route, is in PERFORMANCE_BENCHMARKS.md.)

All of it is counters read once a second or a line per event, well under 0.1 ms a frame:

1. **Card:** each read's lock wait, seek, read time and bytes, by archive or loose and by thread. Summed per cell
   ("pictures read" split) and every 10 s per thread.
2. **A one-off card measurement at startup:** 4 MB read sequentially from Morrowind.bsa, then 32 reads of 64 KB at spread
   offsets. Two MB/s figures that separate the card's speed from seek cost. About 1 s, once a session.
3. **Card time inside an AI turn and a distant build:** the thread's read counter before and after, added to the existing
   "ai: … took" and "distant: …" lines.
4. **HUD:** draws and ms by part (bars, map, aim, notices, rest) whenever the HUD takes over 4 ms.
5. **Threads:** busy ms a second for the main, stream, audio, sound-loader and writer threads.
6. **View distance:** a line each time the drawn step changes, with the frame cost that moved it, at most one a second.
7. **A fixed benchmark route for every build:** load one save in Balmora, walk a set path out of the town, then the silt
   strider to Vivec and the Foreign Quarter. The report tool reads it the same way every time.
