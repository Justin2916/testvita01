// (#41) The levitating player and a cave's roof, on the game's own code (mwphysics/movementsolver.cpp playerUpdate): a
// made-up cave, a flat roof, a sloping roof, low passages. Built by tools/test/ceilingcheck.py with the PC build's objects.
// #40's player flew up to a roof in Ebonheart, Underground Caves and saw through it: the view's near plane (5 ahead, its
// corners 7.7 from the eye) reached past the roof, the head stopping it 4 over the eye. One line a case:
// "<case> <a number>", what the case measures
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "mwbase/session.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

typedef std::array<float, 9> Tri;

// A collision mesh from triangles, in the older cell format collisionRead still takes (one grid bucket, every triangle)
static void mesh(CollisionMesh& m, const std::vector<Tri>& tris)
{
	std::vector<float> v;
	std::vector<u32> t;
	for (auto& q : tris)
	{
		const u32 b = (u32)v.size() / 3;
		v.insert(v.end(), q.begin(), q.end());
		t.insert(t.end(), { b, b + 1, b + 2 });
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

// A level rectangle x0..x1, y0..y1 at z (facing up for a floor, down for a roof)
static void flat(std::vector<Tri>& t, float x0, float y0, float x1, float y1, float z, bool roof)
{
	if (!roof)
	{
		t.push_back({ x0, y0, z, x1, y0, z, x1, y1, z });
		t.push_back({ x0, y0, z, x1, y1, z, x0, y1, z });
	}
	else
	{
		t.push_back({ x0, y0, z, x1, y1, z, x1, y0, z });
		t.push_back({ x0, y0, z, x0, y1, z, x1, y1, z });
	}
}

// A roof sloping down along +y: z0 at y0, z1 at y1
static void slope(std::vector<Tri>& t, float x0, float y0, float x1, float y1, float z0, float z1)
{
	t.push_back({ x0, y0, z0, x1, y1, z1, x1, y0, z0 });
	t.push_back({ x0, y0, z0, x0, y1, z1, x1, y1, z1 });
}

// The nearest the eye comes to a triangle's plane, in the triangles given (the roof's)
static float eyeRoom(const Player& p, const std::vector<Tri>& roof)
{
	const float e[3] = { p.feet[0], p.feet[1], playerEyeZ(p) };
	float best = 1e9f;
	for (const Tri& q : roof)
	{
		const float a[3] = { q[3] - q[0], q[4] - q[1], q[5] - q[2] }, b[3] = { q[6] - q[0], q[7] - q[1], q[8] - q[2] };
		float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
		const float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		const float d = fabsf(((e[0] - q[0]) * n[0] + (e[1] - q[1]) * n[1] + (e[2] - q[2]) * n[2]) / l);
		best = fminf(best, d);
	}
	return best;
}

struct Cave
{
	Cell cell;
	Scene scene;
	std::vector<Tri> roof;
};

static void build(Cave& c, const std::vector<Tri>& floor, const std::vector<Tri>& roof)
{
	std::vector<Tri> all = floor;
	all.insert(all.end(), roof.begin(), roof.end());
	c.roof = roof;
	c.cell.flags = 0;
	mesh(c.cell.collision, all);
	c.scene.cells = { &c.cell };
	c.scene.here = &c.cell;
}

static Player player(float x, float y, float z, bool levitate, float pitch = 0.0f)
{
	Player p = {};
	p.feet[0] = x, p.feet[1] = y, p.feet[2] = z;
	p.yaw = 0.0f, p.pitch = pitch;
	p.levitate = levitate ? 20.0f : 0.0f;
	p.flying = false;
	p.onGround = !levitate;
	p.runSpeed = 330.0f, p.flySpeed = 330.0f, p.loadSpeed = 1.0f, p.airControl = 1.0f, p.jumpSpeed = 330.0f;
	p.swimFactor = 0.6f, p.sneakFactor = 0.4f;
	return p;
}

static void frames(Player& p, Cave& c, int n, PlayerInput in)
{
	for (int f = 0; f < n; f++)
		playerUpdate(p, c.scene, in, 1.0f / 30.0f);
}

int main()
{
	std::vector<Tri> floor;
	flat(floor, -4000, -4000, 4000, 4000, 0, false);
	// 1. A flat roof 400 up: levitate up into it for 3 s; how near the eye comes to the roof
	{
		Cave c;
		std::vector<Tri> roof;
		flat(roof, -4000, -4000, 4000, 4000, 400, true);
		build(c, floor, roof);
		Player p = player(0, 0, 50, true);
		PlayerInput in = {};
		in.up = true;
		frames(p, c, 90, in);
		printf("flat-roof-eye-room %.1f\n", eyeRoom(p, c.roof));
		printf("flat-roof-feet %.1f\n", p.feet[2]);
	}
	// 2. A roof sloping 45 degrees (300 up at y -400 down to 0 at y 0... and on): rise into it, looking up the slope
	{
		Cave c;
		std::vector<Tri> roof;
		slope(roof, -4000, -1000, 4000, 1000, 1400, 400);
		build(c, floor, roof);
		Player p = player(0, 0, 50, true, 0.6f);
		PlayerInput in = {};
		in.up = true;
		frames(p, c, 90, in);
		printf("sloped-roof-eye-room %.1f\n", eyeRoom(p, c.roof));
		// ... then fly forward (+y, where it comes down) for 2 s: along under it, kept clear
		in.up = false;
		in.moveY = 1.0f;
		Player q = p;
		float least = 1e9f;
		for (int f = 0; f < 60; f++)
		{
			playerUpdate(q, c.scene, in, 1.0f / 30.0f);
			least = fminf(least, eyeRoom(q, c.roof));
		}
		printf("sloped-roof-flying-along-least-room %.1f\n", least);
	}
	// 3. A passage 150 high, levitating along it a hand over the floor for 2 s: how far it got (fits: 128 + the eye's room)
	{
		Cave c;
		std::vector<Tri> roof;
		flat(roof, -4000, -4000, 4000, 4000, 150, true);
		build(c, floor, roof);
		Player p = player(0, 0, 5, true);
		PlayerInput in = {};
		in.moveY = 1.0f;
		const float y0 = p.feet[1];
		frames(p, c, 60, in);
		printf("low-passage-flying-distance %.0f\n", p.feet[1] - y0);
	}
	// 4. A passage 130 high (lower than the eye's room), levitating along it: still goes (the eye's room is off the
	// ground only: the body settles on the floor and goes on, as it did before)
	{
		Cave c;
		std::vector<Tri> roof;
		flat(roof, -4000, -4000, 4000, 4000, 130, true);
		build(c, floor, roof);
		Player p = player(0, 0, 0.5f, true);
		PlayerInput in = {};
		in.moveY = 1.0f;
		const float y0 = p.feet[1];
		frames(p, c, 60, in);
		printf("tight-passage-flying-distance %.0f\n", p.feet[1] - y0);
	}
	// 5. Walking (no levitation) along a passage 132 high: as before, it goes
	{
		Cave c;
		std::vector<Tri> roof;
		flat(roof, -4000, -4000, 4000, 4000, 132, true);
		build(c, floor, roof);
		Player p = player(0, 0, 0, false);
		frames(p, c, 5, PlayerInput{});
		PlayerInput in = {};
		in.moveY = 1.0f;
		const float y0 = p.feet[1];
		frames(p, c, 60, in);
		printf("low-passage-walking-distance %.0f\n", p.feet[1] - y0);
	}
	// 6. A jump under a roof 200 up: the head stops it, and the eye is kept 10 clear
	{
		Cave c;
		std::vector<Tri> roof;
		flat(roof, -4000, -4000, 4000, 4000, 200, true);
		build(c, floor, roof);
		Player p = player(0, 0, 0, false);
		frames(p, c, 5, PlayerInput{});
		PlayerInput in = {};
		in.jump = true;
		playerUpdate(p, c.scene, in, 1.0f / 30.0f);
		in.jump = false;
		float least = 1e9f;
		for (int f = 0; f < 45; f++)
		{
			playerUpdate(p, c.scene, in, 1.0f / 30.0f);
			least = fminf(least, eyeRoom(p, c.roof));
		}
		printf("jump-under-roof-least-room %.1f\n", least);
		printf("jump-lands %d\n", p.onGround ? 1 : 0);
	}
	return 0;
}
