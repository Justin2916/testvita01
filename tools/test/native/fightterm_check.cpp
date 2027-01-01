// The attack on sight's shortcut (source/mwmechanics/fightterm.hpp: fightTermShort) against the full sum (fightTerm),
// over every input: whenever the shortcut says a person can't reach 100, no disposition 0 to 100 may reach it.
// Also: the full sum is the one the game used before #34 (Session::fightTermOf as it was), for every input.
// Built and run by tools/test/fightterm_check.py (several compilers and settings); exit 0 when all hold
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

#include "mwmechanics/fightterm.hpp"

bool g_fightCheck = false;
FightCheckCounts g_fightCounts;

// Session::fightTermOf before #34, the game's settings and the record's values passed in
static int fightTermBefore34(float distanceBase, float distanceMult, float dispMult, float werewolfMod, int fightValue,
	float distance, bool creature, int disposition, bool werewolf)
{
	float bias = distanceBase - distanceMult * distance;
	if (!creature)
		bias += (50.0f - disposition) * dispMult;
	int fight = fightValue + (int)bias;
	if (!creature)
	{
		if (werewolf)
			fight += (int)werewolfMod;
	}
	return fight;
}

int main()
{
	const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
	// The game's own settings, then a mod's: other numbers, zero, negative (a distance bonus that grows, a disposition
	// that works the other way), tiny, huge, not numbers
	std::vector<FightTermSettings> sets = {
		{ 20.0f, 0.005f, 0.2f, 100.0f },
		{ 0.0f, 0.0f, 0.0f, 0.0f },
		{ 40.0f, 0.001f, 0.5f, 50.0f },
		{ 20.0f, 0.005f, -0.2f, 100.0f },
		{ 20.0f, -0.005f, 0.2f, 100.0f },
		{ -50.0f, 0.01f, 2.0f, -100.0f },
		{ 20.0f, 0.005f, 1.0e-7f, 100.0f },
		{ 0.1f, 0.3f, 1.0f / 3.0f, 0.7f },
		{ 99.0f, 0.0f, 0.02f, 1.0f },
		{ 20.0f, 0.005f, 0.2f, 1.0e7f },
		{ 1.0e7f, 0.005f, 0.2f, 100.0f },
		{ 20.0f, 0.005f, nan, 100.0f },
		{ nan, 0.005f, 0.2f, 100.0f },
		{ 20.0f, inf, 0.2f, 100.0f },
		{ 20.0f, 0.005f, inf, 100.0f },
		{ 20.0f, 0.005f, 0.2f, nan },
	};
	std::vector<float> distances;
	for (int d = 0; d <= 5000; d++)
		distances.push_back((float)d);
	for (int d = 5001; d <= 20000; d += 7)
		distances.push_back((float)d);
	srand(34);
	for (int k = 0; k < 2000; k++)
		distances.push_back((float)rand() / RAND_MAX * 20000.0f);
	for (float d : { 3999.9f, 4000.0f, 4000.1f, 1999.99f, 0.0001f, 1.0e9f, -1.0f })
		distances.push_back(d);
	std::vector<int> fights;
	for (int f = -5; f <= 160; f++)
		fights.push_back(f);
	for (int f : { 200, 255, 1000, 999999, 1000001, -1000001 })
		fights.push_back(f);

	unsigned long long shortcuts = 0, looked = 0, bad = 0, refactor = 0;
	for (size_t si = 0; si < sets.size(); si++)
	{
		const FightTermSettings& s = sets[si];
		for (int were = 0; were < 2; were++)
			for (int fight : fights)
				for (size_t di = 0; di < distances.size(); di++)
				{
					const float distance = distances[di];
					looked++;
					const bool big = fight > 1000000 || fight < -1000000;
					// (the sum before #34 and now: the same for people and creatures, wherever it is a number; every 13th
					// distance and the odd ones at the end, every disposition)
					if (!big && std::isfinite(s.distanceBase) && std::isfinite(s.distanceMult) && fabsf(s.distanceBase) < 1.0e6f
						&& fabsf(s.distanceMult * distance) < 1.0e6f && (di % 13 == 0 || di + 7 >= distances.size()))
						for (int creature = 0; creature < 2; creature++)
							for (int disp = 0; disp <= 100; disp += creature ? 101 : 1)
							{
								if (!creature && !(fabsf((50.0f - disp) * s.dispMult) < 1.0e6f && fabsf(s.werewolfMod) < 1.0e6f))
									continue;
								const int now = fightTerm(s, fight, distance, creature, disp, were);
								const int before = fightTermBefore34(s.distanceBase, s.distanceMult, s.dispMult, s.werewolfMod, fight,
									distance, creature, disp, were);
								if (now != before && refactor++ < 10)
									printf("REFACTOR: set %zu fight %d distance %g creature %d disposition %d werewolf %d: now %d, before %d\n",
										si, fight, distance, creature, disp, were, now, before);
							}
					if (!fightTermShort(s, fight, distance, were))
						continue;
					shortcuts++;
					for (int disp = 0; disp <= 100; disp++)
					{
						const int full = fightTerm(s, fight, distance, false, disp, were);
						if (full >= 100)
						{
							if (bad++ < 20)
								printf("DISAGREE: set %zu (%g %g %g %g) fight %d distance %.4f disposition %d werewolf %d: "
									"the shortcut says no, the full sum is %d\n", si, s.distanceBase, s.distanceMult, s.dispMult,
									s.werewolfMod, fight, distance, disp, were, full);
							break;
						}
					}
				}
	}
	// How much it answers with the game's own settings (a guide: who it covers depends on the people's Fight)
	const FightTermSettings def;
	printf("the game's settings, not a werewolf: answered without the disposition for Fight up to");
	for (float d : { 0.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f })
	{
		int top = -1000;
		for (int f = -5; f <= 160; f++)
			if (fightTermShort(def, f, d, false))
				top = f;
		printf(" %d at %.0f units%s", top, d, d == 4000.0f ? "\n" : ",");
	}
	printf("%llu inputs looked at, %llu answered by the shortcut; %llu disagreements, %llu differences from the sum before #34\n",
		looked, shortcuts, bad, refactor);
	if (bad || refactor)
	{
		printf("FAIL\n");
		return 1;
	}
	printf("PASS\n");
	return 0;
}
