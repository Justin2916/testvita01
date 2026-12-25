// The world map's marker sizes (#35, source/mwgui/maplabels.hpp): the count made once against the count before #35
// (every place against every cell), over made-up worlds with the awkward names a game or its mods can give: names that
// differ only in case, empty names, an empty place, interiors with an exterior's name, the same place twice, names with
// spaces at either end, punctuation, apostrophes, accented bytes (UTF-8 and Windows-1252), a NUL inside a place's text,
// a name that is another's start, a mod's cells added after the game's, and some thousands of cells and places. Each
// world is checked with the game's lower-casing and with others (the counts must agree whatever the lower-casing).
// Built and run by tools/test/maplabels_check.py. Exit 0 when every count agrees
#include "mwgui/maplabels.hpp"

#include <cstdio>
#include <random>
#include <string>
#include <vector>

struct Label { std::string text; };
struct Cell { std::string name; bool interior; };

// (mwworld/esmstore.cpp's lower, as it is)
static std::string gameLower(const std::string& s)
{
	std::string out = s;
	for (auto& c : out)
		if (c >= 'A' && c <= 'Z')
			c = c - 'A' + 'a';
	return out;
}
static std::string sameCase(const std::string& s) { return s; }
static std::string allOne(const std::string&) { return "x"; }
static std::string firstTwo(const std::string& s) { return gameLower(s.substr(0, 2)); }

static unsigned s_worlds = 0, s_places = 0, s_failed = 0;

template <class Lower>
static void check(const char* what, const std::vector<Label>& labels, const std::vector<Cell>& cells, Lower low)
{
	const std::vector<int> now = mapLabelCellCounts(labels, cells, low), before = mapLabelCellCountsBefore35(labels, cells, low);
	s_worlds++;
	s_places += (unsigned)labels.size();
	if (now.size() != before.size())
	{
		printf("FAIL %s: %zu counts, %zu before\n", what, now.size(), before.size());
		s_failed++;
		return;
	}
	for (size_t k = 0; k < now.size(); k++)
		if (now[k] != before[k])
		{
			if (s_failed++ < 20)
				printf("FAIL %s: place %zu \"%s\": %d, before %d\n", what, k, labels[k].text.c_str(), now[k], before[k]);
		}
}

static void checkAll(const char* what, const std::vector<Label>& labels, const std::vector<Cell>& cells)
{
	check(what, labels, cells, gameLower);
	check(what, labels, cells, sameCase);
	check(what, labels, cells, allOne);
	check(what, labels, cells, firstTwo);
}

int main()
{
	// The awkward names, by hand: what each place must count is also stated, with the game's lower-casing
	std::vector<Cell> cells = {
		{ "Balmora", false }, { "balmora", false }, { "BALMORA", false }, { "Balmora", true },     // (the interior: not counted)
		{ "", false }, { "", false }, { "", true },
		{ "Vivec", false }, { "Vivec, Arena", false }, { " Vivec", false }, { "Vivec ", false },
		{ "Ald'ruhn", false }, { "Ald'Ruhn", false }, { "Ald-ruhn", false },
		{ "Sadrith Mora", false }, { "SadrithMora", false },
		{ "M\xc3\xa1r Gaan", false }, { "M\xc3\x81r Gaan", false },     // (UTF-8 á and Á: not lower-cased, so not the same)
		{ "Gnisis\xe9", false }, { "GNISIS\xe9", false },                  // (Windows-1252 é)
		{ "Ebonheart", false }, { "Ebon", false },
		// a mod's cells, after the game's: more of a town, a new place, an interior of a new place's name
		{ "Balmora", false }, { "Tel Mora Isle", false }, { "Tel Mora Isle", false }, { "Tel Mora Isle", true },
	};
	std::vector<Label> labels = { { "Balmora" }, { "BalMora" }, { "" }, { "Vivec" }, { "Vivec, Arena" }, { "Ald'ruhn" },
		{ "Sadrith Mora" }, { "m\xc3\xa1r gaan" }, { "gnisis\xe9" }, { "Ebon" }, { "Ebonheart" }, { "Tel Mora Isle" },
		{ "Nowhere" }, { "Balmora" }, { std::string("Vivec\0x", 7) }, { " Vivec" } };
	const int want[] = { 4, 4, 2, 1, 1, 2, 1, 1, 2, 1, 1, 2, 0, 4, 0, 1 };
	checkAll("the awkward names", labels, cells);
	const std::vector<int> got = mapLabelCellCounts(labels, cells, gameLower);
	for (size_t k = 0; k < labels.size(); k++)
		if (got[k] != want[k])
		{
			printf("FAIL the awkward names: \"%s\" counted %d, should be %d\n", labels[k].text.c_str(), got[k], want[k]);
			s_failed++;
		}
	// Nothing at all, places with no cells, cells with no places
	checkAll("no places, no cells", {}, {});
	checkAll("places, no cells", labels, {});
	checkAll("cells, no places", {}, cells);

	// Made-up worlds: names drawn from a small pool (so many share), each in a random case, some interiors, some places
	// for names no cell has; up to a Morrowind with both add-ons and mods (~3,000 cells, ~600 places)
	const char* const pool[] = { "Balmora", "Vivec", "Caldera", "Pelagiad", "Suran", "Ald'ruhn", "Maar Gan", "Gnisis",
		"Sadrith Mora", "Tel Mora", "Ebonheart", "Seyda Neen", "Molag Mar", "Dagon Fel", "Khuul", "Raven Rock",
		"Skaal Village", "Fort Frostmoth", "", " ", "Ascadian Isles Region", "West Gash Region", "Bitter Coast Region",
		"Mournhold", "Old Ebonheart", "Firewatch", "Akamora", "Necrom", "Ald Iuval", "Sailen", "Vos", "Tel Vos" };
	const int poolSize = (int)(sizeof(pool) / sizeof(pool[0]));
	std::mt19937 rng(35);
	auto randomCase = [&](std::string s) {
		for (auto& c : s)
			if (rng() % 3 == 0)
				c = (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
		return s;
	};
	for (int world = 0; world < 300; world++)
	{
		const int nCells = world < 290 ? (int)(rng() % 400) : 3000, nLabels = world < 290 ? (int)(rng() % 80) : 600;
		std::vector<Cell> wc;
		std::vector<Label> wl;
		for (int i = 0; i < nCells; i++)
		{
			std::string n = pool[rng() % poolSize];
			if (rng() % 7 == 0)
				n += rng() % 2 ? ", Temple" : " ";
			wc.push_back({ randomCase(n), rng() % 3 == 0 });
		}
		for (int i = 0; i < nLabels; i++)
		{
			std::string n = rng() % 9 == 0 ? "Not a cell " + std::to_string(i) : std::string(pool[rng() % poolSize]);
			wl.push_back({ randomCase(n) });
		}
		checkAll(world < 290 ? "a made-up world" : "a made-up world of Morrowind's size", wl, wc);
	}
	printf("%u worlds checked, %u places counted: %s\n", s_worlds, s_places, s_failed ? "DIFFERENCES" : "every count the same as before #35");
	printf("%s\n", s_failed ? "FAIL" : "PASS");
	return s_failed ? 1 : 0;
}
