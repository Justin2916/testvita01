// (#37) The game's side of tools/test/actordata_check.py: the creatures of a converted game.json read as the game reads
// them (mwworld/esmstore.cpp: a.afloat = (u8)num(it, "afloat"), num as mwworld/esmhelpers.hpp's, a missing number 0),
// then its water rule (mwmechanics/canfight.hpp) for every place the player can be. One line each:
// "id reach wading swimming onwater answer"
#include "mwmechanics/canfight.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

#include "extern/cjson/cJSON.h"

// (mwworld/esmhelpers.hpp's, word for word: that header needs the script tree's types)
static inline double num(const cJSON* obj, const char* key, double fallback = 0.0)
{
	const cJSON* v = cJSON_GetObjectItemCaseSensitive(obj, key);
	return cJSON_IsNumber(v) ? v->valuedouble : fallback;
}

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	FILE* f = fopen(argv[1], "rb");
	if (!f)
		return 2;
	std::string text;
	char buf[4096];
	for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;)
		text.append(buf, n);
	fclose(f);
	cJSON* root = cJSON_Parse(text.c_str());
	const cJSON* actors = cJSON_GetObjectItemCaseSensitive(root, "actors");
	if (!cJSON_IsArray(actors))
		return 2;
	const cJSON* it;
	cJSON_ArrayForEach(it, actors)
	{
		const cJSON* id = cJSON_GetObjectItemCaseSensitive(it, "id");
		const unsigned char afloat = (unsigned char)num(it, "afloat");
		for (int reach = 0; reach < 2; reach++)
			for (int where = 0; where < 4; where++)
			{
				CanFightIn in;
				in.flags = creatureMoveFlags(afloat);        // (as mwmechanics/combat.cpp creatureCanFight)
				in.inReachAndSight = reach != 0;
				in.playerWading = where == 1 || where == 2;
				in.playerSwimming = where == 2;
				in.playerOnWater = where == 3;
				printf("%s %d %d %d %d %d\n", id->valuestring, reach, in.playerWading, in.playerSwimming, in.playerOnWater,
					canFightHere(in) ? 1 : 0);
			}
	}
	cJSON_Delete(root);
	return 0;
}
