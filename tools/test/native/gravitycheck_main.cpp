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
	// 7. (#39) Creatures and the water: a made-up shore, deep water to dry land in strips 100 wide along x (the sea at 0):
	// -200, -130, -100, -70, -30, then land at 10. One step of 100 along x from where each stands; "moved" when it went
	{
		const std::vector<std::array<float, 5>> shore = {
			{ 30000, -89000, 32300, -87000, -200 }, { 32300, -89000, 32400, -87000, -130 },
			{ 32400, -89000, 32500, -87000, -100 }, { 32500, -89000, 32600, -87000, -70 },
			{ 32600, -89000, 32700, -87000, -30 }, { 32700, -89000, 34000, -87000, 10 } };
		struct Step { const char* name; unsigned flags; float x, z, dir; };
		const Step steps[] = {
			{ "fish-along-deep-water", 0x90, 32250, -150, 1 },
			{ "fish-into-the-shallows", 0x90, 32550, -60, 1 },
			{ "fish-on-land-down-to-the-water", 0x90, 32750, 10, -1 },
			{ "fish-on-land-further-up", 0x90, 32750, 10, 1 },
			{ "guar-wading-in", 0xC0, 32750, 10, -1 },
			{ "guar-into-deep-water", 0xC0, 32650, -30, -1 },
			{ "guar-under-water-back-out", 0xC0, 32450, -100, 1 },
			{ "swims-and-walks-into-deep-water", 0xD0, 32650, -30, -1 },
		};
		for (const Step& st : steps)
		{
			Case c = world(true, st.z, st.z, {});
			World& w = c.s->w;
			mesh(c.own.cell.collision, shore);
			c.own.cell.flags |= CELL_WATER;
			c.own.cell.waterZ = 0.0f;
			w.game.actors[0].creature = true;
			w.game.actors[0].afloat = (u8)st.flags;
			Ref& r = w.refs[0];
			r.id = st.name;
			r.recType = REC_CREA;
			r.pos[0] = r.start[0] = st.x;
			const float x0 = r.pos[0];
			c.s->npcStep(0, c.own.cell, st.dir, 0.0f, 100.0f);
			printf("%s %d %.0f\n", st.name, fabsf(r.pos[0] - x0) > 50.0f ? 1 : 0, r.pos[2]);
		}
	}
	// 8. (#39) The walk / run / fly cycle's pace (mwrender/animation.cpp actorAdvance): a cycle whose root goes 300 a second,
	// posed every other frame at 30 fps; "pace <case> <rate>" after 2 s
	{
		struct Pace { const char* name; float asked, xy, z; };
		const Pace paces[] = {
			{ "pace-running", 300, 300, 0 },           // goes as fast as its cycle: 1
			{ "pace-held-up", 300, 0, 0 },             // asked to go, held against something: its pace, 1 (was half)
			{ "pace-diving", 0, 0, -300 },             // straight down at 300 (a racer's dive): 1 (was half)
			{ "pace-standing", 0, 0, 0 },              // nothing asked, nothing moved: the slowest, half, as before
			{ "pace-slow-crawl", 150, 150, 0 },        // a slow crawl: half, as before (the Kwama Forager's)
		};
		for (const Pace& pc : paces)
		{
			ActorSet set;
			set.skeletons.resize(1);
			Skeleton& sk = set.skeletons[0];
			SkelBone b = {};
			strcpy(b.name, "Bip01");
			b.parent = -1;
			b.rest[0] = b.rest[5] = b.rest[10] = 1.0f;
			sk.bones.push_back(b);
			sk.trackOfBone.push_back(-1);
			AnimGroup g = {};
			strncpy(g.name, "RunForward", sizeof(g.name));
			g.start = 0.0f, g.loopStart = 0.0f, g.loopStop = 1.0f, g.stop = 1.0f;
			sk.groups.push_back(g);
			sk.groupSpeed.push_back(300.0f);
			set.actors.resize(1);
			Actor& a = set.actors[0];
			a.skeleton = 0;
			a.group = 0;
			a.mode = ANIM_LOOP;
			a.loopsLeft = -1;
			a.place[0] = a.place[5] = a.place[10] = 1.0f;
			const float dt = 1.0f / 30.0f;
			for (int f = 0; f < 60; f++)
			{
				a.place[3] += pc.xy * dt;
				a.place[11] += pc.z * dt;
				a.wantDist += pc.asked * dt;
				if (f % 2 == 1)
					actorAdvance(set, a, 2.0f * dt);
			}
			printf("pace %s %.2f\n", pc.name, a.rate);
		}
	}
	return 0;
}
