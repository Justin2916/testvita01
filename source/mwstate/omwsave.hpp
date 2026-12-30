#pragma once

// OpenMW's own saves (.omwsave, its format 37: version 0.49 and what is near it, and format 16: 0.48), read as they are: they
// show in the Load lists beside the game's, and one that is picked becomes, in memory, what a save of ours holds
// (World::applySave goes on from there). Nothing is ever written to them or beside them. What doesn't come across: what
// plugins the data wasn't converted with added, running spells, creatures from levelled lists (the spots roll their own
// again). (The map's fog indoors does from #39: World::mapFogOpenmw)
#include <string>
#include <vector>

struct cJSON;
struct World;

// Where the OpenMW port on the same console keeps them: a folder for each character
static const char* const kOmwSaveDir = "ux0:data/openmw/saves";
// ... and those copied here by hand, from OpenMW on a computer: in the folder itself, or a character's in one of their own
static const char* const kOmwSavesCopied = "ux0:data/vitawind/saves";

bool omwIs(const std::string& path);
// Every one there is, unsorted
std::vector<std::string> omwSaves();
// Its head: whose, where, how far on. False: not one this reads
struct OmwHead { std::string name, place, what; int level = 0, day = 0; float hour = 0.0f; unsigned long long time = 0; };
bool omwHead(const std::string& path, OmwHead& out);
// The converted cell's file the player stands in ("" when it won't read)
std::string omwCell(const std::string& path);
// The whole of it as a version 1 save of the game's; nullptr when it won't read (the log says why). Needs the game's records
// loaded, and refnums.bin beside the data (tools/convert/refnums.py)
cJSON* omwConvert(World& w, const std::string& path);
// Why the last one wouldn't convert, for the title screen ("" when it did), and how many things of mods' it left out
extern std::string g_omwProblem;
extern int g_omwLeftOut;
// (#39) An OpenMW fog picture's alpha, from the top row (8-bit RGBA or grey and alpha PNGs alone): false for any other
bool omwPngAlpha(const unsigned char* p, unsigned n, int& width, int& height, std::vector<unsigned char>& alpha);
