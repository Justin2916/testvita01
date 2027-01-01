#pragma once
// The attack on sight's fight term (OpenMW's getFightTerm / isAggressive), apart from the game: Session::fightTermOf
// works it out with these, and tools/test/fightterm_check.py compares the shortcut below with it over every input
#include <cmath>

// The game settings it reads (iFightDistanceBase, fFightDistanceMultiplier, fFightDispMult, iWerewolfFightMod)
struct FightTermSettings
{
	float distanceBase = 20.0f, distanceMult = 0.005f, dispMult = 0.2f, werewolfMod = 100.0f;
};

// Fight + int(iFightDistanceBase - fFightDistanceMultiplier x distance + (50 - disposition) x fFightDispMult), a
// creature counting no disposition; a person iWerewolfFightMod more while the player is a werewolf or known as one
inline int fightTerm(const FightTermSettings& s, int fight, float distance, bool creature, int disposition, bool werewolf)
{
	float bias = s.distanceBase - s.distanceMult * distance;
	if (!creature)
		bias += (50.0f - disposition) * s.dispMult;
	int term = fight + (int)bias;
	if (!creature && werewolf)
		term += (int)s.werewolfMod;
	return term;
}

// A person's term can't reach 100 whatever their disposition: worked out as above with the most the disposition
// could add, (50 - 0) x fFightDispMult or (50 - 100) x it, whichever is more (the disposition is 0 to 100), at the real
// distance, and a point to spare (rounding). Then the costly disposition needn't be looked up: the answer is no either
// way. False whenever unsure (a setting or the Fight not an ordinary number): the full term is worked out
inline bool fightTermShort(const FightTermSettings& s, int fight, float distance, bool werewolf)
{
	const float bias = s.distanceBase - s.distanceMult * distance;
	const float worst = bias + 50.0f * fabsf(s.dispMult);
	if (!(fabsf(worst) < 1.0e6f) || !(fabsf(s.werewolfMod) < 1.0e6f) || fight > 1000000 || fight < -1000000)
		return false;
	const int term = fight + (int)worst + (werewolf ? (int)s.werewolfMod : 0);
	return term + 1 < 100;
}

// The people's loop's looks at it (Session::fightReaches100), told every ten seconds with the AI's lines (combat.cpp):
// creatures and people looked at, people the shortcut answered, and with ux0:data/vitawind/fightcheck (g_fightCheck)
// how many of those had the full sum worked out too and how many it disagreed with. (#40) And of those that would attack
// on sight, how many were sure they couldn't fight the player there before their line of sight was traced (none traced)
struct FightCheckCounts
{
	unsigned looked = 0, people = 0, skipped = 0, compared = 0, disagreed = 0;
	unsigned wouldAttack = 0, noSightNeeded = 0;
	// (#40, with fightcheck: the side check from the list of those fighting held against the walk over every loaded actor)
	unsigned sidesCompared = 0, sidesDisagreed = 0;
	// (... and a ray told it passes by a cell's collision walked all the same: mwphysics/physicssystem.cpp)
	unsigned raysCompared = 0, raysDisagreed = 0;
};
extern bool g_fightCheck;
extern FightCheckCounts g_fightCounts;
