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
// (OpenMW's levitation rule, one that can't fly giving up on a player levitating well above it, is not this one's)
struct CanFightIn
{
	unsigned flags = 0;            // the creature's movement flags
	bool inReachAndSight = false;  // the player within its attack's reach, height too, and in its line of sight
	bool playerWading = false;     // the player a quarter of their height in the water
	bool playerSwimming = false;   // ... nine tenths
	bool playerOnWater = false;    // standing on the water's surface (Water Walking)
};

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

inline bool canFightHere(const CanFightIn& in)
{
	if (creatureMovesOnlyBy(in.flags, 0x10u))
		return in.playerWading || in.inReachAndSight;
	if (in.inReachAndSight)
		return true;
	const bool onlyWalks = creatureMovesOnlyBy(in.flags, 0x40u), onlyFlies = creatureMovesOnlyBy(in.flags, 0x20u);
	if (onlyWalks && in.playerOnWater)
		return false;
	if ((onlyFlies || onlyWalks) && in.playerSwimming)
		return false;
	return true;
}
