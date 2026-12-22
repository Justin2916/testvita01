#include <cmath>
#include "platform/console.hpp"
#include <algorithm>
#include <cstdlib>

ConsoleProfile g_profile;
PictureDials g_picture;

void pictureApply()
{
	ConsoleProfile& p = g_profile;
	PictureDials& d = g_picture;
	d.view = std::clamp(d.view, kViewMinPct, kViewMaxPct);
	d.detail = std::clamp(d.detail, kDetailMinPct, kDetailMaxPct);
	d.people = std::clamp(d.people, kPeopleMinPct, kPeopleMaxPct);
	d.motion = std::clamp(d.motion, 0, 2);
	d.hud = std::clamp(d.hud, kHudMinPct, kHudMaxPct);
	p.viewScaleMax = d.view / 100.0f;
	p.viewScaleMin = 0.6f;
	p.detailScale = d.detail / 100.0f;
	// (no farther than the view reaches before the fog has taken most of it: 7168 units at 100 %)
	d.scenery = std::clamp(d.scenery, 0, kSceneryMax);
	p.sceneryCells = std::clamp((int)ceilf((71.68f * d.view - 2000.0f) / 8192.0f), 1, 1 + d.scenery);
	p.actorDetailScale = d.people / 100.0f;
	// (people stand in the loaded cells alone, whose edge is 8192 away at the nearest)
	p.actorViewLimit = d.people > 100 ? std::min(8000.0f, 60.0f * d.people) : 0.0f;
	static const unsigned kSkin[3][3] = { { 2, 3, 4 }, { 1, 2, 3 }, { 1, 1, 2 } };
	static const float kPose[3][3] = { { 30.0f, 15.0f, 10.0f }, { 60.0f, 30.0f, 15.0f }, { 60.0f, 60.0f, 30.0f } };
	static const int kFull[3] = { 3, 6, 16 };
	for (int i = 0; i < 3; i++)
		p.skinEvery[i] = kSkin[d.motion][i], p.poseHz[i] = kPose[d.motion][i];
	p.poseFull = kFull[d.motion];
	// (60: a frame that misses its refresh takes 33 ms, so an average of 19 is one in seven missed)
	p.viewSlowMs = d.aim >= 60 ? 19.0f : 34.5f;
	p.viewRoomMs = d.aim >= 60 ? 13.5f : 27.0f;
	// (capped: the view eases to keep the cap's rate, whatever the aim; 30's thresholds as above, the others in proportion)
	if (d.fpsCap > 0 && d.fpsCap < 60)
	{
		p.viewSlowMs = 1000.0f / d.fpsCap * 1.035f;
		p.viewRoomMs = 1000.0f / d.fpsCap * 0.81f;
	}
}

void consoleProfileInit(size_t heapBytes)
{
	ConsoleProfile& p = g_profile;
	// The Vita: four Cortex-A9 cores at 444 MHz (three the game's), a CPU of the New 3DS's class (804 MHz ARM11s, but the
	// A9 does more a clock). The New 3DS's row to start from, until the Vita's own frame times say otherwise
	p.slowCpu = false;
	p.frameCap = 60;
	p.capSteps = false;
	p.viewScaleMin = 0.6f;
	p.viewScaleMax = 1.0f;
	p.keepViewIndoors = false;
	p.viewEases = true;
	p.viewFloorFps = 29.0f;
	p.viewSlowMs = 34.5f;
	p.viewRoomMs = 27.0f;
	p.workCap = 45.0f;
	p.actorViewLimit = 0.0f;
	p.actorDetailScale = 1.0f;
	p.detailScale = 1.0f;
	p.sceneryCells = 1;
	p.skinEvery[0] = 2, p.skinEvery[1] = 3, p.skinEvery[2] = 4;
	p.poseHz[0] = 30.0f, p.poseHz[1] = 15.0f, p.poseHz[2] = 10.0f;
	p.poseFull = 3;
	p.rgb565 = false;
	p.cmdBufScale = 8;
	p.goldenEyeAtStart = false;      // (two sticks)
	// VITAWIND_VIDEO_FULLANIM (PC recordings only, never set on a console): every actor posed and re-skinned every frame,
	// so a filmed crowd moves smoothly instead of at the budget's 15 a second
	if (getenv("VITAWIND_VIDEO_FULLANIM"))
	{
		p.skinEvery[0] = p.skinEvery[1] = p.skinEvery[2] = 1;
		p.poseHz[0] = p.poseHz[1] = p.poseHz[2] = 60.0f;
		p.poseFull = 64;
	}
	p.smallHeap = heapBytes < (64u << 20);
	// (the Vita's heap is twice the New 3DS's: more of the world kept, and many more sounds)
	p.refBudget = p.smallHeap ? 5000 : heapBytes >= (160u << 20) ? 40000 : 20000;
	// (sounds are DSP-ADPCM, a little over a quarter of PCM16)
	p.soundCacheBytes = p.smallHeap ? 1u << 20 : heapBytes >= (160u << 20) ? 16u << 20 : 3u << 20;
	p.cleanAtDoors = p.smallHeap;
	p.streamWaitsForBlock = p.smallHeap;
	p.spriteBudget = p.slowCpu ? 200 : 400;
	p.spriteBudgetMin = p.slowCpu ? 100 : 200;
	p.spriteBudgetMax = p.slowCpu ? 400 : 600;
	// (an Old 3DS has the streaks alone: it has the least to spare in a busy town, in 3D most of all)
	p.rainExtras = !p.slowCpu;
	// On both until a console says otherwise: one draw of 672 triangles, but they lie over all the water in view, and
	// that fill is what an Old 3DS would feel. Off, the sea keeps its colour and loses its angle: flat again
	p.waterLight = true;
	// (snow as ash's flakes on a New 3DS, half on an Old one: spec/performance-tradeoffs.md)
	p.snowFlakes = p.slowCpu ? 120 : 240;
}
