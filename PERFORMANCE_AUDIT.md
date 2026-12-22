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
