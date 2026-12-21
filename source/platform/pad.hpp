#pragma once

// The player's buttons, sticks and touch, read once a frame (padScan). The game's buttons keep the 3DS's names, the
// layout it was first made for (the Options' control layouts, the test cases' steps and the menus all name them); the
// Vita's controls are mapped onto them in platform/vita/pad.cpp:
//   Cross A, Circle B, Triangle X, Square Y, L L, R R, START, SELECT, D-pad, left stick the Circle Pad, right stick the
//   C-stick, the rear touch pad's left / right half ZL / ZR, the front touch screen the touch screen
// The PC test build reads nothing (its scripted steps press the buttons): tools/test/native/native_stubs.cpp.
#include "platform/sys.hpp"

enum : u32
{
	KEY_A = 1u << 0, KEY_B = 1u << 1, KEY_SELECT = 1u << 2, KEY_START = 1u << 3, KEY_DRIGHT = 1u << 4,
	KEY_DLEFT = 1u << 5, KEY_DUP = 1u << 6, KEY_DDOWN = 1u << 7, KEY_R = 1u << 8, KEY_L = 1u << 9, KEY_X = 1u << 10,
	KEY_Y = 1u << 11, KEY_ZL = 1u << 14, KEY_ZR = 1u << 15, KEY_TOUCH = 1u << 20,
	KEY_CSTICK_RIGHT = 1u << 24, KEY_CSTICK_LEFT = 1u << 25, KEY_CSTICK_UP = 1u << 26, KEY_CSTICK_DOWN = 1u << 27,
	KEY_CPAD_RIGHT = 1u << 28, KEY_CPAD_LEFT = 1u << 29, KEY_CPAD_UP = 1u << 30, KEY_CPAD_DOWN = 1u << 31,
	KEY_UP = KEY_DUP | KEY_CPAD_UP, KEY_DOWN = KEY_DDOWN | KEY_CPAD_DOWN, KEY_LEFT = KEY_DLEFT | KEY_CPAD_LEFT,
	KEY_RIGHT = KEY_DRIGHT | KEY_CPAD_RIGHT,
};

// A stick's push: 150 counts each way is a full push (the 3DS Circle Pad's), up and right positive
struct PadStick
{
	s16 dx, dy;
};

// Where the touch screen is touched, in the game's bottom-screen picture (320 x 240)
struct PadTouch
{
	u16 px, py;
};

void padInit();
void padScan();                     // once a frame, before the reads below
u32 padDown();                      // went down since the last scan
u32 padHeld();
u32 padUp();                        // let go since the last scan
PadStick padLeftStick();
PadStick padRightStick();
PadTouch padTouch();                // (valid while padHeld() & KEY_TOUCH)

// The rear touch pad's area that counts, percent of the pad's width and height about its centre (Controls > Look: Rear
// pad width / height; settings.txt reartouchx= / reartouchy=). Smaller keeps fingers holding the Vita from pressing ZL /
// ZR by accident; 0 turns the rear pad off. Defined in components/settings/settings.cpp
extern int g_rearTouchX, g_rearTouchY;
static const int kRearTouchMinPct = 0, kRearTouchMaxPct = 100, kRearTouchStepPct = 10, kRearTouchDefaultPct = 100;
// The fingers on the rear pad now, 0 to 1 across and down as seen from the front (x 0 under the left hand), whether
// inside the area or not: for the options' picture of it. Returns how many (at most `most`)
int padRearTouches(float* xs, float* ys, int most);
// Whether a rear-pad point (0 to 1 across and down) is in the area that counts
inline bool padRearCounts(float x, float y)
{
	const float hw = g_rearTouchX / 200.0f, hh = g_rearTouchY / 200.0f;
	return g_rearTouchX > 0 && g_rearTouchY > 0 && x >= 0.5f - hw && x <= 0.5f + hw && y >= 0.5f - hh && y <= 0.5f + hh;
}

// The motion sensors for gyro aim, in the 3DS's axes and units (degrees a second; gravity 512 counts a g). False: no
// reading (the sensors are off, or the console has none)
void padMotionStart();
void padMotionStop();
bool padGyroDps(float out[3]);
bool padAccel(float out[3]);
