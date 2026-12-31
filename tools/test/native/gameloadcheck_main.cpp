// (#42) tools/test/gameloadcheck.py's run: the made-up game data in argv[1] read by the game's own gameLoad twice,
// its JSON parsed in blocks (components/misc/jsonarena.hpp, as the game does from #42) and as before (every node a
// malloc), and what it read written out each time: the two must be the same
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <chrono>

#include "components/misc/jsonarena.hpp"
#include "mwworld/esmstore.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

static std::string digest(const GameData& g)
{
	std::string out;
	char line[512];
	for (const ActorDef& a : g.actors)
	{
		int skills = 0;
		for (int k = 0; k < 27; k++)
			skills += a.skills[k] * (k + 1);
		std::string spells, worn;
		for (auto& s : a.spells)
			spells += s + ",";
		for (auto& s : a.worn)
			worn += s + ",";
		snprintf(line, sizeof(line), "actor %s|%s|%s|%s|%s|%d|%d|%d|%s|%s|%s|%d\n", a.id.c_str(), a.name.c_str(),
			a.race.c_str(), a.cls.c_str(), a.faction.c_str(), a.level, skills, a.attributes[3], spells.c_str(),
			worn.c_str(), a.head.c_str(), (int)a.travel.size());
		out += line;
	}
	std::vector<std::string> objs;
	for (auto& kv : g.objects)
	{
		const Object& o = kv.second;
		std::string items;
		for (auto& it : o.items)
			items += std::to_string(it.first) + "x" + it.second.c_str() + ",";
		snprintf(line, sizeof(line), "object %s|%s|%s|%s|%.2f|%d|%s|%s\n", kv.first.c_str(), o.type.c_str(), o.name.c_str(),
			o.script.c_str(), o.weight, o.value, items.c_str(), o.text.str().c_str());
		objs.push_back(line);
	}
	std::sort(objs.begin(), objs.end());
	for (auto& l : objs)
		out += l;
	for (const Topic& t : g.topics)
	{
		snprintf(line, sizeof(line), "topic %s|%d|%d\n", t.name.c_str(), t.type, (int)t.infos.size());
		out += line;
	}
	std::vector<std::string> js;
	for (auto& kv : g.journals)
	{
		std::string e;
		for (auto& en : kv.second.entries)
			e += std::to_string(en.index) + ":" + en.text.str() + (en.finished ? "!" : "") + ";";
		js.push_back("journal " + kv.first + "|" + kv.second.name + "|" + e + "\n");
	}
	std::sort(js.begin(), js.end());
	for (auto& l : js)
		out += l;
	snprintf(line, sizeof(line), "counts actors %d objects %d topics %d journals %d gmst %d\n", (int)g.actors.size(),
		(int)g.objects.size(), (int)g.topics.size(), (int)g.journals.size(), (int)(g.gmstText.size() + g.gmstNum.size()));
	out += line;
	return out;
}

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	std::string got[2];
	size_t handed[2] = {};
	double ms[2] = { 1e9, 1e9 };
	// (each way three times, the quickest kept: the first read of the files is the disk's)
	for (int round = 0; round < 3; round++)
	for (int off = 0; off < 2; off++)
	{
		const size_t before = jsonArenaHandedOut();
		const auto t0 = std::chrono::steady_clock::now();
		jsonArenaSetOff(off != 0);
		GameData g;
		if (!gameLoad(g, argv[1]))
		{
			printf("FAIL gameLoad said no (%s)\n", off ? "as before" : "in blocks");
			return 1;
		}
		const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		ms[off] = took < ms[off] ? took : ms[off];
		got[off] = digest(g);
		handed[off] = jsonArenaHandedOut() - before;
	}
	FILE* f = fopen("digest.txt", "w");
	if (f)
	{
		fputs(got[0].c_str(), f);
		fclose(f);
	}
	const char* c = strstr(got[0].c_str(), "counts ");
	printf("%s", c ? c : "counts none\n");
	printf("same %d bytes %d\n", got[0] == got[1] ? 1 : 0, (int)got[0].size());
	printf("load-ms %.1f as the game does, %.1f as before\n", ms[0], ms[1]);
	printf("blocks %u KB as the game does, %u KB as before\n", (unsigned)(handed[0] / 1024), (unsigned)(handed[1] / 1024));
	return 0;
}
