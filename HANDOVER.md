# Handover: from build #41 on

**The last build the owner tested fully is build #41**: commit `6037e10` on `claude/pensive-euler-ou683r`, GitHub
Actions run 48 (game and converter downloads on that run's page). Its benchmark: 39.1 fps at the 40 limit, 29.9 at the
30 limit, the whole route walked, nothing held up or skipped (`tools/perf/history/build41.json`).

From build #42 on, the owner hands the day-to-day work to Claude Code sessions, so they can spend their time playing:

- **Decided without asking.** Which bugs to fix and how, finding bugs and oversights, stability and performance work,
  and testing. A session asks only when something can be checked only on the Vita, or for a major decision.
- **Only Morrowind's or OpenMW's own rules.** Every change follows the original game's behaviour or OpenMW's code
  (`/home/user/volstants/vita-openmw` in a session, or OpenMW's sources). No rules made up because they're convenient.
  Where the Vita can't do exactly what OpenMW does, the note for that build says how it differs.
- **Tested before a build starts.** The PC checks in `tools/test` for everything touched, and a new check for every fix
  that can be checked on the PC.
- **Brief reports.** What changed, what to look at on the Vita (if anything), what to send back.
- **Saves are safe.** Existing Vita saves keep loading; diagnostics stay off unless switched on; nothing writes to a save
  except the game's own saving.

## Going back

If the owner doesn't like a later build, the game goes back to **build #41** (`6037e10`): either rebuild that commit
(GitHub Actions, "Run workflow", source_ref `6037e10`) or download run 48's files again. Install the converter from that
run too and convert again, since later builds may change the converted data. Saves made in later builds may not load in
#41 if the save format changed; each build's notes say whether it did.

## Research and backlog (from build #44)

Where fixes are looked for, and what became of them. Each is checked against our code and against Morrowind's or
OpenMW's own behaviour before anything changes, and weighed for its cost on the Vita.

- **OpenMW's change log** (0.52 and 0.53, gitlab's CHANGELOG.md; merge commits in a clone of OpenMW's history): build
  #44 took #9449, #9257, #9409, #4973/#9435 and #9384 (PERFORMANCE_BENCHMARKS.md). Still to look at: #6117 (combat
  targets by distance), #8257 (Centurion spider healing), #9258 (readying before a knockdown), #9101 (sneak while
  paralyzed), #9023 (the Dwemer museum guard), #9342 (eating from a container), #9345 (magic aiming at moving targets),
  #9321 (crossbow animation), #9083 (GetCastPenalty), #9137 (ToggleAI kept on load), #9082 (sounds on load), #9382
  (effects cast in a pause).
- **Other ports.** TheLostPantheon/vita-wind (our source): nothing newer than what we took. 3ds-conspiracy/mw3ds: its
  last code is already here. ChaoticSPARTAN1/chaotic-mw3ds-public: packaging, and camera turning (to compare). Not yet
  read: Andiweli/OpenMW-Android, MatheoV9/OpenMW-port-PS4, mshivam019/morrowind-ps5, andrewoconnor/openmw-nx2, roxas458/
  OpenMW-Mobile. The port that mentioned better custom spell names hasn't been found (Killbow/bunnyfall, which turned
  up, is another game). Made spell names here are 31 letters at most; OpenMW sets no limit.
- **TheLostPantheon/openmw** (their earlier OpenMW Vita port; releases V2.0 to v2.4.1, the owner's lead): the "custom
  names" fix of V2.0 (commit range v1.4.0..V2.0: mwgui/textinput.cpp, vita/VitaIme.cpp) opens the Vita keyboard as soon
  as a naming box opens, starts it with the current text and draws a cleared frame under it; their names may be 64
  long. Ours already opens the keyboard from the name button or from Buy with no name, starts with the current name
  and draws a cleared frame, so nothing there to take; the 31 limit is kept (Morrowind's own, as far as known: to
  confirm). From their later commits, worth comparing here: a cell change's destination and cells a script lookup just
  used kept from eviction; teleports as fresh loads; a script failing every frame no longer halving the frame rate
  (what ours logs per failure); movie playback and a faster intro at New Game; Vita font sizes applied; keeping custom
  controls across restarts. Their full changelog (gamebrew.org/wiki/OpenMW_Vita, v1.0 to v2.4.1) adds, to compare:
  the class quiz bug of v1.2, GOG Game of the Year data (v1.2), large late-game saves (v2.2), the touch-screen hotkey
  layout (v2.2), a splash picture's memory leak and black skies (v2.2). Most of the rest is their engine's own memory
  and graphics work.
- **Vita-Wind's issues, from time to time** (github.com/TheLostPantheon/vita-wind/issues, the owner's request): some may
  be fixed here already, others may show bugs or missing features not met yet. A few at a time into later builds, not
  all at once.

