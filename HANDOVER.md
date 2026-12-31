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
