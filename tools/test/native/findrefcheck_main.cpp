// (#42) tools/test/findrefcheck.py's run: World::findRef, the lookup of the object a script or an AI package names, on
// the game's own code, against a plain scan of every slot with the same rules of choice. Cells' objects come in,
// spawned ones fill freed slots, a levelled spot changes its id, the index is marked stale, cells load and unload; every
// few steps every id is looked up (any letter case, ids nobody has, with and without a caller). Then the time a lookup
// takes with thousands of slots filled since the index was built.
#include <chrono>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "mwbase/session.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

// The rules findRef chooses by, over every slot in slot order (no index)
static int plain(const World& w, const std::string& id, int near)
{
	std::string low = id;
	for (char& c : low)
		c = c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
	std::vector<int> found;
	for (int i = 0; i < (int)w.refs.size(); i++)
		if (!w.refs[i].idLower.empty() && low == w.refs[i].idLower.c_str())
			found.push_back(i);
	int other = -1, activeOther = -1, otherSame = -1, otherOutside = -1;
	const bool placed = near >= 0 && near < (int)w.refs.size() && w.refs[near].cell >= 0;
	for (int i : found)
	{
		if (w.active(i))
		{
			if (!placed || w.sameSpace(i, near))
				return i;
			if (activeOther < 0)
				activeOther = i;
		}
		if (other < 0)
			other = i;
		if (otherSame < 0 && placed && w.sameSpace(i, near))
			otherSame = i;
		const int c = w.refs[i].cell;
		if (otherOutside < 0 && c >= 0 && c < (int)w.cells.size() && !w.cells[c].interior)
			otherOutside = i;
	}
	if (activeOther >= 0)
		return activeOther;
	return otherSame >= 0 ? otherSame : otherOutside >= 0 ? otherOutside : other;
}

int main()
{
	auto s = std::make_unique<Session>();
	World& w = s->w;
	const int kCells = 12;
	w.cells.resize(kCells);
	std::vector<LoadedCell> live(kCells);
	for (int c = 0; c < kCells; c++)
	{
		w.cells[c].interior = c % 3 == 0;
		live[c].index = c;
	}
	std::vector<std::string> ids;
	for (int i = 0; i < 60; i++)
		ids.push_back("thing_" + std::to_string(i));
	std::mt19937 rng(42);
	auto pick = [&](int n) { return (int)(rng() % (unsigned)n); };
	auto setId = [&](int slot, const std::string& id) {
		w.refs[slot].id = id;
		w.refs[slot].idLower = id;
		w.refs[slot].cell = pick(kCells);
		w.refs[slot].at = -1;
	};
	long long asked = 0, wrong = 0;
	auto askAll = [&]() {
		for (int k = 0; k < 40; k++)
		{
			std::string id = pick(10) == 0 ? "nobody_" + std::to_string(pick(5)) : ids[pick((int)ids.size())];
			if (pick(4) == 0)
				for (char& c : id)
					c = c >= 'a' && c <= 'z' && pick(2) ? c - 'a' + 'A' : c;
			const int near = w.refs.empty() || pick(3) == 0 ? -1 : pick((int)w.refs.size());
			const int got = w.findRef(id, near), want = plain(w, id, near);
			asked++;
			if (got != want)
			{
				if (wrong < 10)
					printf("differs: %s near %d: findRef %d, plain %d\n", id.c_str(), near, got, want);
				wrong++;
			}
		}
	};
	for (int step = 0; step < 6000; step++)
	{
		const int what = pick(10);
		if (what < 3 || w.refs.empty())
		{
			// a cell's objects: reported, then filled (as cellstore.cpp)
			const int base = (int)w.refs.size(), n = 1 + pick(120);
			w.refs.resize(base + n);
			w.refsChanged(base, n);
			for (int k = 0; k < n; k++)
				setId(base + k, ids[pick((int)ids.size())]);
		}
		else if (what < 5)
		{
			// a spawned or placed object in a freed slot (worldimp.cpp): filled, then reported
			const int slot = pick((int)w.refs.size());
			setId(slot, ids[pick((int)ids.size())]);
			w.refsChanged(slot, 1);
		}
		else if (what == 5)
		{
			// slots let go of (a cell evicted, a spawned one gone: freeRefSlots): emptied (a fresh Ref), the list cut back
			// when they were at its end; now and then a change nobody reported (the index marked stale)
			const int n = 1 + pick(150), first = pick((int)w.refs.size());
			for (int i = first; i < first + n && i < (int)w.refs.size(); i++)
			{
				w.refs[i] = Ref();
				w.refs[i].cell = -1;
			}
			w.refsFreed(n);
			if (first + n >= (int)w.refs.size() && pick(2))
				w.refs.resize(first);
			if (pick(20) == 0)
				w.refsChanged();
		}
		else
		{
			const int c = pick(kCells);
			w.cells[c].live = w.cells[c].live ? nullptr : &live[c];
		}
		if (step % 3 == 0)
			askAll();
	}
	printf("asked %lld differ %lld slots %d\n", asked, wrong, (int)w.refs.size());
	// The time a lookup takes in a world like the game's: 60,000 objects, nearly every id its own (a script names a
	// person), 5000 slots filled since the index was built (a busy town's cells streamed in). Beside it, the one-by-one
	// look through those 5000 that every lookup did before
	w.refs.clear();
	w.refsChanged();
	std::vector<std::string> names;
	for (int i = 0; i < 60000; i++)
		names.push_back("npc_" + std::to_string(i));
	w.refs.resize(55000);
	for (int i = 0; i < 55000; i++)
		setId(i, names[i]);
	w.findRef(names[0], -1);                        // (the index built)
	for (int c = 0; c < 50; c++)
	{
		const int base = (int)w.refs.size();
		w.refs.resize(base + 100);
		w.refsChanged(base, 100);
		for (int k = 0; k < 100; k++)
			setId(base + k, names[base + k]);
	}
	w.findRef(names[1], -1);                        // (the first lookup after takes the new slots in)
	int sink = 0;
	const int kLookups = 200000;
	auto t0 = std::chrono::steady_clock::now();
	for (int k = 0; k < kLookups; k++)
		sink += w.findRef(names[(k * 7919) % 60000], -1);
	const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / kLookups;
	t0 = std::chrono::steady_clock::now();
	for (int k = 0; k < kLookups / 20; k++)
	{
		const char* key = w.refs[(k * 7919) % 60000].idLower.c_str();
		for (int i = 55000; i < 60000; i++)
			sink += w.refs[i].idLower.c_str() == key;
	}
	const double oldUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / (kLookups / 20);
	printf("lookup-us %.3f old-scan-us %.3f (sink %d)\n", us, oldUs, sink & 1);
	return 0;
}
