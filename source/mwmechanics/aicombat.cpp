// AI combat: an NPC or creature fighting (moves, ranged attacks, fleeing)
#include "components/debug/measure.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unordered_map>

#include "components/debug/debuglog.hpp"
#include "platform/sys.hpp"
#include "mwmechanics/canfight.hpp"
#include "mwmechanics/movingtarget.hpp"
#include "mwbase/session.hpp"
#include "mwmechanics/combathelpers.hpp"

static const float kArcherMinRange = 350.0f, kArcherMaxRange = 1600.0f;

// Their bow / crossbow / thrown weapon lets go at the player
void Session::npcFire(int ri)
{
	Ref& r = w.refs[ri];
	const Object* wpn = w.game.object(r.weapon);
	if (!wpn || r.ammo <= 0)
		return;
	r.ammo--;
	// (a thrown one leaves what it carries: the sphere archers' script counts its darts with GetItemCount and tops
	// them up. Arrows and bolts stay as they were, the archers' fights in the quest runs unchanged)
	if (wpn->subtype == WEAP_THROWN)
		w.refRemoveItem(r, r.weapon.str(), 1);
	float from[3] = { r.pos[0] + sinf(r.rot[2]) * 30.0f, r.pos[1] + cosf(r.rot[2]) * 30.0f, r.pos[2] + 110.0f };
	float to[3] = { w.player.feet[0], w.player.feet[1], w.player.feet[2] + 90.0f };
	float d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	// Aim wobbles less the better their Marksman
	float err = (100 - w.actorSkill(ri, SKILL_MARKSMAN)) * 0.0015f;
	for (int k = 0; k < 3; k++)
		d[k] = d[k] / len + (frand() - 0.5f) * err;
	const std::string& ammo = wpn->subtype == WEAP_THROWN ? r.weapon : r.ammoId;
	// (the player's rule: fProjectileMinSpeed .. MaxSpeed, or fThrownWeaponMin .. MaxSpeed, by the draw)
	bool thrown = wpn->subtype == WEAP_THROWN;
	float draw = 0.6f + 0.4f * frand();
	float lo = thrown ? w.game.gmstf("fthrownweaponminspeed", 300.0f) : w.game.gmstf("fprojectileminspeed", 400.0f);
	float hi = thrown ? w.game.gmstf("fthrownweaponmaxspeed", 1000.0f) : w.game.gmstf("fprojectilemaxspeed", 3000.0f);
	fireProjectile(ri, from, d, lo + (hi - lo) * draw, ammo, r.weapon, draw, "");
	playSound(ri, wpn->subtype == WEAP_CROSSBOW ? "crossbowShoot" : wpn->subtype == WEAP_BOW ? "bowShoot" : "SwishM");
}

// Combat moves (OpenMW's AiCombatStorage::startCombatMove, looked at each reaction, 0.25 s, while ready to attack).
// People and two-legged creatures fighting hand to hand step aside: 0.2 s when the foe has come more than 45 degrees
// round (`facing`: the turn still to make toward it), else a quarter of the time within reach of the foe's weapon,
// 0.1 - 0.2 s, left or right. A ranged fighter backs away from a foe holding no ranged weapon within 1.5 x its
// reach (npcStep keeps it off a drop and out of walls, as OpenMW's rays behind it). Both at run speed (a fight runs)
bool Session::combatMove(int ri, Cell& cell, float dist, float facing, bool ranged, const Object* foeWeapon, float dt)
{
	Ref& r = w.refs[ri];
	const ActorDef& def = w.game.actors[r.actor];
	Actor* a = w.actorOf(ri);
	float foeReach = meleeReach(w, foeWeapon, false) + actorHalfLength(ri) + kPlayerHalfLength;
	r.combatReact -= dt;
	if (r.combatReact <= 0.0f)
	{
		r.combatReact = 0.25f;
		if (r.sideStep != 0)
			r.sideTimer = 0.1f + 0.1f * frand();
		else if ((!def.creature || (def.afloat & 1)) && !ranged)
		{
			float len = fabsf(facing) > 0.785398f ? 0.2f : dist <= foeReach && frand() < 0.25f ? 0.1f + 0.1f * frand() : 0.0f;
			if (len > 0.0f)
			{
				r.sideStep = rand() % 2 ? 1 : -1;
				r.sideTimer = len;
				r.sideSteps++;
			}
		}
		r.backingUp = ranged && !(foeWeapon && isRanged(foeWeapon)) && dist <= foeReach * 1.5f && !(a && a->swimming);
	}
	if (r.sideStep != 0 && (r.sideTimer -= dt) <= 0.0f)
		r.sideStep = 0;
	if (r.sideStep == 0)
	{
		r.sideMax = fmaxf(r.sideMax, r.sideRun);
		r.sideRun = 0.0f;
	}
	float fx = sinf(r.rot[2]), fy = cosf(r.rot[2]);
	const char* group = nullptr;
	if (r.backingUp && npcStep(ri, cell, -fx, -fy, actorRunSpeed(ri) * dt))
		group = "RunBack";
	// (OpenMW's Actor::getCurrentSpeed: strafing, a quarter slower)
	else if (r.sideStep != 0 && npcStep(ri, cell, fy * r.sideStep, -fx * r.sideStep, actorRunSpeed(ri) * dt * 0.75f))
	{
		r.sideRun += actorRunSpeed(ri) * dt * 0.75f;
		group = r.sideStep > 0 ? "RunRight" : "RunLeft";
	}
	if (!group)
		return false;
	if (a && (a->mode == ANIM_LOOP || a->mode == ANIM_IDLE))
	{
		ActorSet& set = *w.actorsOf(ri);
		if (!actorPlay(set, *a, group, ANIM_LOOP))
			actorPlay(set, *a, stanceGroup(set, *a, "RunForward", w.game.object(r.weapon)).c_str(), ANIM_LOOP);
	}
	return true;
}

// (#37) The blow log, a measurement only: each melee blow an enemy aims at the player, how it ended (landed, the dice missed,
// out of reach, too high or low, not facing the player) and the time since that enemy's last; every 10 s of play
// with blows a summary line ("combat: enemy blows ..."), and a line for each ("combat: blow ...": #37 with
// ux0:data/vitawind/blowlog present, always from #38). For the comparison with OpenMW's timing; nothing here changes what
// happens
static void blowNote(World& w, int ri, const Object* wpn, int how, float dist, float reach, float dz, float level, float chance)
{
	static int s_each = -1;
	static int s_count[5] = {};
	static float s_cycleSum = 0.0f, s_since = -1.0f;
	static int s_cycles = 0;
	static std::unordered_map<int, float> s_last;
	static const char* const kHow[5] = { "landed", "the dice missed", "out of reach", "too high or low", "not facing" };
	if (g_measureQuiet)
		return;
	MeasureScope cost(MEASURE_BLOWS);
	if (s_each < 0)
		s_each = 1;
	const Ref& r = w.refs[ri];
	auto it = s_last.find(ri);
	const float since = it != s_last.end() && w.time > it->second && w.time - it->second < 30.0f ? w.time - it->second : -1.0f;
	s_last[ri] = w.time;
	s_count[how]++;
	if (since > 0.0f)
		s_cycleSum += since, s_cycles++;
	if (s_each)
		logf("combat: blow %s (%s, speed %.2f): %s; %.0f apart (reach %.0f), %.0f above (within %.0f)%s%s", r.id.c_str(),
			wpn ? wpn->id.c_str() : "no weapon", wpn ? wpn->speed : 1.0f, kHow[how], dist, reach, dz, level,
			chance >= 0.0f ? (", chance " + std::to_string((int)chance) + "%").c_str() : "",
			since > 0.0f ? (", " + std::to_string((int)(since * 1000.0f)) + " ms after its last").c_str() : "");
	if (s_since < 0.0f || w.time < s_since)
		s_since = w.time;
	if (w.time - s_since >= 10.0f)
	{
		int n = 0;
		for (int c : s_count)
			n += c;
		logf("combat: enemy blows in %.0f s: %d (landed %d, the dice missed %d, out of reach %d, too high or low %d, not "
			"facing %d); one enemy's blows %.2f s apart on average", w.time - s_since, n, s_count[0], s_count[1], s_count[2],
			s_count[3], s_count[4], s_cycles ? s_cycleSum / s_cycles : 0.0f);
		memset(s_count, 0, sizeof(s_count));
		s_cycleSum = 0.0f, s_cycles = 0, s_since = w.time;
		if (s_last.size() > 256)
			s_last.clear();
	}
}

// (#40: a part of a fight's time, timed while it lasts in the frames the AI's parts are timed: combatPartTicks)
struct CombatPartTimer
{
	u64* into;
	u64 from;
	CombatPartTimer(bool on, u64& ticks) : into(on ? &ticks : nullptr), from(on ? sysTick() : 0) {}
	CombatPartTimer(const CombatPartTimer&) = delete;           // (made in place: counted once)
	~CombatPartTimer()
	{
		if (into)
			*into += sysTick() - from;
	}
};

// (#40) A blow just begun: its timing. OpenMW plays an NPC's or a creature's attack at the speed of the weapon it holds
// out (CharacterController's weapSpeed, the follow-through too: a dagger's 2.5 swings two and a half times as fast as a
// 1.0 longsword, a 0.9 war axe a little slower; fists and a creature's own attacks 1). It played at 1 whatever the
// weapon. windup and length come in as the group's at 1 and leave at that speed. The pause before the next blow is
// OpenMW's attack cooldown: fCombatDelayNPC (fCombatDelayCreature) + 0.01 x a roll of 0..99, at most that + 0.9, set
// when a blow starts and counted down by the AI's reaction time (0.25 s), a reaction at a time once the blow is over;
// the next blow starts at the reaction after it runs out. Ours has no reaction ticks: the blow ends at a random point
// between two. It was the blow's length + 0.4 + up to 0.8 / the speed (about the same, 0.8 s on average, at speed 1,
// but the weapon's speed went into the pause, not the swing). Returns the time to the next blow (Ref::attackTimer)
float Session::blowTiming(int ri, Actor* a, const Object* wpn, float& windup, float& length)
{
	// (a weapon with no speed in its record: 1. OpenMW's would stand still: none in the game's own data)
	const float speed = wpn && wpn->recType == REC_WEAP && wpn->speed > 0.0f ? wpn->speed : 1.0f;
	if (a)
		a->playRate = speed;
	windup /= speed;
	length /= speed;
	const bool creature = w.refs[ri].actor >= 0 && w.game.actors[w.refs[ri].actor].creature;
	const float base = w.game.gmstf(creature ? "fcombatdelaycreature" : "fcombatdelaynpc", 0.1f);
	const float roll = (float)(rand() % 100);
	int reactions = 0;
	for (float cooldown = fminf(base + 0.01f * roll, base + 0.9f); cooldown > 0.0f; cooldown -= kAiReactionTime)
		reactions++;                   // (as OpenMW counts it down, a float at a time)
	return length + ((float)reactions + frand()) * kAiReactionTime;
}

// (#41, #7) A blow just begun, its group playing from its start: OpenMW's AI wind-up. AiCombat rolls the blow's strength
// as it starts (0..1) and holds the attack while the wind-up, how far the group has got from its "min attack" mark to its
// "max attack" mark, is short of it (AiCombatStorage::updateAttack). Let go, the character controller plays on from the
// "max attack" mark toward the hit, a weaker blow skipping that share (1 - strength) of the way to the "min hit" mark,
// and the blow's strength is the wind-up it was let go at (CharacterController::prepareHit). So a harder blow is held
// longer and lands later; ours landed every blow after the same wind-up. The marks come with the group as its "W" group
// (tools/convert/actors.py: start = min attack, loop start = max attack, loop stop = min hit, stop = hit). Without them
// (a creature's own attacks, which OpenMW plays through; data converted before #41) there is no wind-up and OpenMW's
// strength, rolled as the blow lands, is 0.1 + a roll, at most 1. A blow that misses, or meets nobody, follows through
// as the weakest (OpenMW's prepareHit: strength 0 when evaluateHit fails). windup, length: the group's at speed 1, to the hit and to its end, both
// shortened by the skip; releaseIn: the time to the letting go at speed 1 (-1: none). (OpenMW lets go on the first frame
// the wind-up reaches the strength: a frame later at most)
void Session::blowWindup(int ri, const ActorSet& set, const Actor& a, float& windup, float& length, float& releaseIn)
{
	Ref& r = w.refs[ri];
	r.releaseAt = -1.0f;
	r.releaseGroup = -1;
	releaseIn = -1.0f;
	const Skeleton& sk = actorSkeleton(set, a.skeleton);
	int k = -1;
	if (a.group >= 0 && a.group < (int)sk.groups.size())
	{
		char name[24];
		snprintf(name, sizeof(name), "%.15sW", sk.groups[a.group].name);
		k = actorFindGroup(sk, name);
	}
	const AnimGroup* g = k >= 0 ? &sk.groups[a.group] : nullptr;
	const AnimGroup* m = k >= 0 ? &sk.groups[k] : nullptr;
	r.blowStrength = -1.0f;            // (none: blowStrengthNow rolls it as the blow lands, as OpenMW's prepareHit)
	if (!m || !(m->start < m->loopStart && m->loopStart <= m->stop && m->start >= g->start && m->stop <= g->stop))
		return;
	const float minAttack = m->start, maxAttack = m->loopStart, minHit = m->loopStop, hit = m->stop;
	const float strength = frand();
	const float hold = minAttack + strength * (maxAttack - minAttack);
	const float span = maxAttack <= minHit && minHit < hit ? minHit - maxAttack : hit - maxAttack;
	const float from = maxAttack + (1.0f - strength) * span;
	r.blowStrength = strength;
	r.releaseTo = from;
	r.releaseGroup = a.group;
	releaseIn = hold - g->start;
	windup = releaseIn + (hit - from);
	length -= from - hold;
}

// (#41, #7) The held wind-up let go now: its group on from where the strength says (blowWindup)
void Session::blowRelease(int ri)
{
	Ref& r = w.refs[ri];
	if (r.hitAt < 0.0f)
		r.releaseAt = -1.0f;           // (the blow called off: fleeing, a spell)
	if (r.releaseAt < 0.0f || w.time < r.releaseAt)
		return;
	r.releaseAt = -1.0f;
	Actor* a = w.actorOf(ri);
	if (a && a->group == r.releaseGroup && a->mode == ANIM_ONCE && a->time < r.releaseTo)
		a->time = r.releaseTo;
}

// (#41, #7) The strength of the blow landing now: the one its wind-up was let go at, or (none drawn) OpenMW's for a blow
// with no wind-up, 0.1 + a roll, at most 1
float Session::blowStrengthNow(int ri)
{
	Ref& r = w.refs[ri];
	const float s = r.blowStrength >= 0.0f ? r.blowStrength : fminf(1.0f, 0.1f + frand());
	r.blowStrength = -1.0f;
	return s;
}

void Session::npcCombat(int ri, float dt)
{
	Ref& r = w.refs[ri];
	const ActorDef& def = w.game.actors[r.actor];
	const Object* wpn = w.game.object(r.weapon);
	float dx = w.player.feet[0] - r.pos[0], dy = w.player.feet[1] - r.pos[1];
	float dist = sqrtf(dx * dx + dy * dy);
	auto timed = [&](int part) { return CombatPartTimer(combatTimed, combatPartTicks[part]); };
	auto sight = [&](const float* from, const float* to) {
		CombatPartTimer t = timed(CPART_SIGHT);
		return w.lineOfSight(from, to);
	};
	// (#36) A creature that can't fight the player where the player is (in the water, out of its reach: mwmechanics/
	// canfight.hpp): it backs off if it or the player has swung at the other in this fight, else gives it up (OpenMW's
	// AiCombat::attack: hitAttemptMatchesTarget either way, ActionFlee)
	bool canFight;
	{
		CombatPartTimer t = timed(CPART_CANFIGHT);
		canFight = creatureCanFight(w, ri);
	}
	// (#37: not one that only swims: it gives up, as before #36. Backing off, its flee ran it up out of the water and
	// onto the shore: nothing here keeps a fish in the water but its own way of moving)
	const bool onlySwims = def.creature && creatureMovesOnlyBy(creatureMoveFlags(def.afloat), 0x10u);
	const bool backOff = !canFight && !onlySwims && (r.swungAtPlayer || w.playerHitAttempt == ri);
	if (dist > kHostileGiveUp || playerDead || (!canFight && !backOff))
	{
		if (!canFight && !playerDead && dist <= kHostileGiveUp)
			logf("combat: %s gives up: it can't fight the player there (in the water, on it, or levitating out of its "
				"reach), and neither has swung at the other", r.id.c_str());
		r.ai = AI_IDLE;
		r.fleeing = false;
		r.swungAtPlayer = false;
		if (Actor* a = w.actorOf(ri))
			a->showWeapon = false;
		return;
	}
	Actor* a = w.actorOf(ri);
	ActorSet* set = w.actorsOf(ri);
	Cell* cell = w.cellOf(ri);
	if (!cell)
		return;

	// Knocked down: helpless until they get up (npcKnockUpdate)
	if (r.knockTimer > 0.0f)
		return;

	// Fleeing: badly hurt actors run for a while, then come back
	// OpenMW's vanillaRateFlee: Flee 100 and up always flees; else (1 - health share) x fAIFleeHealthMult + Flee x
	// fAIFleeFleeMult, plus the distance bias (iFightDistanceBase - fFightDistanceMultiplier x distance) when not 0;
	// it flees at 100 or more (the action choice is made again every second or so)
	const float fleeRating = backOff ? 100.0f : fleeRatingOf(ri, dist);
	if (!r.fleeing && fleeRating >= 100.0f)
	{
		r.fleeing = true;
		r.fleeTimer = 3.0f;
		r.fleeState = 0;
		npcSayTopic(ri, "Flee");
		r.hitAt = -1.0f;
		r.castSpell = -1;
		logf("combat: %s flees%s", r.id.c_str(),
			backOff ? " (it can't fight the player there: in the water, on it, or levitating out of its reach)" : "");
	}
	if (r.fleeing)
	{
		// the choice is made again every 3 s (OpenMW's ActionFlee cooldown): still rated 100, keep fleeing
		r.fleeTimer -= dt;
		if (r.fleeTimer <= 0.0f)
		{
			if (fleeRating >= 100.0f)
				r.fleeTimer = 3.0f;
			else
				r.fleeing = false;
		}
	}
	if (r.fleeing)
	{
		CombatPartTimer fleeTime = timed(CPART_FLEE);
		// OpenMW's AiCombat::updateFleeing: it stands until the foe, in sight, comes within the reach of the foe's
		// weapon (any distance for a bow or a throwing weapon), then runs to a path grid point picked at random among
		// those its nearest one leads to in that cell (none: away from the foe for 1 s), and stands again there or
		// once fFleeDistance away out of sight. (OpenMW also counts a spell in hand: our player has no spell stance.)
		// It ran straight away from the player, all the time, until 3000 away
		float eyeA[3] = { r.pos[0], r.pos[1], r.pos[2] + 100.0f };
		float eyeB[3] = { w.player.feet[0], w.player.feet[1], playerEyeZ(w.player) };
		bool los = w.lineOfSight(eyeA, eyeB);
		bool run = false;
		if (r.fleeState == 0 && los)
		{
			const Object* pw = playerWeapon();
			float trigger = !pw ? kCombatDistance : isRanged(pw) ? 1000.0f : fmaxf(1.0f, pw->reach) * kCombatDistance;
			if (trigger >= 1000.0f || dist - actorHalfLength(ri) - kPlayerHalfLength <= trigger)
			{
				r.fleeState = 1;
				r.fleeRun = 0.0f;
				int p0 = w.nearestPathPoint(r.pos);
				if (p0 >= 0 && !((def.afloat & 0x10) && !(def.afloat & 0x40)))
				{
					// the points p0 leads to, in its cell
					std::vector<int> seen = { p0 }, open = { p0 };
					while (!open.empty())
					{
						int p = open.back();
						open.pop_back();
						for (int q : w.pathPoints[p].links)
							if (w.pathPoints[q].cell == w.pathPoints[p0].cell && std::find(seen.begin(), seen.end(), q) == seen.end())
							{
								seen.push_back(q);
								open.push_back(q);
							}
					}
					if (seen.size() > 1)
					{
						memcpy(r.fleeDest, w.pathPoints[seen[1 + rand() % (seen.size() - 1)]].pos, sizeof(r.fleeDest));
						r.fleeState = 2;
						r.path.clear();
						r.repathTimer = 0.0f;
					}
				}
			}
		}
		if (r.fleeState == 1)
		{
			r.fleeRun += dt;
			if (r.fleeRun < 1.0f)
			{
				float ax = -dx / fmaxf(dist, 1.0f), ay = -dy / fmaxf(dist, 1.0f);
				float diff = angleDiff(atan2f(ax, ay), r.rot[2]);
				r.rot[2] += fmaxf(-kTurnSpeed * dt, fminf(kTurnSpeed * dt, diff));
				npcStep(ri, *cell, ax, ay, actorRunSpeed(ri) * dt);
				run = true;
			}
			else
				r.fleeState = 0;
		}
		else if (r.fleeState == 2)
		{
			float ex = r.fleeDest[0] - r.pos[0], ey = r.fleeDest[1] - r.pos[1];
			if ((dist > w.game.gmstf("ffleedistance", 3000.0f) && !los) || ex * ex + ey * ey < 40.0f * 40.0f)
				r.fleeState = 0;
			else
			{
				npcMoveTo(ri, r.fleeDest, actorRunSpeed(ri), dt, true);
				run = true;
			}
		}
		if (a)
		{
			if (run && !actorPlay(*set, *a, "RunForward", ANIM_LOOP))
				actorPlay(*set, *a, "WalkForward", ANIM_LOOP);
			else if (!run && a->mode == ANIM_LOOP)
				actorPlay(*set, *a, "Idle", ANIM_IDLE);
		}
		r.moved = true;
		w.syncActor(ri);
		return;
	}

	// Face the player
	float want = atan2f(dx, dy);
	float diff = angleDiff(want, r.rot[2]);
	float turn = kTurnSpeed * dt;
	r.rot[2] += fmaxf(-turn, fminf(turn, diff));
	r.moved = true;

	bool ranged = isRanged(wpn) && r.ammo > 0;
	if (wpn && isRanged(wpn) && r.ammo <= 0)
		wpn = nullptr;                                     // out of arrows: fists
	// (from the middles: the reach and both half lengths. It was fCombatDistance x 0.9 for a creature, whatever its size:
	// a guar, 120 long each way of its middle, bit with its head through the player)
	const float gap = actorHalfLength(ri) + kPlayerHalfLength, meleeAt = actorMeleeReach(w, r, wpn, def.creature);
	float reach = meleeAt + gap;
	bool attacking = r.hitAt >= 0.0f;
	float eyeA[3] = { r.pos[0], r.pos[1], r.pos[2] + 100.0f };
	float eyeB[3] = { w.player.feet[0], w.player.feet[1], playerEyeZ(w.player) };

	// A potion when one rates above its weapon (npcDrinkPotion), weighed as often as OpenMW's actors choose their next
	// action, about every blow
	r.potionTimer -= dt;
	if (!attacking && r.potionTimer <= 0.0f)
	{
		r.potionTimer = 0.75f;
		npcDrinkPotion(ri, dist);
	}

	// Spells now and then
	r.castTimer -= dt;
	if (!attacking && r.castTimer <= 0.0f && (!def.combatSpells.empty() || !def.spells.empty()))   // (a summon among its spells)
	{
		r.castTimer = 3.0f + frand() * 3.0f;
		if (sight(eyeA, eyeB))
			npcCastSpell(ri);
		attacking = r.hitAt >= 0.0f;
	}

	float keep = ranged ? kArcherMaxRange : reach * 0.9f;
	bool see = true;
	// (OpenMW's getHitContact wants line of sight for a blow too: none through a gate or a wall)
	if (!attacking && (ranged || dist <= keep))
		see = sight(eyeA, eyeB);
	// in reach only on about the same level (a player on the platform above can't be struck from below:
	// that's a chase, which stands still when it gets nowhere, not an idle that flips back each frame)
	// (one that flies or swims is in reach only within its reach up or down too, as OpenMW measures it to the target's
	// bounds: it closes in through the air or the water; a cliff racer hovered over the player's head)
	// (up or down OpenMW's isInMeleeReach counts the reach alone, not the bodies' half lengths: a netch 160 over the
	// player stayed there, its bites short)
	bool level = ranged || fabsf(w.player.feet[2] - r.pos[2]) < (zMoverTop(w, r, *cell) > -1e8f ? meleeAt : 180.0f);
	if ((dist > keep || !see || !level) && !attacking)
	{
		// Chase: straight at the player, or along the path grid around walls. Can't get any closer (a
		// ledge, a gap the grid doesn't cover): stand rather than run in place, and run again once it moves.
		r.sideStep = 0;
		r.backingUp = false;
		r.approach = true;                 // (out of range: the next time in range it walks on to 64 again)
		float was[2] = { r.pos[0], r.pos[1] };
		{
			CombatPartTimer t = timed(CPART_CHASE);
			npcMoveTo(ri, w.player.feet, actorRunSpeed(ri), dt, false);
		}
		float moved = hypotf(r.pos[0] - was[0], r.pos[1] - was[1]);
		// progress: how far it really got each second (sliding to and fro against a door or a wall, or the
		// player walking up to it, doesn't count)
		r.chaseWindow += dt;
		if (r.chaseWindow >= 1.0f)
		{
			float mx = r.pos[0] - r.chaseAnchor[0], my = r.pos[1] - r.chaseAnchor[1];
			// (getting nowhere: under 60 units a second, or under a third of its own pace for a slow one: a steam
			// centurion runs 43 a second, was judged stuck after 2 s of a chase, and idled or walked while it ran on)
			float minGain = fminf(60.0f, actorRunSpeed(ri) * 0.33f) * r.chaseWindow;
			r.chaseStill = mx * mx + my * my < minGain * minGain ? r.chaseStill + r.chaseWindow : 0.0f;
			r.chaseAnchor[0] = r.pos[0];
			r.chaseAnchor[1] = r.pos[1];
			r.chaseWindow = 0.0f;
		}
		// (stood still only while it really goes nowhere: one sliding slowly along a fence or a wall it can't get past walks,
		// over a crawl of 30 a second; it played its Idle and glided along, legs still)
		if (r.chaseStill >= 2.0f && moved <= 30.0f * dt)
		{
			if (a && a->mode == ANIM_LOOP)
				actorPlay(*set, *a, "Idle", ANIM_IDLE);
		}
		else if (r.chaseStill >= 2.0f)
		{
			if (a && (a->mode == ANIM_LOOP || a->mode == ANIM_IDLE))
				actorPlay(*set, *a, "WalkForward", ANIM_LOOP);
		}
		else if (a && !actorPlay(*set, *a, stanceGroup(*set, *a, "RunForward", wpn).c_str(), ANIM_LOOP))
			actorPlay(*set, *a, "WalkForward", ANIM_LOOP);
	}
	else
	{
		r.chaseStill = 0.0f;
		r.chaseWindow = 0.0f;
		r.chaseAnchor[0] = r.pos[0];
		r.chaseAnchor[1] = r.pos[1];
		// (OpenMW's AiCombat, in range of a melee target: it walks on at it until their bounds are within 64 (mShouldApproach),
		// blow or no blow, so a foe backing away is followed and struck; then it stands and takes its combat moves. Ours stood
		// at 0.9 x its reach and through every swing: a player walking back was out of reach when the blow fell)
		bool closing = false;
		if (attacking && dist > keep)
			r.approach = true;             // (out of range mid-swing: OpenMW's readiness is judged each frame, so it follows again)
		if (!ranged && r.approach)
		{
			if (dist - gap > 64.0f)
				closing = true;
			else
				r.approach = false;
		}
		if (closing)
		{
			r.sideStep = 0;
			r.backingUp = false;
			{
				CombatPartTimer t = timed(CPART_CHASE);
				npcMoveTo(ri, w.player.feet, actorRunSpeed(ri), dt, false);
			}
			// (mid-blow: the legs run under the swing)
			if (attacking && a && a->mode == ANIM_ONCE)
			{
				std::string run = stanceGroup(*set, *a, "RunForward", wpn);
				int lg = actorFindGroup(actorSkeleton(*set, a->skeleton), run.c_str());
				a->legGroup = lg >= 0 ? lg : actorFindGroup(actorSkeleton(*set, a->skeleton), "RunForward");
			}
			if (!attacking && a && (a->mode == ANIM_LOOP || a->mode == ANIM_IDLE)
				&& !actorPlay(*set, *a, stanceGroup(*set, *a, "RunForward", wpn).c_str(), ANIM_LOOP))
				actorPlay(*set, *a, "WalkForward", ANIM_LOOP);
		}
		else if (![&] { CombatPartTimer t = timed(CPART_MOVES); return combatMove(ri, *cell, dist, diff, ranged, playerWeapon(), dt); }()
			&& a && (a->mode == ANIM_LOOP || a->mode == ANIM_IDLE))
		{
			// ready to strike: the weapon's stance (its idles otherwise, left to run on)
			std::string idle = stanceGroup(*set, *a, "Idle", wpn);
			if (idle != "Idle")
				actorPlay(*set, *a, idle.c_str(), ANIM_LOOP);
			else if (a->mode == ANIM_LOOP)
				actorPlay(*set, *a, "Idle", ANIM_IDLE);
		}
		r.attackTimer -= dt;
		if (!attacking && r.attackTimer <= 0.0f && fabsf(diff) < 0.6f && (!ranged || dist > kArcherMinRange * 0.5f))
		{
			float windup = 0.35f, length = 1.0f;
			if (a)
				a->showWeapon = wpn != nullptr;
			if (!def.creature && rand() % 100 < (int)w.game.gmstf("ivoiceattackodds", 10.0f))
				npcSayTopic(ri, "Attack");
			const bool played = a && actorPlay(*set, *a, blowGroup(*set, *a, r, wpn).c_str(), ANIM_ONCE);
			float releaseIn = -1.0f;
			if (played)
			{
				const AnimGroup& g = actorSkeleton(*set, a->skeleton).groups[a->group];
				windup = g.loopStart - g.start;
				length = g.stop - g.start;
			}
			// (#41, #7: the wind-up held by the blow's strength, OpenMW's; a bow, a crossbow, a throw as before)
			if (played && !ranged)
				blowWindup(ri, *set, *a, windup, length, releaseIn);
			else
				r.blowStrength = -1.0f;
			r.attackTimer = blowTiming(ri, played ? a : nullptr, wpn, windup, length);
			r.hitAt = w.time + windup;
			if (releaseIn >= 0.0f)
				r.releaseAt = w.time + releaseIn / a->playRate;
			r.swungAtPlayer = true;
			r.shooting = ranged;
			r.castSpell = -1;
		}
	}
	blowRelease(ri);
	if (r.hitAt >= 0.0f && w.time >= r.hitAt)
	{
		r.hitAt = -1.0f;
		if (r.castSpell == -2)
		{
			// A summon leaves their hands (the same chance as any of their spells; Silence: none)
			r.castSpell = -1;
			auto ps = pendingSummon.find(ri);
			auto sit = ps == pendingSummon.end() ? w.game.spells.end() : w.game.spells.find(ps->second);
			if (ps != pendingSummon.end())
				pendingSummon.erase(ps);
			if (sit != w.game.spells.end())
			{
				const SpellDef& sp = sit->second;
				static const int kSchoolSkill[6] = { 11, 13, 10, 12, 14, 15 };
				float chance = sp.type == 5 ? 100.0f : (w.actorSkill(ri, kSchoolSkill[spellSchool(sp)]) * 2.0f + w.actorAttribute(ri, ATTR_WILLPOWER) / 5.0f
					+ w.actorAttribute(ri, ATTR_LUCK) / 10.0f - sp.cost - w.actorEffect(ri, 48)) * fatigueTerm(r.fatigue, r.fatigueMax);
				if (w.actorEffect(ri, 46) > 0.0f || rand() % 100 >= (int)chance)
				{
					playSound(ri, "Spell Failure Conjuration");
					logf("combat: %s's summon fizzles", r.id.c_str());
				}
				else
				{
					npcSummonRelease(ri, sp);
					// (the summoned creature joins the cell's actors, whose list may move: this one's actor is looked
					// up again. The old pointer's write landed in freed memory, which a mesh of another cell's actor
					// later held, and freeing it corrupted the heap: uber-imperial-cult, Daynil Farandas's scamp)
					a = w.actorOf(ri);
				}
			}
			if (a)
				a->showWeapon = wpn != nullptr;
		}
		else if (r.castSpell >= 0)
		{
			// The spell leaves their hands
			const SpellDef& sp = w.game.spells[def.combatSpells[r.castSpell]];
			r.castSpell = -1;
			static const int schoolSkill[6] = { 11, 13, 10, 12, 14, 15 };
			int school = spellSchool(sp);
			// (the player's rule, their Sound taken off before the fatigue term; Silence: no spell at all)
			float chance = sp.type == 5 ? 100.0f : (w.actorSkill(ri, schoolSkill[school]) * 2.0f + w.actorAttribute(ri, ATTR_WILLPOWER) / 5.0f
				+ w.actorAttribute(ri, ATTR_LUCK) / 10.0f - sp.cost - w.actorEffect(ri, 48)) * fatigueTerm(r.fatigue, r.fatigueMax);
			if (w.actorEffect(ri, 46) > 0.0f)
				chance = 0.0f;
			if (rand() % 100 >= (int)chance)
			{
				playSound(ri, "Spell Failure Destruction");
				logf("combat: %s's spell fizzles", r.id.c_str());
			}
			else
			{
				bool target = false;
				for (auto& e : sp.effects)
				{
					if (e.range == 0 && e.effect == 75)
						r.health = fminf(r.healthMax, r.health + (e.min + (e.max - e.min) * frand()) * (e.duration > 0 ? e.duration : 1));
					else if (e.range == 1 && dist <= kCombatDistance + gap)
						applyEffectToPlayer(e.effect == 86 ? SpellEffect{ 23, e.skill, e.attribute, e.min, e.max, e.duration, 1 } : e, sp.name, ri, (float)sp.cost,
							chance);
					else if (e.range == 2)
						target = true;
				}
				if (target)
				{
					float from[3] = { r.pos[0] + sinf(r.rot[2]) * 40.0f, r.pos[1] + cosf(r.rot[2]) * 40.0f, r.pos[2] + 110.0f };
					// (#45: ahead of a player on the move, as Morrowind and OpenMW aim it)
					const float kSpellSpeed = 1200.0f;
					const float at[3] = { eyeB[0], eyeB[1], eyeB[2] - 30.0f };
					float aim[3];
					leadTarget(r.pos, from, at, playerVel, kSpellSpeed, aim);
					float d[3] = { aim[0] - from[0], aim[1] - from[1], aim[2] - from[2] };
					float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
					for (int k = 0; k < 3; k++)
						d[k] /= len;
					fireProjectile(ri, from, d, kSpellSpeed, "", "", 1.0f, sp.id);
				}
			}
			if (a)
				a->showWeapon = wpn != nullptr;
		}
		else if (r.shooting)
		{
			r.shooting = false;
			npcFire(ri);
		}
		// (OpenMW's getHitContact: within the reach of the edges, the height apart under the reach, inside the hit cone.
		// It was 40 past the reach and 57 degrees round)
		else
		{
			// (#37: the same test, its parts kept for the blow log)
			const float dz = w.player.feet[2] - r.pos[2];
			const bool inReach = dist < reach, level = inReach && fabsf(dz) < meleeAt;
			const bool facing = level && fabsf(angleDiff(want, r.rot[2])) < hitAngle(w);
			if (facing)
				npcStrike(ri);
			else if (a)
			{
				// (#41, #7) a blow at nothing: OpenMW's evaluateHit finds nobody, the strength 0, the weakest follow-
				// through (it was a strength rolled 0..1; still rolled, and set aside, where it has no wind-up)
				blowStrengthNow(ri);
				attackFollowThrough(*set, *a, 0.0f);
			}
			blowNote(w, ri, wpn, facing ? (lastStrikeLanded ? 0 : 1) : !inReach ? 2 : !level ? 3 : 4, dist, reach, dz, meleeAt,
				facing ? lastStrikeChance : -1.0f);
		}
	}
	w.syncActor(ri);
}
