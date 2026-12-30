// (#39) People and the floor as their cells come in, on the game's own code (Session::actorGravity, mwphysics/
// movementsolver.cpp): a made-up Vivec bridge whose deck is the next cell's (a walkway at 2047, a floor inside the deck
// at 1994, the sea bed at -95), as #38's logs showed the ordinator: "falls from 2048 (floor -95)", then 53 under the
// walkway for good. Built by tools/test/gravitycheck.py with the PC build's objects. One line a case:
// "<case> <feet z after> <falling 0/1>", then the game's own log lines
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "mwbase/session.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

// A collision mesh from quads (x0 y0 x1 y1 z), in the older cell format collisionRead still takes (plain floats, one
// grid bucket holding every triangle)
static void mesh(CollisionMesh& m, const std::vector<std::array<float, 5>>& quads)
{
	std::vector<float> v;
	std::vector<u32> t;
	for (auto& q : quads)
	{
		const u32 b = (u32)v.size() / 3;
		const float c[4][2] = { { q[0], q[1] }, { q[2], q[1] }, { q[2], q[3] }, { q[0], q[3] } };
		for (auto& p : c)
			v.insert(v.end(), { p[0], p[1], q[4] });
		t.insert(t.end(), { b, b + 1, b + 2, b, b + 2, b + 3 });
	}
	FILE* f = tmpfile();
	u32 n = (u32)v.size() / 3;
	fwrite(&n, 4, 1, f);
	fwrite(v.data(), 4, v.size(), f);
	n = (u32)t.size() / 3;
	fwrite(&n, 4, 1, f);
	fwrite(t.data(), 4, t.size(), f);
	const float grid[3] = { 0.0f, -131072.0f, 131072.0f };
	fwrite(grid, 4, 3, f);
	const u32 nx = 1, ny = 1, start[2] = { 0, n };
	fwrite(&nx, 4, 1, f);
	fwrite(&ny, 4, 1, f);
	fwrite(start, 4, 2, f);
	for (u32 i = 0; i < n; i++)
		fwrite(&i, 4, 1, f);
	rewind(f);
	if (!collisionRead(m, f, 5))
		printf("FAIL the made-up collision didn't read\n");
	fclose(f);
}

struct Case
{
	std::unique_ptr<Session> s;
	LoadedCell own, deck;
};

// The ordinator's cell (3, -11) and the deck's (3, -12), the deck's loaded or not; extra quads in the deck's cell
static Case world(bool deckLoaded, float feet, float placed, std::vector<std::array<float, 5>> deckQuads)
{
	Case c;
	c.s = std::make_unique<Session>();
	World& w = c.s->w;
	w.game.actors.resize(1);
	w.cells.resize(2);
	w.cells[0].interior = w.cells[1].interior = false;
	w.cells[0].gx = 3, w.cells[0].gy = -11;
	w.cells[1].gx = 3, w.cells[1].gy = -12;
	w.gridIndex[((long long)3 << 32) ^ (unsigned)-11] = 0;
	w.gridIndex[((long long)3 << 32) ^ (unsigned)-12] = 1;
	w.current = 0;
	c.own.index = 0;
	c.deck.index = 1;
	mesh(c.own.cell.collision, { { 20000, -100000, 40000, -80000, -95 } });
	mesh(c.deck.cell.collision, deckQuads);
	w.cells[0].live = &c.own;
	w.loaded = { &c.own };
	if (deckLoaded)
	{
		w.cells[1].live = &c.deck;
		w.loaded.push_back(&c.deck);
	}
	Ref r;
	r.id = "ordinator wander";
	r.recType = REC_NPC_;
	r.actor = 0;
	r.cell = 0;
	r.cellActor = -1;
	r.pos[0] = r.start[0] = 32726.0f;
	r.pos[1] = r.start[1] = -87936.0f;
	r.pos[2] = feet;
	r.start[2] = placed;
	w.refs.push_back(r);
	w.loadedActors = { 0 };
	return c;
}

static void run(Case& c, float seconds)
{
	for (float t = 0.0f; t < seconds; t += 1.0f / 30.0f)
		c.s->actorGravity(1.0f / 30.0f);
}

static void report(const char* name, Case& c)
{
	const Ref& r = c.s->w.refs[0];
	printf("%s %.0f %d\n", name, r.pos[2], r.falling ? 1 : 0);
}

static const std::vector<std::array<float, 5>> kBridge = {
	{ 32000, -89000, 33600, -87000, 2047 },     // the walkway
	{ 32000, -89000, 33600, -87000, 1994 },     // the floor inside the deck
};

int main()
{
	// 1. Placed on the walkway, its cell in before the deck's: held, then on the walkway when the deck's cell comes
	{
		Case c = world(false, 2048, 2048, kBridge);
		run(c, 2.0f);
		report("held-while-the-deck-is-out", c);
		World& w = c.s->w;
		w.cells[1].live = &c.deck;
		w.loaded.push_back(&c.deck);
		run(c, 1.0f);
		report("on-the-walkway-when-it-comes", c);
	}
	// 2. As the saves hold him: feet in the deck, placed on the walkway: put back on it
	{
		Case c = world(true, 1994, 2048, kBridge);
		run(c, 1.0f);
		report("out-of-the-deck", c);
	}
	// 3. As 2, with no room over the walkway (a ceiling 60 over it): left where he is
	{
		auto q = kBridge;
		q.push_back({ 32000, -89000, 33600, -87000, 2107 });
		Case c = world(true, 1994, 2048, q);
		run(c, 1.0f);
		report("no-room-over-it", c);
	}
	// 4. A merchant placed on the floor of the deck's level with a counter top 70 over his feet: never put on it
	{
		Case c = world(true, 1994, 1994, { { 32000, -89000, 33600, -87000, 1994 }, { 32700, -87960, 32760, -87900, 2064 } });
		run(c, 1.0f);
		report("behind-a-counter", c);
	}
	// 5. Placed on the walkway, settled there before, the deck's cell going away: falls as ever (a real fall is a fall)
	{
		Case c = world(true, 2047, 2048, kBridge);
		run(c, 0.5f);
		World& w = c.s->w;
		w.cells[1].live = nullptr;
		w.loaded.pop_back();
		run(c, 0.2f);
		report("settled-then-the-floor-goes", c);
	}
	// 6. An interior has no cells round it: a person with no floor under it falls as ever
	{
		Case c = world(false, 2048, 2048, kBridge);
		c.s->w.cells[0].interior = true;
		run(c, 0.2f);
		report("interior-no-floor", c);
	}
	return 0;
}
