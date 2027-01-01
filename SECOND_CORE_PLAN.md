# Second core: design and synchronization plan (proposal, not implemented)

Status: **a proposal for review**. Nothing here is in the game yet. Build #30 adds the measurements it depends on, and
the plan is decided from #30's logs, not from this page.

Labels as in BUILD_PERFORMANCE_HISTORY.md: **Confirmed** (a Vita log shows it), **Code-verified** (read in the source),
**Suspected**, **Unverified**.

## What the logs say so far

**The main thread is the bottleneck (Confirmed, #29):**
- Its run time was 91–96% of the wall clock (the kernel's `runClocks` for that thread).
- At "40, full view" a frame needs ~25.6 ms of it: update 14.2 ms (AI 4.6, scripts 2.2, sound 1.6, world 1.5, other 1.4,
  effects 1.0, stream 0.9, tail 0.6, player 0.4) plus ~11.5 ms of drawing (cull 1.2, opaque 2.1, distant 2.0, actors 1.9,
  HUD 1.9, blended 1.4, layers 0.6, extras 0.5).
- The 40 fps budget is 25 ms, so in busy places every millisecond moved off the main thread is a frame on time.

**The other two cores look mostly idle (Suspected):**
- Thread run times: on core 1, the stream thread 17–29%, the people's and clothes' loaders 1–3%; on core 2, audio 3%,
  sounds 2%, the save writer 15% while it writes.
- These are per-thread shares of the wall clock, **not** physical core occupancy. They don't show the system's own threads
  on those cores, or time a thread waits in the kernel (for the card or the GPU). "Core 1 is 75% free" is therefore not
  established.
- How to establish it: see "Measurements needed" below.

## What can safely run elsewhere (Code-verified reading of the loop)

Most of the frame **writes** the world: scripts, AI decisions and combat, effects, the player, and integrating streamed
cells. Running any of those beside the main thread would need locks around the whole world, which is a rewrite.

Two windows are safer:
- **The draw phase:** the world is only **read** while a frame is drawn. A job that reads the world and writes only its
  own output can run then.
- **Per-person computations** whose results may be a frame old: the AI already runs several checks on cadences of 4, 8
  and 30 frames, so a result 25 ms old changes nothing the player can see.

| Candidate | Main-thread ms now | Reads | Writes | Risk | Evidence status |
|---|---|---|---|---|---|
| A. Culling (the frustum and horizon tests over batches) | cull 1.2 (p95 3.2) + part of distant 2.0 | the scene's batch bounds, camera | visible lists (its own) | Low: pure data-parallel, deterministic | Cost Confirmed; split unmeasured |
| B. AI sensing (each person's distance, fight rating, head target, line of sight), computed during the draw for the next frame | part of AI's 4.0 ms "rest": #30's `ai parts` line says how much | refs, positions, collision | one result row a person (its own) | Medium: collision must not change during the window (it changes only when a streamed cell is integrated, in update) | **Waiting for #30's `ai parts`** |
| C. Sound update | 1.6 | listener, sources | mixer state | Medium: unknown what the 1.6 ms is (decode? positions?) | Unmeasured |
| D. Scripts, AI decisions, combat | 2.2 + most of AI | everything | everything | High | Not proposed |

## The synchronization design

**One worker for frame jobs (`mw-frame`).** A persistent thread on core 1:
- Its priority sits above the stream thread's, so a frame job never queues behind a cell load. The stream thread keeps
  the rest of core 1.
- It has two events: *go* (main posts a job) and *done* (the worker finished it).

**Fork and join inside a frame:**
- Main posts the job at the start of the draw phase, carries on drawing, and joins at the point the result is needed. For
  B that is the next frame's AI; for A, before drawing the batches.
- The join records how long main waited, so the gain is measured, not assumed.

**Never slower than now (work stealing):**
- A job carries an atomic "claimed" flag.
- If the worker hasn't claimed it by the time main needs the result, main claims it and runs it itself. A busy core 1
  then costs one atomic compare-and-swap, not a stall.

**Invariants, checked in test builds:**
1. A job reads only data that no thread writes while the job window is open. It writes only its own output buffers,
   which are double-buffered where the next frame reads them.
2. Cell integration and eviction (`finishStreamJob`, `evictFarCells`), script runs and AI decisions happen only outside
   the window. A global "window open" flag is asserted in those functions. The PC test build aborts if one runs inside
   the window.
3. No allocation from the cell arena or linear memory inside a job (both lock), and no card reads.
4. The PC build has no threads: jobs run inline at the same point. The scripted test cases then give the same results,
   which checks that a job's output equals what the main thread computed before.
5. A setting (and a test-driver switch) runs every job inline on the Vita too, for A/B benchmarks on the same route.

**Failure modes and their handling:**

| Failure mode | Handling |
|---|---|
| The worker is late | Main steals the job (above) |
| The worker dies | Joins time out after 100 ms, log once, inline from then on |
| Memory is low | Jobs don't allocate, so they aren't affected |

## Measurements needed before choosing (in #30 or proposed)

- **`ai parts a frame`** (in #30): AI's "rest" split into upkeep, effects, fatigue and knockdown, heads, fight rating,
  choices, voice and combat. Timed one frame in eight, so the timing doesn't distort it. This decides whether B is
  worth it: B only pays if heads plus fight rating are well over 1 ms.
- **Physical idle per core** (proposed, not in #30): a lowest-priority probe thread on cores 1 and 2 that spins only
  when nothing else wants the core.
  - Its run time is the core time genuinely free to the game, system threads included.
  - Sampled 2 s in every 30 s, so it costs little battery.
  - It answers "is core 1 really free?" directly, instead of inferring it from our own threads' shares.
- **Cull split:** how much of cull and distant is the per-batch tests (parallel) versus list building (serial). A small
  timing inside `rendererDrawWorld`.

## Recommended order (for discussion)

1. After #30's logs: if `ai parts` shows heads plus fight rating ≥ 1 ms in Vivec, B is the first job. It's the largest
   win that only reads.
2. A (culling) second: simpler, about 1 ms, and a good first use of the worker. It can also go first, as the
   lowest-risk proof of the fork/join machinery.
3. Nothing that writes the world (D) without a separate design.

Each step goes in as its own build, benchmarked on the ring route at both Frame rate settings, with the inline switch
giving a same-build comparison.
