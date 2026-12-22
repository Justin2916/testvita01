# Optimisation roadmap

Ranked by expected benefit for the risk and work. The reasoning behind each item is in PERFORMANCE_AUDIT.md (section in
brackets). Status: **done** (in a build), **this pass** (written, waiting for a build), **next**, **proposed** (major
change: needs a go-ahead first), **measure** (needs Vita data before anything is changed).

| # | Item | Benefit | Work | Risk | Status |
|---|---|---|---|---|---|
| 1 | Decode cell, actor and scenery geometry in cached memory, copy to GPU memory once (3.1) | large: cells arrive sooner; less hitching after travel | small | low | this pass |
| 2 | Save writer off the streaming core (3.2) | medium: arrival streaming | tiny | low | done (#26) |
| 3 | Spike logging: AI per person, distant reads, cell load split (3.11, 3.3) | finds the next targets | small | none | done (#25, #26) |
| 4 | Explain and fix the 50–100 ms AI spikes after arrival (3.11) | medium: removes visible hitches | ? | low | measure (#26 log) |
| 5 | Draw alpha-tested batches after the opaque ones (3.10) | GPU and battery | small | low | measure, then next |
| 6 | NEON kernels for culling and matrix products (3.6) | 1–3 ms a frame | medium | low | next |
| 7 | Link-time optimisation (3.7) | a few % CPU | tiny | low (slower CI) | next |
| 8 | Static per-cell uniform blocks (3.4 c) | 1–2 ms a frame | medium | medium | next |
| 9 | Menu text caching and 2D batching (3.8) | 1–5 ms in menus | medium | low | next |
| 10 | Merge loaded cells' statics by texture at conversion; Atlas by default (3.4 a) | fewer draws: 1–3 ms a frame | medium | low (needs reconvert) | proposed |
| 11 | Precomputed draw records per batch (3.4 b) | 2–3 ms a frame | large | medium | proposed |
| 12 | Command lists recorded on core 1 (deferred contexts) and a pipelined frame (3.5) | 5–7 ms a frame, the biggest available | large | high | proposed |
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

## Testing without a Vita here

The PC build (`tools/test/native/build.py`) compiles everything but the Vita-only files, and its scripted cases need
converted data. Every change is compile-checked here. Its effect is measured from the console's log after a CI build,
compared with the baseline in PERFORMANCE_BENCHMARKS.md.
