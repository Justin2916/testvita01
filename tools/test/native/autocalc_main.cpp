// (#42) tools/test/autocalccheck.py's run: made-up game data (argv[1]) read by the game's own gameLoad, which works out
// the autocalc NPCs' spells (NPCs alike share one working out, mwworld/esmstore.cpp) with GameData::autoCalcSpells (the
// magicka test first, mwmechanics/autocalcspell.cpp). Printed for each autocalc NPC: its spells and combat spells after
// the load, and the spells the pick before #42 makes for it (autocalc_before42.cpp); then the player's pick both ways
// for many made-up stats; then the time of each way
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "mwworld/esmstore.hpp"
#include "components/debug/debuglog.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }
std::vector<std::string> oldAutoCalcSpells(const GameData& self, const int* attributes, const int* skills, bool player,
	const RaceDef* race);

template <class T> static std::string join(const std::vector<T>& v)
{
	std::string out;
	for (auto& s : v)
		out += std::string(s.c_str()) + ",";
	return out;
}

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	logInit();                 // (in NATIVE_SD: the load's line, how many were worked out)
	GameData g;
	if (!gameLoad(g, argv[1]))
	{
		printf("FAIL gameLoad\n");
		return 1;
	}
	int npcs = 0;
	for (const ActorDef& a : g.actors)
	{
		if (!a.autocalc || a.creature)
			continue;
		npcs++;
		const auto old = oldAutoCalcSpells(g, a.attributes, a.skills, false, g.raceOf(a.race.c_str()));
		printf("npc %s|%s|%s|%s\n", a.id.c_str(), join(a.spells).c_str(), join(a.combatSpells).c_str(), join(old).c_str());
	}
	// the player's pick (character creation), made-up stats
	srand(11);
	int playerDiffer = 0, playerPicks = 0;
	for (int k = 0; k < 3000; k++)
	{
		int at[8], sk[27];
		for (int& v : at)
			v = 20 + rand() % 90;
		for (int& v : sk)
			v = 5 + rand() % 95;
		const RaceDef* race = g.races.empty() ? nullptr : &g.races[k % g.races.size()];
		const auto a = g.autoCalcSpells(at, sk, true, race), b = oldAutoCalcSpells(g, at, sk, true, race);
		playerDiffer += a != b;
		playerPicks += (int)a.size();
	}
	printf("player picks %d differ %d\n", playerPicks, playerDiffer);
	// the time: every NPC worked out the way before #42, then the new way one by one
	auto time = [&](bool before) {
		auto t0 = std::chrono::steady_clock::now();
		size_t n = 0;
		for (int round = 0; round < 3; round++)
			for (const ActorDef& a : g.actors)
				if (a.autocalc && !a.creature)
					n += (before ? oldAutoCalcSpells(g, a.attributes, a.skills, false, g.raceOf(a.race.c_str()))
						: g.autoCalcSpells(a.attributes, a.skills, false, g.raceOf(a.race.c_str()))).size();
		return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 3 + n * 0.0;
	};
	printf("npcs %d ms before %.2f now one by one %.2f\n", npcs, time(true), time(false));
	return 0;
}
