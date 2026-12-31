// (#41) A cell without land, on the game's own code: the flat sea floor the converter now makes for it (tools/convert/
// terrain.py flat_collision, written by tools/test/seafloor_check.py in the older cell format collisionRead takes) under
// the sea. #40's player swam down past where the sea floor stopped, at the edge of such a cell (Bitter Coast). Lines:
// "land <x> <y> <found 0/1> <z>"   the land's surface there (collisionLandFloor: what fights and the falls ask)
// "swim-down <feet z> <on the bottom 0/1>"   the player swimming straight down for 12 s
#include <cmath>
#include <cstdio>

#include "mwbase/session.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	Cell cell;
	FILE* f = fopen(argv[1], "rb");
	if (!f || !collisionRead(cell.collision, f, 5))
	{
		printf("FAIL the converter's floor didn't read\n");
		return 1;
	}
	fclose(f);
	// the cell (-3, -12) of the note: x -24576..-16384, y -98304..-90112
	const float pts[][2] = { { -20480, -94208 }, { -24500, -98200 }, { -16400, -90150 }, { -22000, -91000 } };
	for (auto& p : pts)
	{
		float z = 0.0f;
		const bool ok = collisionLandFloor(cell.collision, p[0], p[1], 0.0f, -10000.0f, &z);
		printf("land %.0f %.0f %d %.0f\n", p[0], p[1], ok ? 1 : 0, z);
	}
	cell.flags |= CELL_WATER;
	cell.waterZ = 0.0f;
	Scene scene;
	scene.cells = { &cell };
	scene.here = &cell;
	Player p = {};
	p.feet[0] = -20480, p.feet[1] = -94208, p.feet[2] = -300;
	p.pitch = -1.4f;
	p.swimming = true;
	p.onGround = true;
	p.runSpeed = 330.0f, p.flySpeed = 330.0f, p.loadSpeed = 1.0f, p.airControl = 1.0f, p.jumpSpeed = 330.0f;
	p.swimFactor = 0.6f, p.sneakFactor = 0.4f;
	PlayerInput in = {};
	in.moveY = 1.0f;
	for (int k = 0; k < 360; k++)
		playerUpdate(p, scene, in, 1.0f / 30.0f);
	float z = 0.0f;
	const bool bottom = collisionFloor(cell.collision, p.feet[0], p.feet[1], p.feet[2] + 5.0f, p.feet[2] - 5.0f, &z);
	printf("swim-down %.0f %d\n", p.feet[2], bottom ? 1 : 0);
	return 0;
}
