// (#36) The game's own water rule for creatures (source/mwmechanics/canfight.hpp), over every movement flag a creature's
// record can carry (all 256: a mod's creature can have any) and every place the player can be: one line each,
// "flags reach wading swimming onwater answer", for tools/test/canfight_check.py to hold against OpenMW's rule
#include "mwmechanics/canfight.hpp"

#include <cstdio>

int main()
{
	for (unsigned flags = 0; flags < 256; flags++)
		for (int reach = 0; reach < 2; reach++)
			// the player: on dry land, wading, swimming, or standing on the water (Water Walking)
			for (int where = 0; where < 4; where++)
			{
				CanFightIn in;
				in.flags = flags;
				in.inReachAndSight = reach != 0;
				in.playerWading = where == 1 || where == 2;
				in.playerSwimming = where == 2;
				in.playerOnWater = where == 3;
				printf("%u %d %d %d %d %d\n", flags, reach, in.playerWading, in.playerSwimming, in.playerOnWater,
					canFightHere(in) ? 1 : 0);
			}
	// (#37) the converter's flags: with 0x80 (written from #37) as they are; without (#36's), none read as walking
	for (unsigned flags = 0; flags < 256; flags++)
		printf("moveflags %u %u\n", flags, creatureMoveFlags(flags));
	return 0;
}
