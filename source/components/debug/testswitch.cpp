#include "components/debug/testswitch.hpp"
#include "components/debug/debuglog.hpp"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <sys/stat.h>

static const char* const kNextLaunch = "ux0:data/vitawind/nextlaunch.txt";

static const TestSwitch kSwitches[] = {
	// (the label fits its row on the Testing page: what build it goes back to is in the line under it)
	{ "smallreads", "Small card reads",
		"As before #36: files read in 1 KB pieces, not 64 KB. Loading is slower.", true },
	{ "fixedcellorder", "Fixed cell order",
		"As before #36: nearby cells read north, east, south, west, not nearest and in front first.", true },
	{ "nokeeptextures", "Let textures go",
		"As before #36: pictures freed as soon as no cell holds them. Reloads read them again.", true },
	{ "nooffscreenposes", "All bones every frame",
		"As before #36: people and creatures out of view are posed every frame too. Slower in towns.", true },
	{ "reloadicons", "Read the HUD at loads",
		"As before #37: the font, frames and icons are read again at every load.", true },
	{ "fightcheck", "Check the attack shortcut",
		"#34's check: the attack on sight's shortcut checked against the full sum. No faster than #33.", true },
	{ "mapcheck", "Check the map markers",
		"#35's check: marker sizes worked out the old way too. The pause after a load stays.", true },
	{ "threadtest", "Thread test at the start",
		"#32's test: 600 short threads made before the title. The start takes a second or two longer.", true },
	{ "blowlog", "Enemy blows", "Always on from #38.", false },
	{ "clipcheck", "Clipping", "Always on from #38.", false },
	{ "layoutcheck", "Text overlap", "Always on from #38.", false },
	{ "scriptprofile", "Slow scripts", "Always on from #38.", false },
};
static const int kCount = (int)(sizeof(kSwitches) / sizeof(kSwitches[0]));

static std::set<std::string> s_on, s_fromPage, s_next;
static bool s_any = false;
static std::string s_summary = "none";

const TestSwitch* testSwitchList(int* count)
{
	*count = kCount;
	return kSwitches;
}

static void writeNext()
{
	if (s_next.empty())
	{
		remove(kNextLaunch);
		return;
	}
	if (FILE* f = fopen(kNextLaunch, "w"))
	{
		for (const std::string& n : s_next)
			fprintf(f, "%s\n", n.c_str());
		fclose(f);
	}
}

void testSwitchesInit()
{
	// the page's choice: this launch only
	if (FILE* f = fopen(kNextLaunch, "r"))
	{
		char line[64];
		while (fgets(line, sizeof(line), f))
		{
			std::string n(line);
			while (!n.empty() && (n.back() == '\n' || n.back() == '\r' || n.back() == ' '))
				n.pop_back();
			for (int k = 0; k < kCount; k++)
				if (n == kSwitches[k].name && kSwitches[k].comparison)
					s_fromPage.insert(n);
		}
		fclose(f);
		remove(kNextLaunch);
	}
	std::string files, page, always;
	struct stat st;
	for (int k = 0; k < kCount; k++)
	{
		const TestSwitch& t = kSwitches[k];
		const bool file = stat((std::string("ux0:data/vitawind/") + t.name).c_str(), &st) == 0;
		if (!t.comparison)
		{
			if (file)
				always += std::string(always.empty() ? "" : ", ") + t.name;
			continue;
		}
		if (file || s_fromPage.count(t.name))
		{
			s_on.insert(t.name);
			(file ? files : page) += std::string((file ? files : page).empty() ? "" : " ") + t.name;
		}
	}
	s_any = !s_on.empty();
	if (s_any)
	{
		s_summary.clear();
		for (const std::string& n : s_on)
			s_summary += (s_summary.empty() ? "" : " ") + n;
	}
	logf("switches: %s%s%s%s%s", s_any ? "" : "none (an ordinary launch)", page.empty() ? "" : ("from the Testing page, "
		"this launch only: " + page).c_str(), !page.empty() && !files.empty() ? "; " : "", files.empty() ? "" : ("by files "
		"in ux0:data/vitawind (on until removed): " + files).c_str(), "");
	if (!always.empty())
		logf("switches: the files %s do nothing more from #38: what they measured is always on (they can be deleted)",
			always.c_str());
}

bool testSwitch(const char* name) { return s_on.count(name) > 0; }
bool testSwitchAny() { return s_any; }
bool testSwitchFromPage(const char* name) { return s_fromPage.count(name) > 0; }
bool testSwitchNextLaunch(const char* name) { return s_next.count(name) > 0; }

void testSwitchSetNextLaunch(const char* name, bool on)
{
	if (on)
		s_next.insert(name);
	else
		s_next.erase(name);
	writeNext();
}

const char* testSwitchSummary() { return s_summary.c_str(); }
