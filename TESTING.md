# Testing Vita-Wind on the Vita (from build #38)

From #38, testing takes no hand-made files and gives you one file to send. In short:

1. **Install** the build. Play as you normally would. The game measures itself while you play.
2. When something looks wrong, open the game menu (Start) and choose **Note this moment**.
3. When a build asks for it, run the **benchmark** from the title: Options, then Testing, then Run the benchmark.
4. At the end, go to Options, then Testing, and choose **Pack logs**. Send the one file it makes:
   `ux0:data/vitawind/vitawind-logs.zip`.

Normal play is the same as before. Nothing on this page changes your saves, your character or your settings unless the
page says so.

## What the game now does by itself

| | |
|---|---|
| **Logs kept per launch** | Each start moves the last launch's log into `ux0:data/vitawind/logs/`, named for the build, the launch number and the date (`b38-0004_2027-01-03_14-05.txt`). A log cut short by a crash is kept the same way. You no longer need to copy `log.txt` after every run. |
| **Storage limit** | The `logs/` folder is kept under 100 MB. The oldest logs are deleted first, and the newest 5 are always kept. The game logs what it deleted. |
| **Logs that describe themselves** | Each log starts with its launch's name, the switches that were on (or "none"), and how long the Vita had been on before the start (so a fresh restart shows). While you play, short `mark:` lines record when you open a menu, enter a cell, swim, start or end a fight, change a setting or take a note. The report tool uses them to split a session into its parts, so you no longer need to say which part was which. |
| **Measurements always on** | The clipping check (people and creatures standing in walls or floors), the text-overlap check, the enemy-blow log and the slow-script timing used to need their own files. They now run all the time, each within a small time budget. Every 10 s the log gives their total cost: `measure: the always-on checks took ... (0.4% of the frames' time ...)`. They only look; they change nothing in the game. |

## The Testing page: Options, then Testing

It is the last tab of Options, both on the title and in play. Square turns every switch off.

| Row | What it does |
|---|---|
| **Run the benchmark** | Title only. Plays the benchmark (below). "Not ready" means the next two rows still need doing, and the line under it says which. |
| **Benchmark save** | Which save the benchmark starts from. Left and right go through your saves. The save is only copied, never changed. |
| **Record the route** | In play only. Start, then walk the route the benchmark should take (a minute or two through a town is enough; a door or a teleport is fine), then come back here and choose Stop. Recording a new route replaces the old one. |
| **Pack logs** | Makes `ux0:data/vitawind/vitawind-logs.zip`, the one file to send. It holds every launch's log not packed before, this launch's so far, your notes, the benchmark's results, `crash.txt`, `watchdog.txt` and a copy of `settings.txt`. The next pack takes only what is new. The previous zip is kept as `vitawind-logs-previous.zip`. Nothing is deleted. |
| **Comparison switches** (the rows after Pack logs) | Each puts one thing back the way an earlier build did it, for a run that compares the two. **A switch set here is on for the next start only, then off by itself.** So you never have to remember to turn one off. While any is on, the title shows "test launch" after the build number, and the game menu names them. Only use one when a build's test steps ask for it. |

The switches: Small card reads, Fixed cell order, Let textures go, All bones every frame (each as before #36), Read the
HUD at loads (as before #37), Check the attack shortcut (#34), Check the map markers (#35), Thread test at the start
(#32).

**The old testing files.** An empty file of a switch's name in `ux0:data/vitawind/` still works as before: on until you
delete it. The files `blowlog`, `clipcheck`, `layoutcheck` and `scriptprofile` do nothing more, because what they turned
on is always on now. The log names any it finds, and they can be deleted whenever convenient.

## Note this moment (the game menu)

Choose it when something looks wrong: someone stuck in a wall, a stutter, a strange picture. The menu closes and the
game saves, into `ux0:data/vitawind/notes/`:

- a half-size picture of the screen (480 x 272);
- where you are and which way you face, the time of day and the weather;
- the picture settings;
- the last 10 s of frame times;
- the 24 nearest people and creatures, with their health and anything odd about where they stand;
- the log's last 64 lines.

Then the system keyboard asks what you noticed. Typing is optional: press cancel to skip it. Taking a note costs a
fraction of a second once and nothing otherwise. Pictures stop once the notes folder passes 50 MB (the text notes go
on). After Pack logs has sent them, old notes can be deleted.

## The benchmark

**What it is for:** the same route, at the same settings, played the same way every build, so builds can be compared
without you timing anything.

**Set it up once:**

1. In play, go to where the route should begin and **save the game there first**. This is the save the benchmark will use.
2. Choose Options, then Testing, then **Record the route**, then Start.
3. Walk the route. A town such as Balmora or Vivec, a minute or two, is plenty. A door or a teleport is fine.
4. Choose Options, then Testing, then Record the route, then **Stop**. You don't need to save afterwards.
5. On the Testing page, choose the save from step 1 as the **Benchmark save**.

Any save works (each pass starts by moving your character to the route's start), but the save from where the route
begins is best: there's no extra loading screen before the first pass, and the world (the time of day, who's about) is
the one you walked through.

The route and the chosen save are kept in `ux0:data/vitawind/benchmark/` for later builds. The recording keeps your pace
and where you looked, four times a second, stops included; time spent in menus and message boxes isn't kept. It also
keeps the spells and magic items you cast (a Levitate staff, for example), which the replay casts at the same moment,
and when you were levitating. A route
recorded before this change has no timing: it still plays, at a run, but recording it again is better.

**Run it:** from the title, choose Options, then Testing, then **Run the benchmark**. Don't touch anything until the
results come up: about twice your route's length plus 2 minutes (a 4-minute route takes about 10). The Vita is kept from
going to sleep or dimming its screen while it runs (only then). It plays:

1. the route at a limit of 40 fps;
2. the route at 30;
3. a reload of the same save, then 15 s standing still at the route's start, timed;
4. a jump to the place on the route that's hardest to load (often an interior), then 15 s standing still, timed.

A line at the top of the screen says which part is playing ("Benchmark 3 of 4: reload test, standing 15 s").

(The always-on checks' cost was measured at 0.12% of the frame time in the first full run, so the pass without them is
no longer part of every run.)

All passes use Very high (300 / 300 / 300), Smoothest movement and Far detail one cell further, at noon, in clear weather. The dice
are fixed and nothing can hurt your character. A results screen comes at the end. Closing it closes the game. **Start
stops the benchmark early** and shows the results so far.

**What it never touches:** it plays a copy of the save, kept in `benchmark/`. While it runs, nothing writes your saves,
the save list or `settings.txt`: the log says so if anything tried. Your next start is an ordinary one.

**The results** are on the results screen, in the log (`benchmark:` lines) and in `benchmark/results-<launch>.txt`.
Each pass gives its frame rate, its 1% low (the slowest frames'), the average frame time (from #39; #38 gave the middle
one) and its pauses over a tenth of a second.
Pack logs takes them, with the recorded route. Your character replays your walk: where you were at each moment, looking
where you looked, standing where you stood, through the doors and teleports you took, casting what you cast (it always
lands in the benchmark, so a failed roll can't change the route) and levitating where you levitated. If something holds it up (a closed
door, someone in the way) and it falls behind, it jumps once, then moves on to where the route has got to, which counts
as skipped.

**Runs are only compared like for like.** Each walking pass's result says how much of the route it walked, how often it
was held up and how many points it skipped. A pass that skipped part of the route, was held up more than twice or didn't
reach the end is marked "NOT LIKE FOR LIKE": it walked a different route, so its numbers are not treated as equal to the
other runs'. The report tool repeats the warning, above the table when runs are compared.

## When controlled tests are still needed

Most builds need only: install, the benchmark once or twice, play, and one Pack logs. A build's notes will say when a
comparison switch or a particular place is needed, and for how long.

## For the developer: the report tool

```sh
python3 tools/perf/vita_log_report.py vitawind-logs.zip                 # every launch in it, the notes, the results
python3 tools/perf/vita_log_report.py --history 38 vitawind-logs.zip    # and keep the numbers: tools/perf/history/build38.json
python3 tools/perf/vita_log_report.py --compare <log> <log>...          # the numbers side by side
```

For each launch it reports the conditions (launch, switches, how long the Vita had been on), the always-on checks'
cost, frame rate in fights and outside them, a timeline of the `mark:` lines, and the benchmark's passes, with a warning
for any pass that didn't follow the route as recorded (never compared with the others as equal).
`tools/test/report_check.py` (CI) checks it against the game's own line formats.
