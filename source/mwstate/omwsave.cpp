// See omwsave.hpp. The records: a type, its length, two unused words, then subrecords of a type, a length and the bytes. Their
// layout was read from saves OpenMW wrote and from OpenMW's documentation of the original format they grew from (ESM3)
#include "mwstate/omwsave.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unordered_map>
#include <unordered_set>
#include <zlib.h>

#include "components/debug/debuglog.hpp"
#include "components/files/zfile.hpp"
#include "extern/cjson/cJSON.h"
#include "mwworld/worldimp.hpp"

namespace
{
struct Sub
{
	char tag[5];
	const u8* p;
	u32 n;
	bool is(const char* t) const { return memcmp(tag, t, 4) == 0; }
	int i(u32 at = 0) const { int v = 0; if (at + 4 <= n) memcpy(&v, p + at, 4); return v; }
	float f(u32 at = 0) const { float v = 0.0f; if (at + 4 <= n) memcpy(&v, p + at, 4); return v; }
	std::string text() const { return std::string((const char*)p, strnlen((const char*)p, n)); }
};
typedef std::vector<Sub> Subs;

bool next(const u8*& p, const u8* end, u32 head, char tag[5], const u8*& body, u32& n)
{
	if ((size_t)(end - p) < head)
		return false;
	memcpy(tag, p, 4);
	tag[4] = 0;
	memcpy(&n, p + 4, 4);
	if ((size_t)(end - p) - head < n)
		return false;
	body = p + head;
	p = body + n;
	return true;
}

Subs subsOf(const u8* p, u32 n)
{
	Subs out;
	const u8* end = p + n;
	Sub s;
	while (next(p, end, 8, s.tag, s.p, s.n))
		out.push_back(s);
	return out;
}

// An id, as OpenMW writes them: a kind, then a name, a number made in play, or an exterior cell's square
struct Id { std::string name; bool made = false, outside = false; int x = 0, y = 0; unsigned long long number = 0; };
Id readId(const u8* p, u32 n)
{
	Id id;
	if (n == 0)
		return id;
	// (OpenMW 0.48 and before, format 23 and below, wrote ids as their plain names, a record made in play as "$dynamic" and
	// its number: these begin with a letter where the kinds below are a byte under 32)
	if (p[0] >= 32)
	{
		id.name.assign((const char*)p, strnlen((const char*)p, n));
		if (id.name.compare(0, 8, "$dynamic") == 0 && id.name.size() > 8)
		{
			id.made = true;
			id.number = strtoull(id.name.c_str() + 8, nullptr, 10);
		}
		return id;
	}
	u32 len = 0;
	switch (p[0])
	{
	case 1:
		if (n >= 5)
			memcpy(&len, p + 1, 4);
		id.name.assign((const char*)p + 5, n >= 5 ? std::min(len, n - 5) : 0);
		break;
	case 2: id.name.assign((const char*)p + 1, n - 1); break;
	case 4:
		if (n >= 9)
			memcpy(&id.number, p + 1, 8), id.made = true;
		break;
	case 6:
		if (n >= 9)
			memcpy(&id.x, p + 1, 4), memcpy(&id.y, p + 5, 4), id.outside = true;
		break;
	default: break;
	}
	return id;
}
Id readId(const Sub& s) { return readId(s.p, s.n); }

// A cell's id at subs[k]: NAME (0.49 on), or SPAC, its name, with CIDX after it for an exterior's square (0.48 and before).
// Where the subrecords after it start; k itself when there is none there
size_t readCell(const std::vector<Sub>& subs, size_t k, Id& id)
{
	if (k >= subs.size())
		return k;
	if (subs[k].is("NAME"))
	{
		id = readId(subs[k]);
		return k + 1;
	}
	if (!subs[k].is("SPAC"))
		return k;
	id = Id();
	id.name.assign((const char*)subs[k].p, strnlen((const char*)subs[k].p, subs[k].n));
	if (k + 1 < subs.size() && subs[k + 1].is("CIDX") && subs[k + 1].n >= 8)
	{
		memcpy(&id.x, subs[k + 1].p, 4);
		memcpy(&id.y, subs[k + 1].p + 4, 4);
		id.outside = true;
		id.name.clear();
		return k + 2;
	}
	return k + 1;
}

// (#39) An OpenMW fog picture (a PNG its local map wrote: 8 bits a channel, RGBA or grey and alpha, not interlaced) as its
// alpha alone, from the top row. False for any other kind, or one that doesn't read whole
bool pngAlpha(const u8* p, u32 n, int& width, int& height, std::vector<u8>& alpha)
{
	static const u8 sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
	if (n < 8 || memcmp(p, sig, 8) != 0)
		return false;
	auto be = [](const u8* q) { return (u32)q[0] << 24 | (u32)q[1] << 16 | (u32)q[2] << 8 | q[3]; };
	std::vector<u8> packed;
	int bpp = 0;
	width = height = 0;
	for (u32 at = 8; at + 12 <= n;)
	{
		const u32 len = be(p + at);
		if (len > n - at - 12)
			return false;
		const u8* c = p + at + 8;
		if (memcmp(p + at + 4, "IHDR", 4) == 0 && len >= 13)
		{
			width = (int)be(c);
			height = (int)be(c + 4);
			bpp = c[8] != 8 || c[12] != 0 ? 0 : c[9] == 6 ? 4 : c[9] == 4 ? 2 : 0;
		}
		else if (memcmp(p + at + 4, "IDAT", 4) == 0)
			packed.insert(packed.end(), c, c + len);
		else if (memcmp(p + at + 4, "IEND", 4) == 0)
			break;
		at += 12 + len;
	}
	if (bpp == 0 || width < 1 || height < 1 || width > 256 || height > 256)
		return false;
	const size_t stride = (size_t)width * bpp;
	std::vector<u8> raw(height * (stride + 1));
	uLongf got = (uLongf)raw.size();
	if (uncompress(raw.data(), &got, packed.data(), (uLong)packed.size()) != Z_OK || got != raw.size())
		return false;
	std::vector<u8> prev(stride, 0), line(stride);
	alpha.resize((size_t)width * height);
	for (int y = 0; y < height; y++)
	{
		const u8* row = &raw[y * (stride + 1)];
		const u8 filter = row[0];
		if (filter > 4)
			return false;
		for (size_t x = 0; x < stride; x++)
		{
			const int a = x >= (size_t)bpp ? line[x - bpp] : 0, b = prev[x], c = x >= (size_t)bpp ? prev[x - bpp] : 0;
			int v = row[1 + x];
			if (filter == 1) v += a;
			else if (filter == 2) v += b;
			else if (filter == 3) v += (a + b) / 2;
			else if (filter == 4)
			{
				const int e = a + b - c, pa = abs(e - a), pb = abs(e - b), pc = abs(e - c);
				v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
			}
			line[x] = (u8)v;
		}
		for (int x = 0; x < width; x++)
			alpha[(size_t)y * width + x] = line[x * bpp + bpp - 1];
		prev.swap(line);
	}
	return true;
}

std::string lowered(std::string s)
{
	for (char& c : s)
		c = (char)tolower((unsigned char)c);
	return s;
}

// (what is made in play goes by its number: kind p a potion, s a spell, i an item)
std::string nameOf(const Id& id, char kind)
{
	if (!id.made)
		return lowered(id.name);
	char b[40];
	snprintf(b, sizeof(b), "omw_%c_%llu", kind, id.number);
	return b;
}

// The converter's file name for a cell (tools/convert/mwfiles.py safe_name, and esscells.py exterior_file)
std::string cellFile(const Id& id)
{
	char b[48];
	if (id.outside)
	{
		snprintf(b, sizeof(b), "ext_%s%d_%s%d", id.x < 0 ? "m" : "", abs(id.x), id.y < 0 ? "m" : "", abs(id.y));
		return b;
	}
	std::string s = lowered(id.name);
	for (char& c : s)
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
			c = '_';
	return s;
}

const char* const kEffects[143] = { "WaterBreathing", "SwiftSwim", "WaterWalking", "Shield", "FireShield", "LightningShield", "FrostShield",
	"Burden", "Feather", "Jump", "Levitate", "SlowFall", "Lock", "Open", "FireDamage", "ShockDamage", "FrostDamage", "DrainAttribute",
	"DrainHealth", "DrainMagicka", "DrainFatigue", "DrainSkill", "DamageAttribute", "DamageHealth", "DamageMagicka", "DamageFatigue",
	"DamageSkill", "Poison", "WeaknessToFire", "WeaknessToFrost", "WeaknessToShock", "WeaknessToMagicka", "WeaknessToCommonDisease",
	"WeaknessToBlightDisease", "WeaknessToCorprusDisease", "WeaknessToPoison", "WeaknessToNormalWeapons", "DisintegrateWeapon",
	"DisintegrateArmor", "Invisibility", "Chameleon", "Light", "Sanctuary", "NightEye", "Charm", "Paralyze", "Silence", "Blind", "Sound",
	"CalmHumanoid", "CalmCreature", "FrenzyHumanoid", "FrenzyCreature", "DemoralizeHumanoid", "DemoralizeCreature", "RallyHumanoid",
	"RallyCreature", "Dispel", "Soultrap", "Telekinesis", "Mark", "Recall", "DivineIntervention", "AlmsiviIntervention", "DetectAnimal",
	"DetectEnchantment", "DetectKey", "SpellAbsorption", "Reflect", "CureCommonDisease", "CureBlightDisease", "CureCorprusDisease",
	"CurePoison", "CureParalyzation", "RestoreAttribute", "RestoreHealth", "RestoreMagicka", "RestoreFatigue", "RestoreSkill",
	"FortifyAttribute", "FortifyHealth", "FortifyMagicka", "FortifyFatigue", "FortifySkill", "FortifyMaximumMagicka", "AbsorbAttribute",
	"AbsorbHealth", "AbsorbMagicka", "AbsorbFatigue", "AbsorbSkill", "ResistFire", "ResistFrost", "ResistShock", "ResistMagicka",
	"ResistCommonDisease", "ResistBlightDisease", "ResistCorprusDisease", "ResistPoison", "ResistNormalWeapons", "ResistParalysis",
	"RemoveCurse", "TurnUndead", "SummonScamp", "SummonClannfear", "SummonDaedroth", "SummonDremora", "SummonAncestralGhost",
	"SummonSkeletalMinion", "SummonBonewalker", "SummonGreaterBonewalker", "SummonBonelord", "SummonWingedTwilight", "SummonHunger",
	"SummonGoldenSaint", "SummonFlameAtronach", "SummonFrostAtronach", "SummonStormAtronach", "FortifyAttack", "CommandCreature",
	"CommandHumanoid", "BoundDagger", "BoundLongsword", "BoundMace", "BoundBattleAxe", "BoundSpear", "BoundLongbow", "ExtraSpell",
	"BoundCuirass", "BoundHelm", "BoundBoots", "BoundShield", "BoundGloves", "Corprus", "Vampirism", "SummonCenturionSphere", "SunDamage",
	"StuntedMagicka", "SummonFabricant", "SummonWolf", "SummonBear", "SummonBonewolf", "SummonCreature04", "SummonCreature05" };
const char* const kAttributes[8] = { "Strength", "Intelligence", "Willpower", "Agility", "Speed", "Endurance", "Personality", "Luck" };
const char* const kSkills[27] = { "Block", "Armorer", "MediumArmor", "HeavyArmor", "BluntWeapon", "LongBlade", "Axe", "Spear", "Athletics",
	"Enchant", "Destruction", "Alteration", "Illusion", "Conjuration", "Mysticism", "Restoration", "Alchemy", "Unarmored", "Security",
	"Sneak", "Acrobatics", "LightArmor", "ShortBlade", "Marksman", "Mercantile", "Speechcraft", "HandToHand" };

int placeIn(const char* const* names, int n, const Id& id)
{
	for (int k = 0; k < n; k++)
		if (strcasecmp(names[k], id.name.c_str()) == 0)
			return k;
	return -1;
}

// Its effects (ENAM with the names that follow it), as the game's saves list them: the ones with seven numbers (a spell's, an
// enchantment's: effect, skill, attribute, least, most, seconds, range) or with five (a potion's: no least and range)
cJSON* effectsOf(const Subs& subs, bool potion)
{
	cJSON* out = cJSON_CreateArray();
	for (size_t k = 0; k < subs.size(); k++)
	{
		if (!subs[k].is("ENAM") || subs[k].n < 20)
			continue;
		int effect = -1, skill = -1, attribute = -1;
		const bool named = k + 1 < subs.size() && subs[k + 1].is("ENID");
		if (!named && subs[k].n >= 24)
		{
			// (0.48 and before: the effect as Morrowind's own files have it, its numbers in it: effect, skill, attribute,
			// range, area, seconds, least, most)
			const Sub& e = subs[k];
			const int v7[7] = { (int)(int16_t)(e.p[0] | e.p[1] << 8), (int)(int8_t)e.p[2], (int)(int8_t)e.p[3], e.i(16), e.i(20), e.i(12),
				e.i(4) };
			const int v5[5] = { v7[0], v7[1], v7[2], v7[3], v7[5] };
			if (v7[0] >= 0 && v7[0] < 143)
				cJSON_AddItemToArray(out, potion ? cJSON_CreateIntArray(v5, 5) : cJSON_CreateIntArray(v7, 7));
			continue;
		}
		for (size_t j = k + 1; j < subs.size() && !subs[j].is("ENAM"); j++)
			if (subs[j].is("ENID"))
				effect = placeIn(kEffects, 143, readId(subs[j]));
			else if (subs[j].is("ENSK"))
				skill = placeIn(kSkills, 27, readId(subs[j]));
			else if (subs[j].is("ENAT"))
				attribute = placeIn(kAttributes, 8, readId(subs[j]));
		if (effect < 0)
			continue;
		const int range = subs[k].i(0), seconds = subs[k].i(8), least = subs[k].i(12), most = subs[k].i(16);
		const int v7[7] = { effect, skill, attribute, least, most, seconds, range }, v5[5] = { effect, skill, attribute, least, seconds };
		cJSON_AddItemToArray(out, potion ? cJSON_CreateIntArray(v5, 5) : cJSON_CreateIntArray(v7, 7));
	}
	return out;
}

struct File
{
	std::vector<u8> bytes;
	bool read(const std::string& path, size_t most = 0)
	{
		FILE* f = fopen(path.c_str(), "rb");
		if (!f)
			return false;
		fseek(f, 0, SEEK_END);
		size_t n = (size_t)ftell(f);
		fseek(f, 0, SEEK_SET);
		if (most && n > most)
			n = most;
		bytes.resize(n);
		const bool ok = fread(bytes.data(), 1, n, f) == n;
		fclose(f);
		return ok && n > 16 && memcmp(bytes.data(), "TES3", 4) == 0;
	}
};

struct Rec { char tag[5]; const u8* p; u32 n; bool is(const char* t) const { return memcmp(tag, t, 4) == 0; } };
std::vector<Rec> recsOf(const File& f)
{
	std::vector<Rec> out;
	const u8 *p = f.bytes.data(), *end = p + f.bytes.size();
	Rec r;
	while (next(p, end, 16, r.tag, r.p, r.n))
		out.push_back(r);
	return out;
}

// ---- an object's state

struct Item
{
	std::string id;
	int count = 1, charge = -1;           // charge: condition, uses, a light's seconds
	float enchant = -1.0f;
	std::string soul;
	std::vector<std::pair<std::string, float>> locals;
};

struct Stat { float base = 0.0f, now = 0.0f, mod = 0.0f, damage = 0.0f, progress = 0.0f; bool hasNow = false; };

struct State
{
	char type[5] = "";
	u32 num = 0;
	int content = -1;
	Id id;
	int count = 1, lock = 0, flags = 0, gold = -1, disposition = -1;
	bool enabled = true, trap = false, teleports = false, hasAt = false, hasNow = false, hasPack = false, hasStats = false;
	// (#38) OpenMW wrote its own state (HCUS absent): for a person, a creature or a container that includes what it holds,
	// ICNT and the items, and nothing at all when it holds nothing. That last was taken for "not recorded" and the
	// original items came back: Almalexia's body with Hopesfire and the Mazed Band again, 254 looted containers full
	bool custom = true;
	float at[6] = {}, now[6] = {};
	float charge = -1.0f;
	int wear = -1;
	std::string soul;
	std::vector<std::pair<std::string, float>> locals;
	std::vector<Item> pack;
	std::vector<std::pair<int, int>> worn;     // (item, slot)
	std::vector<Stat> stats;
	std::vector<int> ai;                       // hello, fight, flee, alarm
	int level = -1;
	size_t after = 0;                          // where the subrecords past the AI's settings start (the player's own)
	size_t packEnd = 0;
};

// The locals' values follow their names; anything else named so is the object's own
bool isValue(const Sub& s) { return s.is("INTV") || s.is("FLTV"); }

// The object whose subrecords start at `from` (its FRMR): an object's of a cell, or the player's. Returns where the next begins
size_t readState(const Subs& subs, size_t from, State& s)
{
	size_t k = from;
	enum { OWN, PACK, REST } part = OWN;
	bool first = true, named = false, ai = false, counted = false;
	for (; k < subs.size() && !subs[k].is("OBJE") && !subs[k].is("MVRF") && !subs[k].is("MOVE"); k++)
	{
		const Sub& b = subs[k];
		if (b.is("FRMR") && first)
		{
			first = false;
			s.num = (u32)b.i(0);
			s.content = b.n >= 8 ? b.i(4) : -1;
			continue;
		}
		if (b.is("HCUS") && part == OWN)
		{
			s.custom = false;          // (an item in the pack has its own: part is PACK by then)
			continue;
		}
		if (b.is("ICNT"))
		{
			part = PACK;
			s.hasPack = true;
			continue;
		}
		if (b.is("LOCA") && k + 1 < subs.size())
		{
			const Sub& v = subs[k + 1];
			if (isValue(v))
			{
				auto& to = part == PACK && !s.pack.empty() ? s.pack.back().locals : s.locals;
				to.push_back({ lowered(b.text()), v.is("INTV") ? (float)v.i() : v.f() });
				k++;
			}
			continue;
		}
		if (part == PACK)
		{
			if (b.is("FRMR")) { s.pack.emplace_back(); s.packEnd = k + 1; continue; }
			Item* it = s.pack.empty() ? nullptr : &s.pack.back();
			if (it && b.is("NAME")) { const Id id = readId(b); it->id = id.made ? nameOf(id, '?') : nameOf(id, 'i'); s.packEnd = k + 1; continue; }
			if (it && (b.is("NAM9") || b.is("COUN"))) { it->count = b.i(); s.packEnd = k + 1; continue; }
			if (it && b.is("INTV")) { it->charge = b.i(); s.packEnd = k + 1; continue; }
			if (it && b.is("XCHG")) { it->enchant = b.f(); s.packEnd = k + 1; continue; }
			if (it && b.is("XSOL")) { it->soul = nameOf(readId(b), 'i'); s.packEnd = k + 1; continue; }
			if (b.is("EQIP") || b.is("SELE") || b.is("LEVM") || b.is("FACT") || b.is("DISP") || b.is("STBA") || b.is("AIPK"))
				part = REST;
			else
				continue;
		}
		if (b.is("NAME") && !named) { s.id = readId(b); named = true; }
		else if (b.is("DATA") && b.n == 24 && !s.hasAt) { memcpy(s.at, b.p, 24); s.hasAt = true; }
		else if (b.is("POS_") && b.n == 24) { memcpy(s.now, b.p, 24); s.hasNow = true; }
		else if (b.is("NAM9") && part == OWN && !counted) s.count = b.i();
		else if (b.is("COUN") && part == OWN) s.count = b.i(), counted = true;      // (0.48 and before: how many there are now)
		else if (b.is("INTV") && part == OWN) s.wear = b.i();
		else if (b.is("XCHG") && part == OWN) s.charge = b.f();
		else if (b.is("XSOL") && part == OWN) s.soul = nameOf(readId(b), 'i');
		else if (b.is("FLTV") && part == OWN) s.lock = b.i();
		else if (b.is("TNAM") && part == OWN) s.trap = true;
		else if (b.is("DODT")) s.teleports = true;
		else if (b.is("ENAB")) s.enabled = b.n && b.p[0] != 0;
		else if (b.is("EQIP"))
		{
			const int n = b.i();
			for (int j = 0; j < n && 4 + j * 8 + 8 <= (int)b.n; j++)
				s.worn.push_back({ b.i(4 + j * 8), b.i(8 + j * 8) });
		}
		else if (b.is("DISP") && b.n == 4 && s.stats.empty()) s.disposition = b.i();
		else if (b.is("AFLG")) s.flags = b.i();
		else if (b.is("GOLD")) s.gold = b.i();
		else if (b.is("LEVL")) s.level = b.i();
		else if (b.is("AISE")) ai = true, s.after = k + 1;
		else if (b.is("STBA"))
		{
			part = REST;
			if (ai)
			{
				if (s.ai.size() < 4)
					s.ai.push_back(b.i()), s.after = k + 1;
			}
			else
			{
				s.hasStats = true;
				s.stats.push_back({ b.f(), b.f() });
			}
		}
		else if (!s.stats.empty() && !ai && b.n == 4)
		{
			Stat& t = s.stats.back();
			if (b.is("STCU")) t.now = b.f(), t.hasNow = true;
			else if (b.is("STMO")) t.mod = b.f();
			else if (b.is("STDA")) t.damage = b.f();
			else if (b.is("STPR")) t.progress = b.f();
		}
	}
	return k;
}

cJSON* floatArray(const float* v, int n)
{
	return cJSON_CreateFloatArray(v, n);
}

// ---- the whole

struct Reader
{
	World& w;
	std::unordered_map<std::string, int> stages;        // a journal entry's id -> its stage
	int left = 0;                                       // things of mods', left out
	std::unordered_set<std::string> leftOut;
	std::unordered_set<std::string> madeIds;            // potions, spells and items made in play that came across
	std::unordered_map<std::string, const Object*> byIcon;

	explicit Reader(World& world) : w(world) {}

	void drop(const std::string& what)
	{
		left++;
		if (leftOut.size() < 40)
			leftOut.insert(what);
	}
	// (an item's number made in play says nothing of what kind it is: the one that came across by it)
	std::string known(std::string id) const
	{
		if (id.compare(0, 6, "omw_?_") == 0)
			for (char kind : { 'p', 'i' })
			{
				std::string as = id;
				as[4] = kind;
				if (madeIds.count(as))
					return as;
			}
		return id;
	}
	bool have(const std::string& id) const { return w.game.object(id) || madeIds.count(id); }

	// What an item's number is, in the game's terms: nothing for one at its best
	static int wearOf(const Object* o, int charge)
	{
		const int whole = o ? (o->health > 0 ? o->health : o->uses) : 0;
		return whole > 0 && charge >= 0 && charge != whole ? charge : -1;
	}
	void addWear(cJSON* o, const std::string& id, int charge, float enchant, const std::string& soul, const char* condition)
	{
		const Object* obj = w.game.object(id);
		const int worn = wearOf(obj, charge);
		if (worn >= 0)
			cJSON_AddNumberToObject(o, condition, worn);
		if (!soul.empty())
			cJSON_AddStringToObject(o, "soul", soul.c_str());
		if (enchant >= 0.0f && obj && !obj->ench.empty())
			cJSON_AddNumberToObject(o, "charge", enchant);
	}

	cJSON* contents(const std::vector<Item>& pack)
	{
		cJSON* out = cJSON_CreateArray();
		for (const Item& it : pack)
		{
			const std::string id = known(it.id);
			if (it.count == 0)
				continue;
			if (!have(id))
			{
				drop("item " + id);
				continue;
			}
			const Object* o = w.game.object(id);
			const int worn = wearOf(o, it.charge);
			const float charge = o && !o->ench.empty() ? it.enchant : -1.0f;
			cJSON* e = cJSON_CreateArray();
			cJSON_AddItemToArray(e, cJSON_CreateNumber(it.count));
			cJSON_AddItemToArray(e, cJSON_CreateString(id.c_str()));
			if (worn >= 0 || charge >= 0.0f || !it.soul.empty())
			{
				cJSON_AddItemToArray(e, cJSON_CreateNumber(worn));
				cJSON_AddItemToArray(e, cJSON_CreateString(it.soul.c_str()));
				cJSON_AddItemToArray(e, cJSON_CreateNumber(charge));
			}
			cJSON_AddItemToArray(out, e);
		}
		return out;
	}

	// A script's variables, in the order the game keeps them. nullptr: a script it doesn't have
	cJSON* script(const std::string& name, const std::vector<std::pair<std::string, float>>& locals)
	{
		const Script* s = w.game.script(lowered(name));
		if (!s)
			return nullptr;
		cJSON* o = cJSON_CreateObject();
		cJSON_AddStringToObject(o, "name", s->name.c_str());
		cJSON* v = cJSON_AddArrayToObject(o, "locals");
		for (const std::string& n : s->localNames)
		{
			float x = 0.0f;
			for (auto& l : locals)
				if (strcasecmp(l.first.c_str(), n.c_str()) == 0)
					x = l.second;
			cJSON_AddItemToArray(v, cJSON_CreateNumber(x));
		}
		return o;
	}

	const Object* look(const std::string& icon)
	{
		auto stem = [](std::string s) {
			s = lowered(s);
			for (char& c : s)
				if (c == '/')
					c = '\\';
			const size_t dot = s.rfind('.');
			return dot == std::string::npos ? s : s.substr(0, dot);
		};
		if (byIcon.empty())
			for (auto& o : w.game.objects)
				if (!o.second.icon.empty() && o.second.iconIx >= 0)
					byIcon.emplace(o.second.type.str() + stem(o.second.icon), &o.second);
		auto it = byIcon.find(stem(icon));
		return it != byIcon.end() ? it->second : nullptr;
	}
	const Object* look(const char* type, const std::string& icon) { return look(std::string(type) + icon); }
};

// refnums.bin: object numbers to places in the converted cells, for those asked, and the journal's stages
bool readTable(World& w, std::unordered_map<u32, std::pair<int, int>>& wanted, std::vector<std::string>& files,
	std::unordered_map<std::string, int>& stages)
{
	size_t n = 0;
	char* raw = zreadAll((std::string(w.dataDir) + "/refnums.bin").c_str(), &n);
	if (!raw || n < 12 || memcmp(raw, "MWRN", 4) != 0)
	{
		free(raw);
		return false;
	}
	const u8 *p = (const u8*)raw + 4, *end = (const u8*)raw + n;
	bool ok = true;
	auto word = [&]() { u32 v = 0; if (end - p >= 4) memcpy(&v, p, 4); else ok = false; p += 4; return v; };
	const u32 cells = word();
	files.reserve(cells);
	for (u32 c = 0; c < cells && ok; c++)
	{
		u16 len = 0;
		if (end - p < 2)
			return free(raw), false;
		memcpy(&len, p, 2);
		p += 2;
		if (end - p < len)
			return free(raw), false;
		files.emplace_back((const char*)p, len);
		p += len;
		const u32 count = word();
		if (!ok || (size_t)(end - p) < (size_t)count * 4)
			return free(raw), false;
		for (u32 i = 0; i < count; i++, p += 4)
		{
			u32 key;
			memcpy(&key, p, 4);
			auto it = wanted.find(key);
			if (it != wanted.end())
				it->second = { (int)c, (int)i };
		}
	}
	const u32 entries = word();
	for (u32 e = 0; e < entries && ok; e++)
	{
		if (end - p < 1 || end - p < 1 + p[0] + 4)
			break;
		int stage;
		memcpy(&stage, p + 1 + p[0], 4);
		stages[std::string((const char*)p + 1, p[0])] = stage;
		p += 1 + p[0] + 4;
	}
	free(raw);
	return ok;
}

// The plugins refnums.bin numbers 3 on (its 'PLUG' part, after the journal's): their file names, lower case. Empty for data
// converted before it was written, or with no plugins
std::vector<std::string> readPlugins(World& w)
{
	std::vector<std::string> out;
	size_t n = 0;
	char* raw = zreadAll((std::string(w.dataDir) + "/refnums.bin").c_str(), &n);
	if (!raw || n < 12 || memcmp(raw, "MWRN", 4) != 0)
	{
		free(raw);
		return out;
	}
	const u8 *p = (const u8*)raw + 4, *end = (const u8*)raw + n;
	auto word = [&](u32& v) { if (end - p < 4) return false; memcpy(&v, p, 4); p += 4; return true; };
	u32 cells = 0, count = 0;
	bool ok = word(cells);
	for (u32 c = 0; c < cells && ok; c++)
	{
		u16 len = 0;
		if (end - p < 2) { ok = false; break; }
		memcpy(&len, p, 2);
		p += 2 + len;
		ok = p <= end && word(count) && (size_t)(end - p) >= (size_t)count * 4;
		if (ok)
			p += (size_t)count * 4;
	}
	u32 entries = 0;
	ok = ok && word(entries);
	for (u32 e = 0; e < entries && ok; e++)
	{
		ok = end - p >= 1 && end - p >= 1 + p[0] + 4;
		if (ok)
			p += 1 + p[0] + 4;
	}
	if (ok && end - p >= 8 && memcmp(p, "PLUG", 4) == 0)
	{
		p += 4;
		u32 plugins = 0;
		word(plugins);
		for (u32 k = 0; k < plugins && end - p >= 1 && end - p >= 1 + p[0]; k++)
		{
			out.push_back(lowered(std::string((const char*)p + 1, p[0])));
			p += 1 + p[0];
		}
	}
	free(raw);
	return out;
}

// The line of a conversation or a journal as it reads: the marks round its topics taken out
std::string plain(std::string s)
{
	s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == '@' || c == '#'; }), s.end());
	return s;
}
}

// ---- what the rest of the game asks

bool omwPngAlpha(const unsigned char* p, unsigned n, int& width, int& height, std::vector<unsigned char>& alpha)
{
	return pngAlpha(p, n, width, height, alpha);
}

std::string g_omwProblem;
int g_omwLeftOut = 0;

bool omwIs(const std::string& path)
{
	return path.size() > 8 && strcasecmp(path.c_str() + path.size() - 8, ".omwsave") == 0;
}

std::vector<std::string> omwSaves()
{
	std::vector<std::string> folders, out;
	for (const char* dir : { kOmwSaveDir, kOmwSavesCopied })
		if (DIR* d = opendir(dir))
		{
			while (dirent* e = readdir(d))
			{
				const std::string path = std::string(dir) + "/" + e->d_name;
				if (omwIs(path))
					out.push_back(path);
				else if (e->d_name[0] != '.' && (strlen(e->d_name) < 5 || !strstr(e->d_name, ".json")))
					folders.push_back(path);       // (not our own saves beside them)
			}
			closedir(d);
		}
	for (auto& f : folders)
		if (DIR* d = opendir(f.c_str()))
		{
			while (dirent* e = readdir(d))
				if (omwIs(e->d_name))
					out.push_back(f + "/" + e->d_name);
			closedir(d);
		}
	return out;
}

bool omwHead(const std::string& path, OmwHead& out)
{
	// (the first two records; a picture of the game ends the second, which isn't read)
	FILE* f = fopen(path.c_str(), "rb");
	if (!f)
		return false;
	std::vector<u8> b(4096);
	b.resize(fread(b.data(), 1, b.size(), f));
	fclose(f);
	if (b.size() < 64 || memcmp(b.data(), "TES3", 4) != 0)
		return false;
	u32 n;
	memcpy(&n, b.data() + 4, 4);
	size_t at = 16 + (size_t)n;
	if (at + 16 > b.size() || memcmp(b.data() + at, "SAVE", 4) != 0)
		return false;
	for (const Sub& s : subsOf(b.data() + at + 16, (u32)(b.size() - at - 16)))
		if (s.is("PLNA")) out.name = std::string((const char*)s.p, strnlen((const char*)s.p, s.n));
		else if (s.is("PLLE")) out.level = s.i();
		else if (s.is("PLCE")) out.place = s.text();
		else if (s.is("DESC")) out.what = s.text();
		else if (s.is("TSTM")) out.hour = s.f();
	struct stat st;
	if (stat(path.c_str(), &st) == 0)
		out.time = ((unsigned long long)st.st_mtime + 2208988800ull) * 1000ull;       // (as the game's own: since 1900)
	return !out.name.empty() || out.level > 0;
}

std::string omwCell(const std::string& path)
{
	// (from record to record by their heads, to the player's alone: the whole file was read for it, 16 MB of a long
	// game's, and then again to bring the save over)
	FILE* fp = fopen(path.c_str(), "rb");
	if (!fp)
		return "";
	std::vector<u8> body;
	u8 head[16];
	while (fread(head, 1, sizeof(head), fp) == sizeof(head))
	{
		u32 n;
		memcpy(&n, head + 4, 4);
		if (memcmp(head, "PLAY", 4) != 0)
		{
			if (fseek(fp, (long)n, SEEK_CUR) != 0)
				break;
			continue;
		}
		body.resize(n);
		if (fread(body.data(), 1, n, fp) != n)
			body.clear();
		break;
	}
	fclose(fp);
	if (body.empty())
		return "";
		{
			const Subs subs = subsOf(body.data(), (u32)body.size());
			State s;
			readState(subs, 0, s);
			for (size_t k = s.after; k < subs.size(); k++)
			{
				Id id;
				if (readCell(subs, k, id) > k)
					return cellFile(id);
			}
		}
	return "";
}

cJSON* omwConvert(World& w, const std::string& path)
{
	const u64 began = sysTimeMs();
	g_omwProblem = "That OpenMW save couldn't be read. Choose another, or a new game.";
	g_omwLeftOut = 0;
	File f;
	if (!f.read(path))
	{
		logf("openmw save: %s won't read", path.c_str());
		return nullptr;
	}
	// (how long its parts take, told with the rest: 7 s of a long game's on the Vita)
	u64 phaseAt = sysTimeMs();
	std::string phases;
	auto phase = [&](const char* name) {
		const u64 now = sysTimeMs();
		char t[48];
		snprintf(t, sizeof(t), " %s %llu", name, (unsigned long long)(now - phaseAt));
		phases += t;
		phaseAt = now;
	};
	phase("read");
	const std::vector<Rec> recs = recsOf(f);
	Reader in(w);
	GameData& g = w.game;
	// ---- which plugin a number in it is of: their places in its list. The converted data's plugins come after the
	// add-ons, in refnums.bin's order; one the data wasn't converted with is left out
	const std::vector<std::string> converted = readPlugins(w);
	std::vector<int> plugin;
	int format = 0;
	for (const Sub& s : subsOf(recs[0].p, recs[0].n))
		if (s.is("FORM"))
			format = s.i();
		else if (s.is("MAST"))
		{
			const std::string m = lowered(s.text());
			int at = m == "morrowind.esm" ? 0 : m == "tribunal.esm" ? 1 : m == "bloodmoon.esm" ? 2 : -1;
			for (size_t k = 0; at < 0 && k < converted.size(); k++)
				if (converted[k] == m)
					at = 3 + (int)k;
			plugin.push_back(at);
		}
	auto keyOf = [&](u32 num, int content) {
		return content >= 0 && content < (int)plugin.size() && plugin[content] >= 0 ? (u32)plugin[content] << 24 | (num & 0xFFFFFF) : 0xFFFFFFFFu;
	};
	const Rec* play = nullptr;
	std::vector<std::pair<std::string, std::vector<State>>> cells;      // a cell's file, its objects as they are now
	std::unordered_map<u32, std::pair<int, int>> places;
	std::unordered_set<u32> rolled;                                     // numbers made in play that a levelled spot put there
	std::vector<std::pair<int, int>> seen;
	std::vector<std::pair<std::string, World::OmwFog>> fogs;            // (#39) interiors' maps
	int fogUnread = 0;
	for (const Rec& r : recs)
	{
		if (r.is("PLAY"))
			play = &r;
		else if (r.is("CSTA"))
		{
			const Subs subs = subsOf(r.p, r.n);
			Id id;
			const size_t body = readCell(subs, 0, id);
			if (body == 0)
				continue;
			cells.emplace_back(cellFile(id), std::vector<State>());
			if (id.outside)
				seen.push_back({ id.x, id.y });
			// (#39) An interior's map as OpenMW kept it: its area, the turn of its north marker, then a picture a segment
			// (FogState: BOUN, ANGL, CNTR from 0.49 on, else the area's middle; FTEX, x and y then a PNG). Only for a cell of
			// the converted data's, and only pictures with anything explored on them
			World::OmwFog fog;
			bool bounded = false, hasCentre = false;
			for (size_t k = body; !id.outside && k < subs.size() && !subs[k].is("OBJE"); k++)
				if (subs[k].is("BOUN") && subs[k].n >= 16)
				{
					for (int q = 0; q < 4; q++)
						fog.bounds[q] = subs[k].f(4 * q);
					bounded = true;
				}
				else if (subs[k].is("ANGL") && subs[k].n >= 4)
					fog.angle = subs[k].f();
				else if (subs[k].is("CNTR") && subs[k].n >= 8)
				{
					fog.center[0] = subs[k].f();
					fog.center[1] = subs[k].f(4);
					hasCentre = true;
				}
				else if (subs[k].is("FTEX") && subs[k].n > 8 && bounded)
				{
					int pw, ph;
					std::vector<u8> alpha;
					if (!pngAlpha(subs[k].p + 8, subs[k].n - 8, pw, ph, alpha) || pw != ph || (fog.res && pw != fog.res))
					{
						fogUnread++;
						continue;
					}
					fog.res = pw;
					std::vector<u8> squares(alpha.size());
					bool any = false;
					for (size_t q = 0; q < alpha.size(); q++)
					{
						squares[q] = (u8)((alpha[q] * 15 + 127) / 255);
						any |= squares[q] < 15;
					}
					if (!any)
						continue;
					fog.at.push_back(subs[k].i());
					fog.at.push_back(subs[k].i(4));
					fog.tex.push_back(std::move(squares));
				}
			if (bounded && !fog.tex.empty() && w.cellIndex(cells.back().first) >= 0)
			{
				if (!hasCentre)
				{
					fog.center[0] = (fog.bounds[0] + fog.bounds[2]) / 2.0f;
					fog.center[1] = (fog.bounds[1] + fog.bounds[3]) / 2.0f;
				}
				fogs.emplace_back(lowered(id.name), std::move(fog));
			}
			std::vector<State>& out = cells.back().second;
			for (size_t k = body; k < subs.size();)
			{
				if (!subs[k].is("OBJE"))
				{
					k++;
					continue;
				}
				State s;
				memcpy(s.type, subs[k].p, std::min<u32>(4, subs[k].n));
				const size_t from = k + 1;
				k = readState(subs, from, s);
				if (memcmp(s.type, "LEVC", 4) == 0)
				{
					for (size_t j = from; j < k; j++)
						if (subs[j].is("SPAW") && subs[j].n >= 8 && subs[j].i(4) < 0)
							rolled.insert((u32)subs[j].i(0));
					continue;
				}
				if (s.content >= 0)
				{
					const u32 key = keyOf(s.num, s.content);
					if (key == 0xFFFFFFFFu)
					{
						in.left++;                 // (a mod's)
						continue;
					}
					places[key] = { -1, -1 };
				}
				out.push_back(std::move(s));
			}
		}
		else if (r.is("GSCR"))
			for (const Sub& s : subsOf(r.p, r.n))
				if (s.is("FRMR") && s.n >= 8 && s.i(4) >= 0)
					places[keyOf((u32)s.i(0), s.i(4))] = { -1, -1 };
	}
	if (!play)
	{
		logf("openmw save: %s has no player (format %d)", path.c_str(), format);
		return nullptr;
	}
	std::vector<std::string> files;
	if (!readTable(w, places, files, in.stages))
	{
		logf("openmw save: no refnums.bin beside the data: convert again, or run tools/convert/refnums.py");
		g_omwProblem = "OpenMW saves need refnums.bin, which this game data doesn't have: convert it again.";
		return nullptr;
	}

	cJSON* root = cJSON_CreateObject();
	cJSON_AddNumberToObject(root, "version", 1);
	const Subs psubs = subsOf(play->p, play->n);
	State me;
	readState(psubs, 0, me);

	phase("records and the table");
	// ---- records made in play: potions, spells, the class, enchanted things; and the player's own
	std::string name, race, cls, head, hair;
	bool female = false;
	std::vector<std::string> spells;
	cJSON* st = cJSON_AddObjectToObject(root, "stats");
	cJSON *potions = cJSON_AddArrayToObject(root, "potions"), *made = cJSON_AddArrayToObject(root, "made_spells"),
		*madeItems = cJSON_AddArrayToObject(root, "made_items");
	std::unordered_map<std::string, Subs> enchantments;
	ClassDef own = ClassDef();
	for (const Rec& r : recs)
		if (r.is("ENCH"))
		{
			const Subs subs = subsOf(r.p, r.n);
			if (!subs.empty() && subs[0].is("NAME"))
				enchantments[nameOf(readId(subs[0]), 'e')] = subs;
		}
	for (const Rec& r : recs)
	{
		const bool thing = r.is("WEAP") || r.is("ARMO") || r.is("CLOT") || r.is("BOOK");
		if (!r.is("ALCH") && !r.is("SPEL") && !r.is("CLAS") && !r.is("NPC_") && !thing)
			continue;
		const Subs subs = subsOf(r.p, r.n);
		if (subs.empty() || !subs[0].is("NAME"))
			continue;
		const Id id = readId(subs[0]);
		auto find = [&](const char* tag) -> const Sub* {
			for (const Sub& s : subs)
				if (s.is(tag))
					return &s;
			return nullptr;
		};
		const Sub *full = find("FNAM"), *icon = find(thing ? "ITEX" : "TEXT");
		if (r.is("ALCH") && id.made)
		{
			const Sub* d = find("ALDT");
			const std::string key = nameOf(id, 'p');
			cJSON* o = cJSON_CreateObject();
			cJSON_AddStringToObject(o, "id", key.c_str());
			cJSON_AddStringToObject(o, "name", full ? full->text().c_str() : "Potion");
			cJSON_AddNumberToObject(o, "weight", d ? d->f(0) : 0.5f);
			cJSON_AddNumberToObject(o, "value", d ? d->i(4) : 0);
			if (const Object* as = icon ? in.look("ALCH", icon->text()) : nullptr)
			{
				cJSON_AddStringToObject(o, "icon", as->icon.c_str());
				cJSON_AddNumberToObject(o, "icon_ix", as->iconIx);
				cJSON_AddStringToObject(o, "base", as->id.c_str());
			}
			cJSON_AddItemToObject(o, "effects", effectsOf(subs, true));
			cJSON_AddItemToArray(potions, o);
			in.madeIds.insert(key);
		}
		else if (r.is("SPEL") && id.made)
		{
			const Sub* d = find("SPDT");
			const std::string key = nameOf(id, 's');
			cJSON* o = cJSON_CreateObject();
			cJSON_AddStringToObject(o, "id", key.c_str());
			cJSON_AddStringToObject(o, "name", full ? full->text().c_str() : "Spell");
			cJSON_AddNumberToObject(o, "cost", d ? d->i(4) : 0);
			cJSON_AddItemToObject(o, "effects", effectsOf(subs, false));
			cJSON_AddItemToArray(made, o);
			in.madeIds.insert(key);
		}
		else if (r.is("CLAS") && id.made)
		{
			const Sub *d = find("CLDT"), *desc = find("DESC");
			if (!d || d->n < 52)
				continue;
			own.id = nameOf(id, 'c');
			own.name = full ? full->text() : "Adventurer";
			own.desc = desc ? desc->text() : "";
			own.attributes[0] = d->i(0), own.attributes[1] = d->i(4);
			own.specialization = d->i(8);
			for (int k = 0; k < 5; k++)
				own.minor[k] = d->i(12 + k * 8), own.major[k] = d->i(16 + k * 8);
		}
		else if (r.is("NPC_") && !id.made && lowered(id.name) == "player")
		{
			for (const Sub& s : subs)
				if (s.is("FNAM")) name = s.text();
				else if (s.is("RNAM")) race = readId(s).name;
				else if (s.is("CNAM")) cls = nameOf(readId(s), 'c');
				else if (s.is("BNAM")) head = lowered(readId(s).name);
				else if (s.is("KNAM")) hair = lowered(readId(s).name);
				else if (s.is("FLAG")) female = s.i() & 1;
				else if (s.is("NPCS")) spells.push_back(nameOf(readId(s), 's'));
		}
		else if (thing && id.made)
		{
			// enchanted by the player: the thing it was made from goes by its picture, as nothing in the save names it
			const Sub* en = find("ENAM");
			auto e = en ? enchantments.find(nameOf(readId(*en), 'e')) : enchantments.end();
			const Object* base = icon ? in.look(r.tag, icon->text()) : nullptr;
			const Sub* d = nullptr;
			if (e != enchantments.end())
				for (const Sub& s : e->second)
					if (s.is("ENDT"))
						d = &s;
			const std::string key = nameOf(id, 'i');
			if (!base || !d)
			{
				in.drop("the made item " + (full ? full->text() : key));
				continue;
			}
			cJSON* o = cJSON_CreateObject();
			cJSON_AddStringToObject(o, "id", key.c_str());
			cJSON_AddStringToObject(o, "base", base->id.c_str());
			cJSON_AddStringToObject(o, "name", full ? full->text().c_str() : base->name.c_str());
			cJSON_AddNumberToObject(o, "value", base->value);
			cJSON_AddStringToObject(o, "ench", e->first.c_str());
			cJSON_AddNumberToObject(o, "type", d->i(0));
			cJSON_AddNumberToObject(o, "cost", d->i(4));
			cJSON_AddNumberToObject(o, "charge", d->i(8));
			cJSON_AddItemToObject(o, "effects", effectsOf(e->second, false));
			cJSON_AddItemToArray(madeItems, o);
			in.madeIds.insert(key);
		}
	}
	const RaceDef* rd = nullptr;
	for (auto& r : g.races)
		if (strcasecmp(r.id.c_str(), race.c_str()) == 0)
			rd = &r;
	const ClassDef* cd = !own.id.empty() && own.id == cls ? &own : nullptr;
	for (auto& c : g.classes)
		if (!cd && strcasecmp(c.id.c_str(), cls.c_str()) == 0)
			cd = &c;
	if (!rd || !cd)
	{
		logf("openmw save: %s: the %s \"%s\" isn't in this game", path.c_str(), rd ? "class" : "race", rd ? cls.c_str() : race.c_str());
		cJSON_Delete(root);
		return nullptr;
	}

	// ---- what follows the player's object: where they are, the mark, the sign, crimes
	std::string cell, markCell, sign;
	float mark[6] = {}, lastOut[3] = {};
	bool marked = false;
	int crime = -1, paid = -1;
	for (size_t k = me.after; k < psubs.size(); k++)
	{
		const Sub& s = psubs[k];
		Id at;
		const size_t past = (s.is("NAME") || s.is("SPAC")) && (cell.empty() || (marked && markCell.empty())) ? readCell(psubs, k, at) : k;
		if (past > k)
		{
			(cell.empty() ? cell : markCell) = cellFile(at);
			k = past - 1;
		}
		else if (s.is("LKEP") && s.n >= 12) memcpy(lastOut, s.p, 12);
		else if (s.is("MARK") && s.n >= 24) memcpy(mark, s.p, 24), marked = true;
		else if (s.is("SIGN")) sign = readId(s).name;
		else if (s.is("CURD")) crime = s.i();
		else if (s.is("PAYD")) paid = s.i();
	}
	if (w.cellIndex(cell) < 0)
	{
		logf("openmw save: %s: the player's place (%s) isn't in this game", path.c_str(), cell.c_str());
		cJSON_Delete(root);
		return nullptr;
	}
	for (auto& b : g.birthsigns)
		if (strcasecmp(b.id.c_str(), sign.c_str()) == 0)
			sign = b.id;
	cJSON_AddStringToObject(root, "cell", cell.c_str());
	cJSON_AddItemToObject(root, "feet", floatArray(me.hasNow ? me.now : me.at, 3));
	cJSON_AddNumberToObject(root, "yaw", me.hasNow ? me.now[5] : me.at[5]);
	cJSON_AddNumberToObject(root, "pitch", 0);
	cJSON_AddItemToObject(root, "last_outside", floatArray(lastOut, 3));
	if (marked && w.cellIndex(markCell) >= 0)
	{
		cJSON* m = cJSON_AddObjectToObject(root, "mark");
		cJSON_AddStringToObject(m, "cell", markCell.c_str());
		cJSON_AddItemToObject(m, "pos", floatArray(mark, 3));
		cJSON_AddNumberToObject(m, "yaw", mark[5]);
	}
	for (const char* on : { "controls", "jumping", "fighting", "magic" })
		cJSON_AddNumberToObject(root, on, 1);
	cJSON_AddNumberToObject(root, "menus", 0xFFFF);
	cJSON_AddNumberToObject(root, "crime_id", crime);
	cJSON_AddNumberToObject(root, "crime_paid", paid);

	// ---- the player's numbers. The game keeps what was gained over creation's
	cJSON_AddStringToObject(st, "name", name.c_str());
	cJSON_AddStringToObject(st, "race", rd->id.c_str());
	cJSON_AddStringToObject(st, "class", cd == &own ? kCustomClassId : cd->id.c_str());
	if (cd == &own)
	{
		cJSON* c = cJSON_AddObjectToObject(st, "custom_class");
		cJSON_AddStringToObject(c, "name", own.name.c_str());
		cJSON_AddStringToObject(c, "desc", own.desc.c_str());
		cJSON_AddNumberToObject(c, "specialization", own.specialization);
		cJSON_AddItemToObject(c, "attributes", cJSON_CreateIntArray(own.attributes, 2));
		cJSON_AddItemToObject(c, "major", cJSON_CreateIntArray(own.major, 5));
		cJSON_AddItemToObject(c, "minor", cJSON_CreateIntArray(own.minor, 5));
	}
	cJSON_AddStringToObject(st, "birthsign", sign.c_str());
	cJSON_AddNumberToObject(st, "female", female);
	cJSON_AddStringToObject(st, "head", head.c_str());
	cJSON_AddStringToObject(st, "hair", hair.c_str());
	cJSON_AddNumberToObject(st, "level", std::max(1, me.level));
	me.stats.resize(38);
	// (OpenMW adds what an ability fortifies, a birthsign's or vampirism's, to the base itself; here it goes on top of it)
	for (auto& id : spells)
	{
		auto sp = g.spells.find(id);
		if (sp == g.spells.end() || sp->second.type != 1)
			continue;
		for (auto& e : sp->second.effects)
			if (e.effect == 79 && e.attribute >= 0 && e.attribute < 8)
				me.stats[27 + e.attribute].base -= e.min;
			else if (e.effect == 83 && e.skill >= 0 && e.skill < 27)
				me.stats[e.skill].base -= e.min;
	}
	int born[27], attr[8];
	for (int k = 0; k < 8; k++)
		attr[k] = rd->attributes[k][female ? 1 : 0] + (cd->attributes[0] == k || cd->attributes[1] == k ? 10 : 0);
	for (int k = 0; k < 27; k++)
	{
		born[k] = 5 + (k < (int)g.skills.size() && g.skills[k].specialization == cd->specialization ? 5 : 0);
		for (int j = 0; j < 5; j++)
			born[k] += (cd->major[j] == k ? 25 : 0) + (cd->minor[j] == k ? 10 : 0);
	}
	for (auto& b : rd->skillBonus)
		if (b.first >= 0 && b.first < 27)
			born[b.first] += b.second;
	int bonus[27];
	float progress[27], hurt[27];
	for (int k = 0; k < 27; k++)
		bonus[k] = (int)roundf(me.stats[k].base) - born[k], progress[k] = me.stats[k].progress, hurt[k] = me.stats[k].damage;
	cJSON_AddItemToObject(st, "skill_bonus", cJSON_CreateIntArray(bonus, 27));
	cJSON_AddItemToObject(st, "skill_progress", floatArray(progress, 27));
	cJSON_AddItemToObject(st, "skill_damage", floatArray(hurt, 27));
	for (int k = 0; k < 8; k++)
		bonus[k] = (int)roundf(me.stats[27 + k].base) - attr[k], hurt[k] = me.stats[27 + k].damage;
	cJSON_AddItemToObject(st, "attr_bonus", cJSON_CreateIntArray(bonus, 8));
	int most[8];
	for (int k = 0; k < 8; k++)
		most[k] = std::max(100, (int)roundf(me.stats[27 + k].base));
	cJSON_AddItemToObject(st, "attr_most", cJSON_CreateIntArray(most, 8));
	cJSON_AddItemToObject(st, "attr_damage", floatArray(hurt, 8));
	const Stat *hp = &me.stats[35], *mp = &me.stats[36], *fp = &me.stats[37];
	auto now = [](const Stat* s) { return s->hasNow ? s->now : s->base; };
	const float bars[6] = { now(hp), hp->base, now(mp), mp->base, now(fp), fp->base };
	cJSON_AddItemToObject(st, "bars", floatArray(bars, 6));
	cJSON_AddNumberToObject(st, "health_bonus", hp->base - floorf(0.5f * (attr[0] + attr[5])));
	// (the player's own, by name: between the object's pack and its settings)
	std::string fac, power;
	cJSON *ranks = cJSON_AddObjectToObject(root, "faction_ranks"), *reps = cJSON_AddObjectToObject(root, "faction_rep"),
		*expelled = cJSON_AddArrayToObject(root, "expelled"), *books = cJSON_AddArrayToObject(st, "books_read"),
		*powers = cJSON_AddObjectToObject(st, "powers_used");
	bool leveled = false;
	for (size_t k = me.packEnd; k < me.after; k++)
	{
		const Sub& s = psubs[k];
		if (s.is("FACT")) fac = lowered(readId(s).name);
		else if (s.is("FARA") && !fac.empty() && s.i() >= 0) cJSON_AddNumberToObject(ranks, fac.c_str(), s.i());
		else if (s.is("FARE") && !fac.empty()) cJSON_AddNumberToObject(reps, fac.c_str(), s.i());
		else if (s.is("FAEX") && !fac.empty()) cJSON_AddItemToArray(expelled, cJSON_CreateString(fac.c_str()));
		else if (s.is("BOUN")) cJSON_AddNumberToObject(root, "bounty", s.i());
		else if (s.is("REPU")) cJSON_AddNumberToObject(root, "reputation", s.i());
		else if (s.is("WKIL")) cJSON_AddNumberToObject(st, "werewolf_kills", s.i());
		else if (s.is("LPRO")) cJSON_AddNumberToObject(st, "level_progress", s.i());
		else if (s.is("INCR") && s.n >= 32)
		{
			int ups[8];
			memcpy(ups, s.p, 32);
			cJSON_AddItemToObject(st, "attr_ups", cJSON_CreateIntArray(ups, 8));
		}
		else if (s.is("LEVL")) leveled = true;
		// (books that taught something, then, past the level, powers with when they were used)
		else if (s.is("USED"))
		{
			power = nameOf(readId(s), 's');
			if (!leveled)
				cJSON_AddItemToArray(books, cJSON_CreateString(power.c_str()));
		}
		else if (s.is("TIME") && leveled && s.n >= 8 && !power.empty())
		{
			cJSON_AddNumberToObject(powers, power.c_str(), std::max(0, s.i(4) - 1));
			power.clear();
		}
	}
	// (the race's and the sign's the game gives by itself)
	std::unordered_set<std::string> given;
	for (auto& s : rd->spells)
		given.insert(lowered(s));
	for (auto& b : g.birthsigns)
		if (b.id == sign)
			for (auto& s : b.spells)
				given.insert(lowered(s));
	cJSON* known = cJSON_AddArrayToObject(st, "spells");
	for (auto& s : spells)
		if (given.count(s))
			;
		else if (g.spells.count(s) || in.madeIds.count(s))
			cJSON_AddItemToArray(known, cJSON_CreateString(s.c_str()));
		else
			in.drop("spell " + s);

	// ---- what is carried and worn
	cJSON *inventory = cJSON_AddArrayToObject(root, "inventory"), *scripts = cJSON_AddArrayToObject(root, "scripts");
	std::unordered_set<int> worn;
	for (auto& e : me.worn)
		worn.insert(e.first);
	for (size_t k = 0; k < me.pack.size(); k++)
	{
		const Item& it = me.pack[k];
		const std::string id = in.known(it.id);
		if (it.count == 0)
			continue;
		if (!in.have(id))
		{
			in.drop("item " + id);
			continue;
		}
		cJSON* o = cJSON_CreateObject();
		cJSON_AddStringToObject(o, "id", id.c_str());
		cJSON_AddNumberToObject(o, "count", abs(it.count));
		cJSON_AddNumberToObject(o, "equipped", worn.count((int)k) ? 1 : 0);
		in.addWear(o, id, it.charge, it.enchant, it.soul, "condition");
		cJSON_AddItemToArray(inventory, o);
		const Object* obj = g.object(id);
		if (!it.locals.empty() && obj && !obj->script.empty())
			if (cJSON* s = in.script(obj->script.str(), it.locals))
			{
				cJSON_AddNumberToObject(s, "ref", -1);
				cJSON_AddStringToObject(s, "item", id.c_str());
				cJSON_AddNumberToObject(s, "running", 1);
				cJSON_AddItemToArray(scripts, s);
			}
	}

	phase("the player");
	// ---- the world's records
	float hour = 9.0f;
	int days = 1;
	cJSON *globals = cJSON_AddObjectToObject(root, "globals"), *topics = cJSON_AddArrayToObject(root, "topics"),
		*said = cJSON_AddObjectToObject(root, "topic_log"), *journal = cJSON_AddArrayToObject(root, "journal"),
		*stage = cJSON_AddObjectToObject(root, "journal_index"), *finished = cJSON_AddArrayToObject(root, "quests_finished"),
		*dead = cJSON_AddObjectToObject(root, "dead_counts"), *from = cJSON_AddObjectToObject(root, "stolen_from"),
		*stolen = cJSON_AddObjectToObject(root, "stolen"), *started = cJSON_AddArrayToObject(root, "start_scripts_done"),
		*quick = cJSON_AddArrayToObject(st, "quick_keys");
	bool main = false;
	int entries = 0, lines = 0;
	std::unordered_map<std::string, cJSON*> saidOf;
	for (const Rec& r : recs)
	{
		if (r.is("CSTA") || r.is("PLAY") || r.is("NPC_") || r.is("GMAP") || r.is("SAVE"))
			continue;
		const Subs subs = subsOf(r.p, r.n);
		auto find = [&](const char* tag) -> const Sub* {
			for (const Sub& s : subs)
				if (s.is(tag))
					return &s;
			return nullptr;
		};
		if (r.is("GLOB"))
		{
			const Sub *id = find("NAME"), *v = find("FLTV");
			if (!id)
				continue;
			const std::string key = lowered(readId(*id).name);
			const float x = v ? v->f() : find("INTV") ? (float)find("INTV")->i() : 0.0f;
			cJSON_AddNumberToObject(globals, key.c_str(), x);
			if (key == "gamehour") hour = x;
			if (key == "dayspassed") days = (int)x;
		}
		else if (r.is("DIAS"))
		{
			// (#38) and how one faction now feels about another (FACT, then REA2 and INTV for each it changed): OpenMW keeps
			// the new value, our saves the change on top of the faction's own (World::factionReaction)
			std::string faction;
			cJSON* reactions = nullptr;
			for (size_t k = 0; k < subs.size(); k++)
			{
				const Sub& s = subs[k];
				if (s.is("TOPI"))
					cJSON_AddItemToArray(topics, cJSON_CreateString(lowered(readId(s).name).c_str()));
				else if (s.is("FACT"))
					faction = lowered(readId(s).name);
				else if (s.is("REA2") && !faction.empty() && k + 1 < subs.size() && subs[k + 1].is("INTV"))
				{
					const std::string other = lowered(readId(s).name);
					int base = 0;
					for (auto& f : g.factions)
						if (lowered(f.first) == faction)
						{
							auto at = f.second.reactions.find(other);
							if (at != f.second.reactions.end())
								base = at->second;
						}
					if (!reactions)
						reactions = cJSON_AddObjectToObject(root, "faction_reactions");
					cJSON_AddNumberToObject(reactions, (faction + "|" + other).c_str(), subs[k + 1].i() - base);
					k++;
				}
			}
		}
		else if (r.is("JOUR"))
		{
			const Sub *kind = find("JETY"), *of = find("YETO"), *entry = find("YEIN"), *text = find("TEXT"), *who = find("ACT_");
			if (!kind || !of || !text)
				continue;
			const std::string topic = readId(*of).name;
			if (kind->i() == 0)
			{
				const std::string quest = lowered(topic);
				if (!g.journals.count(quest))
				{
					in.drop("journal " + quest);
					continue;
				}
				auto at = entry ? in.stages.find(readId(*entry).name) : in.stages.end();
				cJSON* o = cJSON_CreateObject();
				cJSON_AddStringToObject(o, "quest", quest.c_str());
				cJSON_AddNumberToObject(o, "index", at != in.stages.end() ? at->second : 0);
				cJSON_AddStringToObject(o, "text", plain(text->text()).c_str());
				cJSON_AddItemToArray(journal, o);
				entries++;
			}
			else if (kind->i() == 1)
			{
				cJSON*& list = saidOf[topic];
				if (!list)
					list = cJSON_AddArrayToObject(said, topic.c_str());
				const std::string line = (who ? who->text() + ": " : std::string()) + plain(text->text());
				cJSON_AddItemToArray(list, cJSON_CreateString(line.c_str()));
				lines++;
			}
		}
		else if (r.is("QUES"))
		{
			const Sub *of = find("YETO"), *at = find("QSTA"), *over = find("QFIN");
			if (!of)
				continue;
			const std::string quest = lowered(readId(*of).name);
			if (at)
				cJSON_AddNumberToObject(stage, quest.c_str(), at->i());
			if (over && over->n && over->p[0])
				cJSON_AddItemToArray(finished, cJSON_CreateString(quest.c_str()));
		}
		else if (r.is("DCOU"))
		{
			std::string id;
			for (const Sub& s : subs)
				if (s.is("ID__"))
					id = lowered(readId(s).name);
				else if (s.is("COUN") && !id.empty())
					cJSON_AddNumberToObject(dead, id.c_str(), s.i());
		}
		else if (r.is("STLN"))
		{
			std::string id;
			cJSON* owners = nullptr;
			int n = 0;
			auto close = [&] { if (!id.empty() && n > 0) cJSON_AddNumberToObject(stolen, id.c_str(), n); };
			for (const Sub& s : subs)
				if (s.is("NAME"))
				{
					close();
					id = in.known(nameOf(readId(s), readId(s).made ? '?' : 'i'));
					owners = cJSON_AddArrayToObject(from, id.c_str());
					n = 0;
				}
				else if ((s.is("ONAM") || s.is("FNAM")) && owners)
					cJSON_AddItemToArray(owners, cJSON_CreateString(lowered(readId(s).name).c_str()));
				else if (s.is("COUN"))
					n += s.i();
			close();
		}
		else if (r.is("KEYS"))
		{
			int kind = 3;
			for (const Sub& s : subs)
				if (s.is("TYPE"))
					kind = s.i();
				else if (s.is("ID__") && kind <= 2 && cJSON_GetArraySize(quick) < PlayerStats::kQuickSlots)
				{
					const Id raw = readId(s);
					const std::string id = kind == 1 ? nameOf(raw, 's') : in.known(nameOf(raw, raw.made ? '?' : 'i'));
					if (!id.empty() && (kind == 1 ? g.spells.count(id) || in.madeIds.count(id) : in.have(id)))
						cJSON_AddItemToArray(quick, cJSON_CreateString(((kind == 0 ? "inv:" : kind == 1 ? "magic:" : "magic:item:") + id).c_str()));
				}
		}
		else if (r.is("ENAB"))
		{
			const Sub *t = find("TELE"), *l = find("LEVT");
			cJSON_AddBoolToObject(root, "no_teleport", t && t->n && !t->p[0]);
			cJSON_AddBoolToObject(root, "no_levitate", l && l->n && !l->p[0]);
		}
		else if (r.is("GSCR"))
		{
			const Sub *id = find("NAME"), *run = find("RUN_"), *on = find("FRMR");
			if (!id)
				continue;
			const std::string script = readId(*id).name;
			std::vector<std::pair<std::string, float>> locals;
			for (size_t k = 0; k + 1 < subs.size(); k++)
				if (subs[k].is("LOCA") && isValue(subs[k + 1]))
					locals.push_back({ lowered(subs[k].text()), subs[k + 1].is("INTV") ? (float)subs[k + 1].i() : subs[k + 1].f() });
			cJSON_AddItemToArray(started, cJSON_CreateString(lowered(script).c_str()));
			cJSON* s = in.script(script, locals);
			if (!s)
				continue;
			main = main || lowered(script) == "main";
			cJSON_AddNumberToObject(s, "ref", -1);
			cJSON_AddStringToObject(s, "item", "");
			cJSON_AddNumberToObject(s, "running", run && run->n && run->p[0] ? 1 : 0);
			if (on && on->n >= 8 && on->i(4) >= 0)
			{
				const std::pair<int, int>& p = places[keyOf((u32)on->i(0), on->i(4))];
				if (p.first >= 0)
				{
					cJSON_AddStringToObject(s, "tgt_c", files[p.first].c_str());
					cJSON_AddNumberToObject(s, "tgt_i", p.second);
				}
			}
			cJSON_AddItemToArray(scripts, s);
		}
	}
	for (auto& name : g.startScripts)
		cJSON_AddItemToArray(started, cJSON_CreateString(name.c_str()));
	// (without Main among them the game takes it for a save from before its scripts ran and starts Startup too, which puts a
	// hundred quests' people away again)
	if (!main)
		if (cJSON* s = in.script("main", {}))
		{
			cJSON_AddNumberToObject(s, "ref", -1);
			cJSON_AddStringToObject(s, "item", "");
			cJSON_AddNumberToObject(s, "running", 1);
			cJSON_AddItemToArray(scripts, s);
		}
	cJSON_AddNumberToObject(root, "hour", hour + 24.0f * std::max(0, days - 1));
	cJSON_AddNumberToObject(root, "time", 0);

	// ---- where they have been
	cJSON *mapCells = cJSON_AddArrayToObject(root, "map_cells"), *mapKnown = cJSON_AddArrayToObject(root, "map_known");
	std::unordered_set<std::string> named;
	for (auto& c : seen)
	{
		cJSON_AddItemToArray(mapCells, cJSON_CreateNumber(World::mapCellKey(c.first, c.second)));
		const int at = w.gridCell(c.first, c.second);
		if (at >= 0 && !w.cells[at].name.empty() && named.insert(lowered(w.cells[at].name.str())).second)
			cJSON_AddItemToArray(mapKnown, cJSON_CreateString(lowered(w.cells[at].name.str()).c_str()));
	}

	if (!fogs.empty())
	{
		cJSON* omwFog = cJSON_AddObjectToObject(root, "map_fog_openmw");
		for (auto& f : fogs)
			if (!cJSON_GetObjectItem(omwFog, f.first.c_str()))
				cJSON_AddItemToObject(omwFog, f.first.c_str(), World::omwFogJson(f.second));
	}
	logf("openmw save: the maps of %d interiors brought over (each made the game's own the first time you're in it)%s",
		(int)fogs.size(), fogUnread ? (", " + std::to_string(fogUnread) + " of their pictures unread").c_str() : "");

	phase("the world's records");
	// ---- the objects
	cJSON *refs = cJSON_AddArrayToObject(root, "refs"), *dropped = cJSON_AddArrayToObject(root, "dropped"),
		*placed = cJSON_AddArrayToObject(root, "placed");
	int changed = 0, lost = 0;
	for (auto& c : cells)
	{
		const bool ours = w.cellIndex(c.first) >= 0;
		for (State& s : c.second)
		{
			const bool person = memcmp(s.type, "NPC_", 4) == 0, beast = memcmp(s.type, "CREA", 4) == 0, actor = person || beast;
			const std::string id = in.known(nameOf(s.id, s.id.made ? '?' : 'i'));
			const float* pos = s.hasNow ? s.now : s.at;
			const size_t first = person ? 27 : 0;            // (an NPC's skills come before its attributes)
			const Stat* health = actor && s.stats.size() > first + 8 ? &s.stats[first + 8] : nullptr;
			const Stat* fatigue = actor && s.stats.size() > first + 10 ? &s.stats[first + 10] : nullptr;
			const bool isDead = actor && (s.flags & 1);
			if (s.content < 0)
			{
				// made in play: an item put down, or someone a script brought (one a levelled spot rolled: it rolls again)
				const Object* o = g.object(id);
				if (!ours || s.count == 0 || !s.enabled)
					continue;
				if (!o && !in.madeIds.count(id))
				{
					in.drop("object " + id);
					continue;
				}
				cJSON* e = cJSON_CreateObject();
				cJSON_AddStringToObject(e, "id", id.c_str());
				cJSON_AddStringToObject(e, "c", c.first.c_str());
				cJSON_AddItemToObject(e, "pos", floatArray(pos, 3));
				cJSON_AddNumberToObject(e, "yaw", pos[5]);
				if (actor)
				{
					if (rolled.count(s.num) || !health)
					{
						cJSON_Delete(e);
						continue;
					}
					cJSON_AddNumberToObject(e, "health", now(health));
					cJSON_AddNumberToObject(e, "dead", isDead);
					if (s.hasPack || s.custom)
						cJSON_AddItemToObject(e, "contents", in.contents(s.pack));
					cJSON_AddItemToArray(placed, e);
				}
				else if (o && (o->recType == REC_CONT || o->recType == REC_ACTI || o->recType == REC_DOOR || o->recType == REC_STAT))
					cJSON_Delete(e);
				else
				{
					cJSON_AddNumberToObject(e, "n", abs(s.count));
					in.addWear(e, id, s.wear, s.charge, s.soul, "cond");
					cJSON_AddItemToArray(dropped, e);
				}
				continue;
			}
			const std::pair<int, int> at = places[keyOf(s.num, s.content)];
			if (at.first < 0)
			{
				lost++;
				continue;
			}
			const bool box = memcmp(s.type, "CONT", 4) == 0, door = memcmp(s.type, "DOOR", 4) == 0;
			float shift = 0.0f, turn = 0.0f;
			for (int k = 0; s.hasNow && k < 3; k++)
				shift = fmaxf(shift, fabsf(s.now[k] - s.at[k])), turn = fmaxf(turn, fabsf(remainderf(s.now[k + 3] - s.at[k + 3], 6.2831853f)));
			cJSON* e = cJSON_CreateObject();
			bool any = false;
			auto num = [&](const char* k, double v) { cJSON_AddNumberToObject(e, k, v); any = true; };
			if (!s.enabled)
				num("enabled", 0);
			if (s.count == 0)
			{
				if (actor)
					num("dead", 1);
				if (box || door || (!actor && !g.object(id)))
					num("enabled", 0);
				else
					num("taken", 1);
			}
			if (box || door)
			{
				// (a lock below zero: unlocked, its level kept, as both games have it)
				cJSON_AddNumberToObject(e, "lock", s.lock);
				if (!s.trap)
					cJSON_AddNumberToObject(e, "disarmed", 1);
				any = true;
			}
			if (actor)
			{
				if (isDead && s.count != 0)
					num("dead", 1);
				if (health)
					num("health", now(health));
				if (fatigue)
					num("fatigue", now(fatigue));
				if (s.disposition >= 0 && person)
					num("disp", s.disposition);
				if (s.flags & 0x10)
					num("talked", 1);
				if (s.gold >= 0)
					num("gold", s.gold);
				if (s.ai.size() > 1 && s.ai[1] >= 0)
					num("fight", s.ai[1]);
				if (shift > 0.01f || files[at.first] != c.first)
				{
					cJSON_AddItemToObject(e, "pos", floatArray(pos, 3));
					num("yaw", pos[5]);
				}
				if (files[at.first] != c.first && ours)
					cJSON_AddStringToObject(e, "at", c.first.c_str());
			}
			else if (door && !s.teleports && shift < 0.5f && turn > 0.1f)
				num("door", 1.5708);                            // (standing open)
			else if (shift > 0.01f || (turn > 1e-3f && !door))
			{
				cJSON_AddItemToObject(e, "opos", floatArray(s.now, 3));
				cJSON_AddItemToObject(e, "orot", floatArray(s.now + 3, 3));
				any = true;
			}
			if ((s.hasPack || s.custom) && (actor || box))
			{
				cJSON_AddItemToObject(e, "contents", in.contents(s.pack));
				any = true;
			}
			if (any)
			{
				cJSON_AddStringToObject(e, "c", files[at.first].c_str());
				cJSON_AddNumberToObject(e, "i", at.second);
				cJSON_AddStringToObject(e, "id", id.c_str());
				cJSON_AddItemToArray(refs, e);
				changed++;
			}
			else
				cJSON_Delete(e);
			const Object* o = g.object(id);
			if (!s.locals.empty() && o && !o->script.empty())
				if (cJSON* v = in.script(o->script.str(), s.locals))
				{
					cJSON_AddNumberToObject(v, "ref", at.second);
					cJSON_AddStringToObject(v, "ref_c", files[at.first].c_str());
					cJSON_AddStringToObject(v, "ref_id", id.c_str());
					cJSON_AddStringToObject(v, "item", "");
					cJSON_AddNumberToObject(v, "running", 1);
					cJSON_AddItemToArray(scripts, v);
				}
		}
	}
	phase("the objects and the rest");
	logf("openmw save: its parts (ms):%s", phases.c_str());
	logf("openmw save: %s (format %d): %s, level %d %s %s in %s: %d items, %d spells, %d journal entries, %d lines of talk, %d objects changed, "
		"%d scripts, %d dropped, %d placed, in %llu ms", path.c_str(), format, name.c_str(), std::max(1, me.level), rd->name.c_str(), cd->name.c_str(),
		cell.c_str(), cJSON_GetArraySize(inventory), cJSON_GetArraySize(known), entries, lines, changed, cJSON_GetArraySize(scripts),
		cJSON_GetArraySize(dropped), cJSON_GetArraySize(placed), sysTimeMs() - began);
	if (in.left || lost)
		logf("openmw save: left out: %d things of mods', %d objects not found", in.left, lost);
	g_omwProblem.clear();
	g_omwLeftOut = in.left;
	for (auto& s : in.leftOut)
		logf("openmw save: left out: %s", s.c_str());
	return root;
}
