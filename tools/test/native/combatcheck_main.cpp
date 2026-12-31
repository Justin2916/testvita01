// (#40) The fight's AI frame by frame, on the game's own code (Session::combatUpdate and actorGravity, as a frame runs
// them): a made-up shore of 3 x 3 exterior cells, the sea to the west, land to the east, a wall and a ledge on the land,
// and fish, dreugh, land creatures, fliers, a biped, people, a guard, a follower of the player and a creature's
// followers on it. The player goes a set way through it: on land, into the shallows, swimming, levitating over the
// water and over the land, walking on the water, up on the ledge and behind the wall, striking a creature on the way.
// Built by tools/test/combatcheck.py with the PC build's objects. Prints, every third frame, each actor's state: what
// it does (idle or fighting, fleeing, its foe), where it stands and faces, its blow and its timers; then the player's
// health and the counts of the sight lines asked. The game's speed-ups (#40) leave every line as it was (the script
// compares with the trace taken from the code before them); the gameplay changes are read from it line by line
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "components/debug/profile.hpp"
#include "mwbase/session.hpp"
#include "mwmechanics/fightterm.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

static const float kCell = 8192.0f;

struct Tri
{
	float p[3][3];
};

// A collision mesh from triangles, bucketed on a grid of 512 over its cell, in the cell format collisionRead takes
// (version 5: plain floats)
static void mesh(CollisionMesh& m, const std::vector<Tri>& tris, float ox, float oy)
{
	const float cs = 512.0f;
	const u32 n = 16;
	std::vector<float> v;
	std::vector<u32> t;
	std::vector<std::vector<u32>> buckets(n * n);
	for (const Tri& tr : tris)
	{
		const u32 b = (u32)v.size() / 3, k = (u32)t.size() / 3;
		float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
		for (int c = 0; c < 3; c++)
		{
			v.insert(v.end(), { tr.p[c][0], tr.p[c][1], tr.p[c][2] });
			for (int a = 0; a < 2; a++)
				lo[a] = fminf(lo[a], tr.p[c][a]), hi[a] = fmaxf(hi[a], tr.p[c][a]);
		}
		t.insert(t.end(), { b, b + 1, b + 2 });
		int x0 = (int)floorf((lo[0] - ox) / cs), x1 = (int)floorf((hi[0] - ox) / cs);
		int y0 = (int)floorf((lo[1] - oy) / cs), y1 = (int)floorf((hi[1] - oy) / cs);
		for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < (int)n; y++)
			for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < (int)n; x++)
				buckets[y * n + x].push_back(k);
	}
	FILE* f = tmpfile();
	u32 nv = (u32)v.size() / 3;
	fwrite(&nv, 4, 1, f);
	fwrite(v.data(), 4, v.size(), f);
	u32 nt = (u32)t.size() / 3;
	fwrite(&nt, 4, 1, f);
	fwrite(t.data(), 4, t.size(), f);
	const float grid[3] = { ox, oy, cs };
	fwrite(grid, 4, 3, f);
	fwrite(&n, 4, 1, f);
	fwrite(&n, 4, 1, f);
	u32 at = 0;
	for (auto& bk : buckets)
	{
		fwrite(&at, 4, 1, f);
		at += (u32)bk.size();
	}
	fwrite(&at, 4, 1, f);
	for (auto& bk : buckets)
		fwrite(bk.data(), 4, bk.size(), f);
	rewind(f);
	if (!collisionRead(m, f, 5))
		printf("FAIL the made-up collision didn't read\n");
	fclose(f);
}

static void quad(std::vector<Tri>& out, const float a[3], const float b[3], const float c[3], const float d[3])
{
	Tri t1, t2;
	memcpy(t1.p[0], a, 12), memcpy(t1.p[1], b, 12), memcpy(t1.p[2], c, 12);
	memcpy(t2.p[0], a, 12), memcpy(t2.p[1], c, 12), memcpy(t2.p[2], d, 12);
	out.push_back(t1);
	out.push_back(t2);
}

// The land's height: the sea bed (-400) west of x 9000, rising to 40 by x 11000, then land with a gentle swell
static float ground(float x, float y)
{
	if (x < 9000.0f)
		return -400.0f + 20.0f * sinf(y * 0.001f);
	if (x < 11000.0f)
		return -400.0f + 440.0f * (x - 9000.0f) / 2000.0f;
	return 40.0f + 15.0f * sinf(x * 0.002f) * cosf(y * 0.0015f);
}

// A box's sides and top (a wall, the ledge)
static void box(std::vector<Tri>& out, float x0, float y0, float x1, float y1, float z0, float z1)
{
	const float c[8][3] = { { x0, y0, z0 }, { x1, y0, z0 }, { x1, y1, z0 }, { x0, y1, z0 }, { x0, y0, z1 }, { x1, y0, z1 },
		{ x1, y1, z1 }, { x0, y1, z1 } };
	quad(out, c[0], c[1], c[5], c[4]);
	quad(out, c[1], c[2], c[6], c[5]);
	quad(out, c[2], c[3], c[7], c[6]);
	quad(out, c[3], c[0], c[4], c[7]);
	quad(out, c[4], c[5], c[6], c[7]);
}

struct Shore
{
	std::unique_ptr<Session> s;
	std::vector<std::unique_ptr<LoadedCell>> cells;
};

static bool g_archers = false;   // ("archers": the scene with two archers, below)
// ("windup": the bandits' blows carry their wind-up marks, as tools/convert/actors.py writes them for people from #41 on:
// "Attack1hW" and so on, min attack 0.1, max attack 0.4, min hit 0.45 and the hit 0.5 into the 1.5 s blow. Without it
// the blows have none, as data converted before #41, and the run is build 40's)
static bool g_windup = false;
static const float kMinAttack = 0.1f, kMaxAttack = 0.4f, kMinHit = 0.45f;

static int addActor(World& w, const char* id, bool creature, unsigned flags, int fight, float x, float y, int cellOf)
{
	ActorDef d;
	d.id = Atom(id);
	d.name = Atom(id);
	d.creature = creature;
	d.afloat = (u8)flags;
	d.fight = fight;
	d.health = 400;
	d.attack = { { 1, 3 }, { 1, 3 }, { 1, 3 } };
	d.skills[19] = 20;
	w.game.actors.push_back(d);
	Ref r;
	r.id = Atom(id);
	r.idLower = Atom(id);
	r.recType = creature ? REC_CREA : REC_NPC_;
	r.actor = (int)w.game.actors.size() - 1;
	r.cell = cellOf;
	r.cellActor = -1;
	r.rot[0] = r.rot[1] = r.rot[2] = 0.0f;   // (the game's references always have one: cellstore.cpp)
	r.pos[0] = r.start[0] = x;
	r.pos[1] = r.start[1] = y;
	const float z = ground(x, y);
	// (fish and dreugh in the water at their depth; fliers 300 over the land)
	r.pos[2] = r.start[2] = (flags & 0x10) && !(flags & 0x40) && z < -100.0f ? fmaxf(z, -250.0f)
		: (flags & 0x20) ? fmaxf(z, 0.0f) + 300.0f : z;
	r.health = r.healthMax = 400.0f;
	r.fatigue = r.fatigueMax = 300.0f;
	w.refs.push_back(r);
	return (int)w.refs.size() - 1;
}

static Shore scene()
{
	Shore sc;
	sc.s = std::make_unique<Session>();
	World& w = sc.s->w;
	w.cells.resize(9);
	for (int gy = 0; gy < 3; gy++)
		for (int gx = 0; gx < 3; gx++)
		{
			const int k = gy * 3 + gx;
			LevelCell& c = w.cells[k];
			c.interior = false;
			c.gx = gx, c.gy = gy;
			w.gridIndex[((long long)gx << 32) ^ (unsigned)gy] = k;
			auto l = std::make_unique<LoadedCell>();
			l->index = k;
			l->cell.flags |= CELL_WATER;
			l->cell.waterZ = 0.0f;
			const float ox = gx * kCell, oy = gy * kCell;
			std::vector<Tri> tris;
			const float step = 512.0f;
			for (float y = oy; y < oy + kCell; y += step)
				for (float x = ox; x < ox + kCell; x += step)
				{
					const float a[3] = { x, y, ground(x, y) }, b[3] = { x + step, y, ground(x + step, y) },
						c2[3] = { x + step, y + step, ground(x + step, y + step) }, d[3] = { x, y + step, ground(x, y + step) };
					quad(tris, a, b, c2, d);
				}
			// a wall on the land (cell 1, 1), a ledge 400 up beside it, a rock in the sea (cell 0, 1)
			if (gx == 1 && gy == 1)
			{
				box(tris, 13000, 11000, 13100, 13500, 30, 600);
				box(tris, 15000, 10000, 15800, 10800, 30, 400);
			}
			if (gx == 0 && gy == 1)
				box(tris, 6000, 12000, 6400, 12400, -420, 150);
			mesh(l->cell.collision, tris, ox, oy);
			c.live = l.get();
			w.loaded.push_back(l.get());
			sc.cells.push_back(std::move(l));
		}
	w.current = 4;
	// The sea's creatures (west of x 9000: the water), the land's (east of 11000)
	const float fish[][2] = { { 5000, 9000 }, { 5600, 9800 }, { 6200, 10600 }, { 7000, 11400 }, { 7600, 12200 },
		{ 8200, 13000 }, { 4800, 13800 }, { 5400, 14600 }, { 6600, 9400 }, { 7400, 10200 }, { 8000, 14200 }, { 4400, 11000 } };
	int k = 0;
	for (auto& f : fish)
		addActor(w, (std::string("slaughterfish") + std::to_string(k++)).c_str(), true, 0x90, 90, f[0], f[1], 4);
	addActor(w, "dreugh0", true, 0x90, 90, 6800, 12800, 4);
	addActor(w, "dreugh1", true, 0x90, 90, 7800, 9600, 4);
	addActor(w, "dreugh_walks0", true, 0xD0, 90, 8600, 11800, 4);
	addActor(w, "dreugh_walks1", true, 0xD0, 90, 8400, 10400, 4);
	const int kagouti = addActor(w, "kagouti0", true, 0xC0, 90, 12400, 12000, 4);
	addActor(w, "kagouti1", true, 0xC0, 90, 13800, 12600, 4);
	addActor(w, "kagouti2", true, 0xC0, 90, 14600, 11200, 4);
	addActor(w, "guar0", true, 0xC0, 30, 12800, 14200, 4);
	addActor(w, "cliffracer0", true, 0xA0, 90, 12000, 10600, 4);
	addActor(w, "cliffracer1", true, 0xA0, 90, 10000, 12400, 4);
	addActor(w, "biped0", true, 0x81, 90, 14000, 13600, 4);
	// two that follow the first kagouti: they take up its fight with the player once it has been struck (sides)
	for (int j = 0; j < 2; j++)
	{
		const int f = addActor(w, (std::string("kagouti_follower") + std::to_string(j)).c_str(), true, 0xC0, 30,
			12200 + 300.0f * j, 11600, 4);
		w.refs[f].aiPackage = AIPKG_FOLLOW;
		w.refs[f].aiTarget = "kagouti0";
	}
	// a third kagouti by the place the player levitates over the land (west of the wall), to chase them there
	addActor(w, "kagouti3", true, 0xC0, 90, 12100, 12500, 4);
	// two bandits with weapons and a body that swings them (a made-up skeleton: its attack groups 1.5 s long, the
	// blow landing at 0.5), a fast dagger and a slow hammer
	{
		Object dagger{}, hammer{};
		dagger.id = Atom("test_dagger"), dagger.recType = REC_WEAP, dagger.subtype = 0, dagger.speed = 2.5f, dagger.reach = 1.0f;
		hammer.id = Atom("test_hammer"), hammer.recType = REC_WEAP, hammer.subtype = 3, hammer.speed = 0.9f, hammer.reach = 1.0f;
		for (Object* o : { &dagger, &hammer })
			for (u8* r : { o->chop, o->slash, o->thrust })
				r[0] = 1, r[1] = 4;
		w.game.objects[Atom("test_dagger")] = dagger;
		w.game.objects[Atom("test_hammer")] = hammer;
		ActorSet& set = sc.cells[4]->actors;
		Skeleton sk;
		SkelBone b = {};
		strcpy(b.name, "Bip01");
		b.parent = -1;
		b.rest[0] = b.rest[5] = b.rest[10] = 1.0f;
		sk.bones.push_back(b);
		sk.trackOfBone.push_back(-1);
		auto group = [&](const char* n, float len, float hit, float speed) {
			AnimGroup g = {};
			strncpy(g.name, n, sizeof(g.name));
			const float at = sk.groups.empty() ? 0.0f : sk.groups.back().stop + 1.0f;
			g.start = at, g.loopStart = g.loopStop = at + hit, g.stop = at + len;
			if (hit < 0.0f)
				g.loopStart = at, g.loopStop = at + len;
			sk.groups.push_back(g);
			sk.groupSpeed.push_back(speed);
		};
		group("Idle", 2.0f, -1.0f, 0.0f);
		sk.numIdle = 1;
		group("WalkForward", 1.0f, -1.0f, 100.0f);
		group("RunForward", 1.0f, -1.0f, 300.0f);
		group("RunForward1h", 1.0f, -1.0f, 300.0f);
		group("Idle1h", 2.0f, -1.0f, 0.0f);
		for (const char* n : { "Attack1h", "Attack1hSl", "Attack1hTh" })
		{
			group(n, 1.5f, 0.5f, 0.0f);
			group((std::string(n) + "M").c_str(), 0.6f, 0.0f, 0.0f);
			group((std::string(n) + "S").c_str(), 0.3f, 0.0f, 0.0f);
		}
		if (g_windup)
			for (const char* n : { "Attack1h", "Attack1hSl", "Attack1hTh" })
			{
				const AnimGroup& b = sk.groups[actorFindGroup(sk, n)];
				AnimGroup g = {};
				snprintf(g.name, sizeof(g.name), "%sW", n);
				g.start = b.start + kMinAttack, g.loopStart = b.start + kMaxAttack, g.loopStop = b.start + kMinHit;
				g.stop = b.loopStart;
				sk.groups.push_back(g);
				sk.groupSpeed.push_back(0.0f);
			}
		set.skeletons.push_back(sk);
		const char* ids[2] = { "bandit_dagger", "bandit_hammer" };
		const char* weapons[2] = { "test_dagger", "test_hammer" };
		const float at[2][2] = { { 12200, 12600 }, { 12000, 11500 } };
		for (int j = 0; j < 2; j++)
		{
			const int ri = addActor(w, ids[j], false, 0, 90, at[j][0], at[j][1], 4);
			w.refs[ri].weapon = Atom(weapons[j]);
			Actor a{};
			a.skeleton = 0;
			a.pose.assign(12, 0.0f);
			a.place[0] = a.place[5] = a.place[10] = 1.0f;
			a.lastXY[0] = 1e9f;
			set.actors.push_back(a);
			w.refs[ri].anim = (int)set.actors.size() - 1;
		}
	}
	// (#40) two archers by the bandits, one with 30 arrows, one with none left (it fights with its fists). In their own
	// run ("archers"): more actors throw the dice differently for all, so the other rules' run is kept as it was
	if (g_archers)
	{
		Object bow{}, arrow{};
		bow.id = Atom("test_bow"), bow.recType = REC_WEAP, bow.subtype = WEAP_BOW, bow.speed = 1.0f, bow.reach = 1.0f;
		arrow.id = Atom("test_arrow"), arrow.recType = REC_WEAP, arrow.subtype = WEAP_ARROW, arrow.speed = 1.0f;
		for (Object* o : { &bow, &arrow })
			for (u8* r : { o->chop, o->slash, o->thrust })
				r[0] = 1, r[1] = 4;
		w.game.objects[Atom("test_bow")] = bow;
		w.game.objects[Atom("test_arrow")] = arrow;
		const char* ids[2] = { "archer", "archer_no_arrows" };
		for (int j = 0; j < 2; j++)
		{
			const int ri = addActor(w, ids[j], false, 0, 90, 12300.0f + 150.0f * j, 12900.0f, 4);
			w.refs[ri].weapon = Atom("test_bow");
			w.refs[ri].ammoId = Atom("test_arrow");
			w.refs[ri].ammo = j == 0 ? 30 : 0;
		}
	}
	// people: a calm one, a guard, the player's follower
	addActor(w, "commoner0", false, 0, 30, 15400, 12200, 4);
	const int guard = addActor(w, "guard0", false, 0, 30, 14200, 12000, 4);
	w.game.actors[w.refs[guard].actor].cls = Atom("Guard");
	const int follower = addActor(w, "follower0", false, 0, 30, 12600, 11800, 4);
	w.refs[follower].aiPackage = AIPKG_FOLLOW;
	w.refs[follower].aiTarget = "player";
	(void)kagouti;
	// (as World::rebuildLoadedLists lists them: listed, they are among the loaded actors)
	for (int i = 0; i < (int)w.refs.size(); i++)
	{
		w.loadedActors.push_back(i);
		w.refs[i].listed = true;
	}
	w.refIndexStale = true;
	w.stats.health = w.stats.healthMax = 1e7f;
	w.stats.fatigue = w.stats.fatigueMax = 400.0f;
	return sc;
}

// The player's way: (time, x, y, z feet, swimming, levitating, water walking); straight between the points
struct Way
{
	float t, x, y, z;
	bool swim, lev, walkOnWater;
};
static const Way kWay[] = {
	{ 0, 12800, 12100, 40, 0, 0, 0 },      // on land, by the kagouti
	{ 8, 12600, 12100, 40, 0, 0, 0 },
	{ 12, 10300, 12100, -150, 0, 0, 0 },   // into the shallows, wading
	{ 14, 9600, 12100, -120, 1, 0, 0 },    // swimming
	{ 24, 7000, 11400, -120, 1, 0, 0 },
	{ 26, 7000, 11400, 500, 0, 1, 0 },     // levitating up out of the water, over the sea
	{ 32, 9000, 12000, 500, 0, 1, 0 },
	{ 36, 12500, 12100, 600, 0, 1, 0 },    // ... and over the land, high over the kagouti
	{ 40, 12400, 12000, 600, 0, 1, 0 },
	{ 42, 9500, 12000, 0, 0, 0, 1 },       // walking on the water
	{ 48, 7600, 11000, 0, 0, 0, 1 },
	{ 52, 11500, 12000, 40, 0, 0, 0 },
	{ 56, 15400, 10400, 400, 0, 0, 0 },    // up on the ledge
	{ 62, 15400, 10400, 400, 0, 0, 0 },
	{ 66, 12800, 12300, 40, 0, 0, 0 },     // behind the wall from the creatures beyond it
	{ 72, 12800, 12300, 40, 0, 0, 0 },
};

static void placePlayer(World& w, float t)
{
	const int n = sizeof(kWay) / sizeof(kWay[0]);
	int k = 0;
	while (k + 1 < n - 1 && kWay[k + 1].t <= t)
		k++;
	const Way &a = kWay[k], &b = kWay[k + 1];
	const float f = fmaxf(0.0f, fminf(1.0f, (t - a.t) / fmaxf(0.001f, b.t - a.t)));
	Player& p = w.player;
	p.feet[0] = a.x + (b.x - a.x) * f;
	p.feet[1] = a.y + (b.y - a.y) * f;
	p.feet[2] = a.z + (b.z - a.z) * f;
	p.swimming = a.swim;
	p.levitate = a.lev ? 10.0f : 0.0f;
	p.waterWalk = a.walkOnWater;
	p.onGround = !a.swim && !a.lev;
	const int gx = (int)floorf(p.feet[0] / kCell), gy = (int)floorf(p.feet[1] / kCell);
	w.current = gy * 3 + gx;
}

int main(int argc, char** argv)
{
	// ("fightcheck": as ux0:data/vitawind/fightcheck on the Vita: each shortcut worked out the long way too, and compared)
	// ("archers": the scene with the two archers, their arrows left printed with each state line of theirs)
	for (int k = 1; k < argc; k++)
	{
		g_fightCheck |= strcmp(argv[k], "fightcheck") == 0;
		g_archers |= strcmp(argv[k], "archers") == 0;
		g_windup |= strcmp(argv[k], "windup") == 0;
	}
	unsigned sides = 0, sidesBad = 0, shortcuts = 0, shortcutsBad = 0, rays = 0, raysBad = 0;
	Shore sc = scene();
	Session& s = *sc.s;
	World& w = s.w;
	std::vector<float> wasHit(w.refs.size(), -1.0f), wasRelease(w.refs.size(), -1.0f);
	PlayerInput in{};
	const float dt = 1.0f / 30.0f;
	const int frames = 72 * 30;
	for (int f = 0; f < frames; f++)
	{
		const float t = f * dt;
		w.time = t;
		w.frame = (u32)f;
		placePlayer(w, t);
		// the player strikes at the first kagouti at 4 s (its followers take it up: sides), and the first fish at 20 s
		if (f == 4 * 30)
		{
			w.playerHitAttempt = w.findRef("kagouti0");
			w.refs[w.playerHitAttempt].attacked = true;
			s.makeHostile(w.playerHitAttempt);
		}
		if (f == 20 * 30)
			w.playerHitAttempt = w.findRef("slaughterfish3");
		s.combatUpdate(in, dt, false);
		// (a blow begun this frame: its wind-up, its animation's speed and the time to the next, for the rules)
		for (int i = 0; i < (int)w.refs.size(); i++)
		{
			const Ref& r = w.refs[i];
			if (r.hitAt >= 0.0f && wasHit[i] < 0.0f)
			{
				const Actor* a = w.actorOf(i);
				printf("blow %d %s windup %.3f rate %.3f next %.3f strength %.3f release %.3f\n", f, r.id.c_str(),
					r.hitAt - w.time, a ? a->playRate : -1.0f, r.attackTimer, r.blowStrength,
					r.releaseAt >= 0.0f ? r.releaseAt - w.time : -1.0f);
			}
			// (#41: a held wind-up let go this frame, and where its group went on from)
			if (wasRelease[i] >= 0.0f && r.releaseAt < 0.0f)
			{
				const Actor* a = w.actorOf(i);
				printf("release %d %s late %.3f at %.3f in %.3f\n", f, r.id.c_str(), w.time - wasRelease[i],
					a ? a->time : -1.0f, a ? a->time - actorSkeleton(*w.actorsOf(i), a->skeleton).groups[a->group].start : -1.0f);
			}
			wasHit[i] = r.hitAt;
			wasRelease[i] = r.releaseAt;
		}
		s.actorGravity(dt);
		// (the counts as the AI's ten-second line takes them, before they are cleared)
		sides += g_fightCounts.sidesCompared, sidesBad += g_fightCounts.sidesDisagreed;
		shortcuts += g_fightCounts.compared, shortcutsBad += g_fightCounts.disagreed;
		rays += g_fightCounts.raysCompared, raysBad += g_fightCounts.raysDisagreed;
		g_fightCounts = FightCheckCounts();
		// (the animation's clock, as the world runs it for everyone drawn)
		for (int i = 0; i < (int)w.refs.size(); i++)
			if (Actor* a = w.actorOf(i))
			{
				const Ref& r = w.refs[i];
				actorSetPlacement(*a, r.pos[0], r.pos[1], r.pos[2], r.rot[2]);
				actorAdvance(sc.cells[4]->actors, *a, dt);
			}
		if (f % 3 == 0)
			for (int i = 0; i < (int)w.refs.size(); i++)
			{
				const Ref& r = w.refs[i];
				const Actor* a = w.actorOf(i);
				printf("%d %s ai %d flee %d foe %d at %.1f %.1f %.1f rot %.3f hit %.2f atk %.2f swung %d hp %.1f anim %d %.3f\n", f,
					r.id.c_str(), r.ai, r.fleeing ? 1 : 0, r.duelFoe, r.pos[0], r.pos[1], r.pos[2], r.rot[2],
					r.hitAt < 0.0f ? -1.0f : r.hitAt, r.attackTimer, r.swungAtPlayer ? 1 : 0, r.health, a ? a->group : -1,
					a ? a->time : 0.0f);
			}
		if (g_archers && f % 3 == 0)
			for (int i = 0; i < (int)w.refs.size(); i++)
				if (strncmp(w.refs[i].id.c_str(), "archer", 6) == 0)
					printf("%d arrows %s %d\n", f, w.refs[i].id.c_str(), w.refs[i].ammo);
		if (f % 30 == 0)
			printf("%d player hp %.1f\n", f, w.stats.health);
	}
	printf("rays %u\n", (unsigned)g_profCalls[PCALL_RAYS]);
	if (g_fightCheck)
		printf("fightcheck sides %u disagreed %u shortcuts %u disagreed %u rays %u disagreed %u\n", sides, sidesBad, shortcuts,
			shortcutsBad, rays, raysBad);
	printf("rays passed by %u\n", (unsigned)g_profCalls[PCALL_RAYS_PASSED]);
	return 0;
}
