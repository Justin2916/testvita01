// (#38) The log marks what the player is doing as it changes, so one session's log can be cut into its parts by the report
// tool (tools/perf/vita_log_report.py): "mark: menu <screen>", "mark: back in play", "mark: fight begins / ends",
// "mark: swimming / out of the water", "mark: in <place>". A few comparisons a frame, a list of the near actors once a
// second (the fight); nothing changes in the game
#include "mwbase/session.hpp"
#include "components/debug/debuglog.hpp"

static const char* screenName(int s)
{
	static const char* const kNames[] = { "none", "dialogue", "book", "container", "inventory", "journal", "stats", "race",
		"class method", "class list", "class quiz", "class result", "birthsign", "review", "rest", "end", "barter", "death",
		"travel", "map", "magic", "spells", "arrest", "training", "saves", "repair", "game menu", "level up", "persuade",
		"alchemy", "spellmaking", "enchanting", "recharge", "options", "controls", "display", "look", "console", "class create",
		"audio", "testing", "jail" };
	return s >= 0 && s < (int)(sizeof(kNames) / sizeof(kNames[0])) ? kNames[s] : "other";
}

void activityMarks(Session& s)
{
	static int s_screen = -1, s_cell = -2;
	static int s_fight = -1, s_swim = -1;
	static float s_fightLook = -1.0f;
	World& w = s.w;
	const int screen = s.dlg.open ? SCR_DIALOGUE : s.screen;
	if (screen != s_screen)
	{
		if (screen == SCR_NONE)
			logf("mark: back in play");
		else
			logf("mark: menu %s", screenName(screen));
		s_screen = screen;
	}
	if (w.current != s_cell && w.current >= 0 && w.current < (int)w.cells.size())
	{
		s_cell = w.current;
		const LevelCell& c = w.cells[w.current];
		logf("mark: in %s (%s)", c.name.empty() ? "the wilderness" : c.name.c_str(), c.interior ? "inside" : "outside");
	}
	const int swim = w.player.swimming || w.underWater(w.player.feet[2] + 80.0f);
	if (swim != s_swim)
	{
		if (s_swim >= 0 || swim)
			logf(swim ? "mark: swimming" : "mark: out of the water");
		s_swim = swim;
	}
	if (s_fightLook < 0.0f || w.time < s_fightLook || w.time - s_fightLook >= 1.0f)
	{
		s_fightLook = w.time;
		const int fight = s.enemiesNear();
		if (fight != s_fight)
		{
			if (s_fight >= 0 || fight)
				logf(fight ? "mark: fight begins (an enemy within 3000 units)" : "mark: fight ends");
			s_fight = fight;
		}
	}
}
