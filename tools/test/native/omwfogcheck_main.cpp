// (#39) OpenMW saves' interior maps, on the game's own code: the importer's PNG reader (omwPngAlpha), the waiting map's
// save and load (World::omwFogJson / omwFogRead) and its laying onto ours the first time the player is in the interior
// (Session::revealLocalMap). Built and fed by tools/test/omwfogcheck.py with the PC build's objects. Reads cases.txt:
//   png <file>                          -> "png <file> <w> <h> <alpha hex, 2 digits a square>" or "png <file> fail"
//   room <name> <json file> <minX> <minY> <size> <feetX> <feetY> <ours: - or 1024 hex digits>
//                                       -> "room <name> <fog: 1024 hex digits> <waiting map left 0/1> <round trip 0/1>"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "extern/cjson/cJSON.h"
#include "mwbase/session.hpp"
#include "mwstate/omwsave.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

static std::string readAll(const std::string& path)
{
	std::string s;
	FILE* f = fopen(path.c_str(), "rb");
	if (!f)
		return s;
	char b[65536];
	size_t n;
	while ((n = fread(b, 1, sizeof(b), f)) > 0)
		s.append(b, n);
	fclose(f);
	return s;
}

// The words of a line, and the next as a number
struct Words
{
	std::vector<std::string> w;
	size_t at = 0;
	explicit Words(const std::string& line)
	{
		size_t i = 0;
		while (i < line.size())
		{
			while (i < line.size() && line[i] == ' ')
				i++;
			size_t j = i;
			while (j < line.size() && line[j] != ' ')
				j++;
			if (j > i)
				w.push_back(line.substr(i, j - i));
			i = j;
		}
	}
	std::string next() { return at < w.size() ? w[at++] : std::string(); }
	float num() { return (float)atof(next().c_str()); }
};

static bool same(const World::OmwFog& a, const World::OmwFog& b)
{
	if (a.res != b.res || a.at != b.at || a.tex != b.tex || fabsf(a.angle - b.angle) > 1e-5f)
		return false;
	for (int k = 0; k < 4; k++)
		if (fabsf(a.bounds[k] - b.bounds[k]) > 1e-2f)
			return false;
	return fabsf(a.center[0] - b.center[0]) < 1e-2f && fabsf(a.center[1] - b.center[1]) < 1e-2f;
}

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	const std::string all = readAll(argv[1]);
	for (size_t from = 0; from < all.size();)
	{
		size_t end = all.find('\n', from);
		if (end == std::string::npos)
			end = all.size();
		Words in(all.substr(from, end - from));
		from = end + 1;
		const std::string kind = in.next();
		if (kind == "png")
		{
			const std::string file = in.next();
			const std::string bytes = readAll(file);
			int w = 0, h = 0;
			std::vector<unsigned char> alpha;
			if (!omwPngAlpha((const unsigned char*)bytes.data(), (unsigned)bytes.size(), w, h, alpha))
			{
				printf("png %s fail\n", file.c_str());
				continue;
			}
			std::string hex;
			for (unsigned char a : alpha)
			{
				char b[3];
				snprintf(b, sizeof(b), "%02x", a);
				hex += b;
			}
			printf("png %s %d %d %s\n", file.c_str(), w, h, hex.c_str());
		}
		else if (kind == "room")
		{
			const std::string name = in.next(), json = in.next();
			const float minX = in.num(), minY = in.num(), size = in.num(), feetX = in.num(), feetY = in.num();
			const std::string ours = in.next();
			cJSON* j = cJSON_Parse(readAll(json).c_str());
			World::OmwFog fog, again;
			const bool read = j && World::omwFogRead(j, fog);
			cJSON_Delete(j);
			if (!read)
			{
				printf("room %s unread\n", name.c_str());
				continue;
			}
			// (the save's way there and back)
			cJSON* out = World::omwFogJson(fog);
			const bool roundTrip = World::omwFogRead(out, again) && same(fog, again);
			cJSON_Delete(out);

			auto s = std::make_unique<Session>();
			World& w = s->w;
			LoadedCell room;
			CellBatch b = {};
			b.bmin[0] = minX + 32.0f, b.bmin[1] = minY + 32.0f, b.bmin[2] = 0.0f;
			b.bmax[0] = minX + size - 32.0f, b.bmax[1] = minY + size - 32.0f, b.bmax[2] = 100.0f;
			room.cell.batches.push_back(b);
			room.cell.flags |= CELL_INTERIOR;
			w.cells.resize(1);
			w.cells[0].interior = true;
			w.cells[0].name = name.c_str();
			w.cells[0].live = &room;
			room.index = 0;
			w.current = 0;
			w.loaded = { &room };
			w.player.feet[0] = feetX, w.player.feet[1] = feetY, w.player.feet[2] = 0.0f;
			w.mapFogOpenmw[name] = fog;
			if (ours != "-")
			{
				std::vector<u8>& f = w.mapFog[name];
				f.resize(World::kMapFog * World::kMapFog);
				for (size_t k = 0; k < f.size() && k < ours.size(); k++)
					f[k] = (u8)(ours[k] >= 'a' ? ours[k] - 'a' + 10 : ours[k] - '0');
			}
			s->revealLocalMap();
			std::string hex;
			for (u8 v : w.mapFog[name])
				hex += "0123456789abcdef"[v & 15];
			printf("room %s %s %d %d\n", name.c_str(), hex.c_str(), (int)w.mapFogOpenmw.count(name), roundTrip ? 1 : 0);
		}
	}
	return 0;
}
