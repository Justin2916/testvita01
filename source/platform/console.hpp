#pragma once

#include <cstddef>

// What the console can do, decided once at start (consoleProfileInit, before anything reads it). The 3DS build had two
// rows, an Old and a New 3DS; the Vita has one (platform/console.cpp), its numbers the New 3DS's to start from (a CPU of
// the same class) with the memory budgets of a console that has twice the heap. Everything else reads these values and
// never asks which console it is on.
struct ConsoleProfile
{
	// ---- the CPU
	bool slowCpu;                    // an Old 3DS's (the log)
	int frameCap;                    // the frame rate it starts capped at (main hands it to C3D_FrameRate)
	bool capSteps;                   // the cap steps between 30 and 20 with the scene's work (Session::adaptView)
	float viewScaleMin, viewScaleMax;    // how far the outdoor view may close in, and its longest
	bool keepViewIndoors;            // indoors the outdoor view stays as it was (else whole again)
	bool viewEases;                  // View distance Auto moves the fog a little each frame with the frame rate (a New 3DS);
	                                 // else it switches between the longest and the middle view (Session::adaptView)
	float viewSlowMs, viewRoomMs;    // easing: frames longer than this close the view in, work under this opens it out
	float viewFloorFps;              // View distance Auto in two views: under this frame rate over a second the longest view
	                                 // drops to the middle one
	float workCap;                   // one long frame (a cell arriving) counts as at most this, in ms
	float actorViewLimit;            // people are drawn no farther than this (0: the renderer's own distance)
	float actorDetailScale;          // of the renderer's full-detail distance for people
	float detailScale;               // of the clutter's own cutoff (CellBatch::maxDist: the converter's size tiers)
	int sceneryCells;                // full detail reaches this many cells from the player's own: 1 the loaded ones alone,
	                                 // more also cells brought in to be seen only (World::scenery)
	unsigned skinEvery[3];           // a skinned pose is redone every n frames: near, middle, far
	float poseHz[3];                 // or, when set, at most this many poses a second: near, middle, far (World::update)
	int poseFull;                    // and with that, only this many of the people near get the near rate (the most in view)
	bool rgb565;                     // 16-bit colour for the 3D screen (half the bandwidth)
	int cmdBufScale;                 // GPU command buffer, in libctru's default sizes
	bool goldenEyeAtStart;           // the GoldenEye control layout (no C-stick or ZL / ZR without a Circle Pad Pro)
	int spriteBudget;                // particle sprites drawn a frame (spell visuals, bolts' trails), shared evenly among
	                                 // them; it follows the frame's work (Session::adaptView) between these two
	int spriteBudgetMin, spriteBudgetMax;
	bool rainExtras;                 // the far rain's ring and the ripples where drops land (Session::drawPrecipitation)
	bool waterLight;                 // the ring of light the water sends back: the sky mirrored by the angle it is seen
	                                 // at, and the sun's own reflection (mwrender/water.cpp). One added draw, but it
	                                 // lies over every bit of water in view, and that fill only a console can judge
	int snowFlakes;                  // Bloodmoon's snow and blizzard: flake sheets drawn at most (Session::drawPrecipitation)

	// ---- the heap
	bool smallHeap;                  // under 64 MB (an Old 3DS's memory mode: about 41 MB)
	int refBudget;                   // objects kept in memory
	unsigned soundCacheBytes;
	bool cleanAtDoors;               // a door frees what the last place left (Session::cleanForLoad, skeletons, string pool)
	bool streamWaitsForBlock;        // a cell streams in only when the heap has a block big enough for it
};

extern ConsoleProfile g_profile;

// The player's picture settings (Options > Picture), in hundredths of what the 3DS drew (100: its own). pictureApply puts them
// into the profile: how far the land is seen, how far small things and people's full detail are kept, how often people move
// A new player starts with Very high and 4 samples (the user, 2026-12-16): 50 to 60 frames a second in Balmora on a Vita, where
// High held 59.9. The view closes in by itself only under 30
struct PictureDials
{
	int view = 300;                  // the outdoor view; past the loaded cells (8192 units or more away) it is the distant land
	int detail = 300;                // the distance small things are drawn to
	int people = 300;                // the same for people: their faces and hands, and how far off they are drawn at all
	int motion = 2;                  // 0 to 2: how often people are posed and their skins redone
	int scenery = 0;                 // full detail this many cells past the nine loaded ones (World::scenery), 0 to 2. Off
	                                 // unless asked for: each is worth 10 to 15 frames a second (the user, 2026-12-17)
	int fpsCap = 60;                 // the frame rate limit: 30, or 60 (none past the screen's)
	int aim = 30;                    // View distance closing in by itself keeps to this many frames a second (60 or 30)
	int hud = 70;                    // the HUD's size (mwgui/playhud.cpp; 100: the first one's, a 3DS's share of the screen)
	bool minimap = true;
	int stats = -1;                  // the frame rate and memory over the game (diagOverlay): 0 or 1; -1 not set yet, as
	                                 // overlay.txt says (a developer's, from before there was a setting)
	int antialias = 4;               // 0, 2 or 4 samples a pixel: read as the display starts (platform/vita/gxm.cpp)
};
extern PictureDials g_picture;
static const int kViewMinPct = 60, kViewMaxPct = 600, kDetailMinPct = 50, kDetailMaxPct = 300, kPeopleMinPct = 100, kPeopleMaxPct = 300, kSceneryMax = 2, kHudMinPct = 50, kHudMaxPct = 120;
void pictureApply();

void consoleProfileInit(size_t heapBytes);
