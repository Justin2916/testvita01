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
