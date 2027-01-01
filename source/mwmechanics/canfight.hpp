#pragma once
// (#36) Whether a creature can fight the player where the player is: OpenMW's canFight (aicombataction.cpp) for the
// water, apart from the game, so tools/test/canfight_check.py can hold it against OpenMW's own rule over every
// creature's movement flags (a mod's creature has whatever flags its maker gave it). combat.cpp's creatureCanFight
// asks it, with what the world says of the player.
//
// A creature's movement flags (its record's): 0x01 walks on two legs, 0x10 swims, 0x20 flies, 0x40 walks. OpenMW
// counts one on two legs as able to swim and to walk too (Creature::canSwim, canWalk). "Pure": only the one way.
//  - Only swims (a slaughterfish, a dreugh): only a player wading, a quarter of their height in the water, or (this
//    engine's rule since #27, kept as it was) one in its reach and in its sight.
//  - Any other: in its reach and in its sight, it can.
//  - Else, only walks (a guar, a kagouti, a rat): not a player walking on the water (Water Walking).
//  - Else, only flies or only walks (a cliff racer; a guar again): not a player swimming, nine tenths under.
//  - Else it can: one that swims too, or walks on two legs, follows the player into the water.
//  - (#40) Then, one that walks on two legs or can't fly: not a player levitating out of its reach, above it and above
//    the land (OpenMW's levitation rule, outdoors: the caller works out the heights). A person is one that walks on two
//    legs, swims and walks (kPersonMoveFlags: OpenMW's Npc::isBipedal, canSwim, canWalk), so only this rule holds a
//    person back. A creature that only swims gives up on such a player too when wading is all that kept it fighting.
struct CanFightIn
{
	unsigned flags = 0;            // the creature's movement flags
	bool inReachAndSight = false;  // the player within its attack's reach, height too, and in its line of sight
	bool playerWading = false;     // the player a quarter of their height in the water
	bool playerSwimming = false;   // ... nine tenths
	bool playerOnWater = false;    // standing on the water's surface (Water Walking)
	bool playerLevitatingOutOfReach = false;   // (#40) levitating, outdoors, its attack's reach over it and over the land
};

static const unsigned kPersonMoveFlags = 0x51u;   // (#40) a person, as canFightHere counts one

// (#37) The flags as the converter left them. From #37 it writes them for every creature, with 0x80 to say so: those are
// taken as they are. Up to #36 it wrote them only for a creature that swims, flies or walks on two legs, so one that only
// walks (a guar, a kagouti, a nix-hound) came with none, and #36 let it follow a swimming player: in a game converted
// then, none at all is read as walking (the one way left out; a creature with no way of moving at all reads so too,
// until it is converted again). tools/test/actordata_check.py: from the record to this rule
inline unsigned creatureMoveFlags(unsigned recorded)
{
	if (recorded & 0x80u)
		return recorded & 0x71u;
	return (recorded & 0x71u) ? recorded : 0x40u;
}

inline bool creatureMovesOnlyBy(unsigned flags, unsigned way)
{
	return (flags & 0x71u) == way;
}

// (#40) Whether the levitation rule holds it back at all: one that walks on two legs, or can't fly (OpenMW's
// isBipedal || !canFly)
inline bool levitationRuleHolds(unsigned flags)
{
	return (flags & 0x01u) || !(flags & 0x20u);
}

inline bool canFightHere(const CanFightIn& in)
{
	const bool levitatingAway = in.playerLevitatingOutOfReach && levitationRuleHolds(in.flags);
	if (creatureMovesOnlyBy(in.flags, 0x10u))
		return in.inReachAndSight || (in.playerWading && !levitatingAway);
	if (in.inReachAndSight)
		return true;
	const bool onlyWalks = creatureMovesOnlyBy(in.flags, 0x40u), onlyFlies = creatureMovesOnlyBy(in.flags, 0x20u);
	if (onlyWalks && in.playerOnWater)
		return false;
	if ((onlyFlies || onlyWalks) && in.playerSwimming)
		return false;
	if (levitatingAway)
		return false;
	return true;
}
