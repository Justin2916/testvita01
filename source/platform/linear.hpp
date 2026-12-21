#pragma once

#include "platform/sys.hpp"
#include "platform/gpumem.hpp"
#include <citro3d.h>

// The GPU pools (platform/gpumem.hpp) as the game uses them. Outdoor cells load on a second thread
// (World::streamExterior) while the main thread frees cells and plays sounds. The pools lock for each allocation;
// LinearGuard holds the deferred lists below still across a few steps. Never hold a LinearGuard across a file read: the
// other thread waits on it at its next allocation, and the main thread at every frame (linearRetire).
void linearLockInit();
void* lockedLinearAlloc(size_t size);

// The GPU draws a frame while the CPU runs the next update: memory freed then may still be read
// by that frame's commands, and the streaming thread reading a cell into it straight away hung the
// GPU on the 3DS (multicoloured static, outdoors). So frees and texture deletes wait for
// linearRetire, called after every C3D_FrameBegin (which waits for the GPU to finish).
void lockedLinearFree(void* p);
void deferredTexDelete(C3D_Tex* tex);
// Main thread, between frames: what waits for the GPU is freed now (an empty frame). True if anything was.
// Before reading a cell in the update that freed others (their memory would otherwise come back only after it)
bool linearReclaim();
void linearRetire(bool all = false);       // all: not a few of them each call (the Vita)

// Imports a .t3x file with no lock held (the pools lock for each allocation only). The streaming thread reading a cell's
// textures from the card must not hold up the main thread. Every .t3x load goes through here. In mwrender/objects.cpp
// (built natively too)
bool texImportFile(C3D_Tex* tex, const char* path);

// A picture kept for long (the UI's font and frames, the water, the enchantment shimmer, the world map) moves into
// CDRAM, the Vita's video memory, between frames while it has room above a reserve: the GPU reads it faster there. Its
// C3D_Tex must stay where it is until then, or go through deferredTexDelete (which drops it from the list).
// texToVramNow: the engine, between frames (it waits for the GPU)
void texToVramLater(C3D_Tex* tex);
void texToVramNow();
bool inVram(const void* p);              // (the PC build has none)

struct LinearGuard
{
	LinearGuard();
	~LinearGuard();
};
