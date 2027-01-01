#pragma once

#include <vector>

#include "mwrender/objects.hpp"

// Distant land (tools/convert/distant.py): a coarse, pre-lit height grid of the whole island, drawn for the
// grid cells past the loaded 3 x 3 so the view reaches further. One untextured batch per cell,
// built when the camera comes near and freed when it leaves.
struct DistantCell
{
	int gx, gy;
	CellBatch batch;
	CellBatch statics;            // its big objects, simplified (numIndices 0: none)
};

bool distantLoad(const char* dataDir);        // data/distant.bin; false (nothing drawn) without it
void distantFree();
// The heap ran out (Session::relieveMemory): the big objects' block kept in memory given back, builds read the card
// again, not taken again this session. Bytes freed (0: none kept)
size_t distantGiveBack();
size_t distantKeptBytes();                    // the kept block's size, 0 when none is held (the heap line)
// Keep the cells within `radius` of grid cell (gx, gy) built, free the rest
void distantUpdate(int gx, int gy, int radius);
const std::vector<DistantCell>& distantCells();
u32 distantBytes();                           // linear memory its built cells hold

// What the hills hide: the same height grid looked over from the eye, how high the land rises in each direction by how far.
// horizonLook when a view is drawn outdoors (worked out again once the eye has moved), then horizonHides for a world box:
// true when land nearer than it stands higher than its top all along it. Unsure means false
extern bool g_horizonCull;                    // (the test driver's HORIZON:off)
void horizonLook(const float eye[3]);
bool horizonHides(const float bmin[3], const float bmax[3]);
