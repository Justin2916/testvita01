// platform/pad.hpp on the Vita: SceCtrl for the buttons and sticks, SceTouch for both touch panels
#include "platform/pad.hpp"
#include "platform/display.hpp"
#include "components/debug/debuglog.hpp"

#include <psp2/ctrl.h>
#include <psp2/motion.h>
#include <psp2/touch.h>
#include <cstring>

namespace
{
u32 s_held = 0, s_down = 0, s_up = 0;
PadStick s_left = {}, s_right = {};
PadTouch s_touch = {};

// Front panel: 1920 x 1088 in the panel's units. Until the game draws its bottom screen on the Vita the whole panel stands
// for it (platform/display.hpp)
const int kFrontW = 1920, kFrontH = 1088;
// Rear panel: its left and right halves are ZL and ZR (the Vita has no second pair of shoulder buttons). Its active
// area, read from the system at start (the back panel's y runs about 108 to 889, not from 0); only a touch inside the
// part of it the player chose counts (padRearCounts)
int s_rearX0 = 0, s_rearY0 = 108, s_rearX1 = 1919, s_rearY1 = 889;
const int kRearMost = 4;
float s_rearXs[kRearMost], s_rearYs[kRearMost];
int s_rearN = 0;

// A stick's 0..255 (128 centred, down positive) as the 3DS's +-150 (up positive)
s16 axis(int v, bool flip)
{
	int d = v - 128;
	if (d > 127)
		d = 127;
	int c = d * 150 / 127;
	return (s16)(flip ? -c : c);
}

// The direction bits the 3DS sets from a stick pushed past about a quarter
u32 stickBits(PadStick s, u32 right, u32 left, u32 up, u32 down)
{
	const int kPush = 40;
	u32 b = 0;
	if (s.dx > kPush) b |= right;
	if (s.dx < -kPush) b |= left;
	if (s.dy > kPush) b |= up;
	if (s.dy < -kPush) b |= down;
	return b;
}
}

void padInit()
{
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
	SceTouchPanelInfo info;
	memset(&info, 0, sizeof(info));
	if (sceTouchGetPanelInfo(SCE_TOUCH_PORT_BACK, &info) >= 0 && info.maxAaX > info.minAaX && info.maxAaY > info.minAaY)
	{
		s_rearX0 = info.minAaX, s_rearY0 = info.minAaY, s_rearX1 = info.maxAaX, s_rearY1 = info.maxAaY;
		logf("pad: rear panel %d,%d to %d,%d", s_rearX0, s_rearY0, s_rearX1, s_rearY1);
	}
}

void padScan()
{
	SceCtrlData c;
	memset(&c, 0, sizeof(c));
	sceCtrlPeekBufferPositive(0, &c, 1);
	u32 held = 0;
	static const struct { unsigned vita; u32 key; } kMap[] = {
		{ SCE_CTRL_CROSS, KEY_A }, { SCE_CTRL_CIRCLE, KEY_B }, { SCE_CTRL_TRIANGLE, KEY_X }, { SCE_CTRL_SQUARE, KEY_Y },
		{ SCE_CTRL_LTRIGGER, KEY_L }, { SCE_CTRL_RTRIGGER, KEY_R }, { SCE_CTRL_START, KEY_START },
		{ SCE_CTRL_SELECT, KEY_SELECT }, { SCE_CTRL_UP, KEY_DUP }, { SCE_CTRL_DOWN, KEY_DDOWN },
		{ SCE_CTRL_LEFT, KEY_DLEFT }, { SCE_CTRL_RIGHT, KEY_DRIGHT },
	};
	for (const auto& m : kMap)
		if (c.buttons & m.vita)
			held |= m.key;
	s_left = { axis(c.lx, false), axis(c.ly, true) };
	s_right = { axis(c.rx, false), axis(c.ry, true) };
	held |= stickBits(s_left, KEY_CPAD_RIGHT, KEY_CPAD_LEFT, KEY_CPAD_UP, KEY_CPAD_DOWN);
	held |= stickBits(s_right, KEY_CSTICK_RIGHT, KEY_CSTICK_LEFT, KEY_CSTICK_UP, KEY_CSTICK_DOWN);

	SceTouchData front, back;
	memset(&front, 0, sizeof(front));
	memset(&back, 0, sizeof(back));
	sceTouchPeek(SCE_TOUCH_PORT_FRONT, &front, 1);
	sceTouchPeek(SCE_TOUCH_PORT_BACK, &back, 1);
	if (front.reportNum > 0)
	{
		// On the panel the bottom screen's picture is shown in (platform/display.hpp); elsewhere a touch means nothing, but
		// for one that began on the panel and slid off it (a drag), held to its edge
		const DisplayRect r = displayPanel();
		const float px = front.report[0].x * 960.0f / kFrontW, py = front.report[0].y * 544.0f / kFrontH;
		const bool on = px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
		if (on || (s_held & KEY_TOUCH))
		{
			const DisplayRect u = displayTouchUnits();
			const int x = (int)((px - r.x) * u.w / r.w), y = (int)((py - r.y) * u.h / r.h);
			s_touch.px = (u16)(x < 0 ? 0 : x >= (int)u.w ? (int)u.w - 1 : x);
			s_touch.py = (u16)(y < 0 ? 0 : y >= (int)u.h ? (int)u.h - 1 : y);
			held |= KEY_TOUCH;
		}
	}
	// (the panel's x runs left to right as seen from the front, as its halves' ZL and ZR)
	s_rearN = 0;
	for (unsigned i = 0; i < back.reportNum && i < SCE_TOUCH_MAX_REPORT; i++)
	{
		const float x = (float)(back.report[i].x - s_rearX0) / (s_rearX1 - s_rearX0);
		const float y = (float)(back.report[i].y - s_rearY0) / (s_rearY1 - s_rearY0);
		if (s_rearN < kRearMost)
			s_rearXs[s_rearN] = x, s_rearYs[s_rearN] = y, s_rearN++;
		if (padRearCounts(x, y))
			held |= x < 0.5f ? KEY_ZL : KEY_ZR;
	}

	s_down = held & ~s_held;
	s_up = s_held & ~held;
	s_held = held;
}

u32 padDown() { return s_down; }
u32 padHeld() { return s_held; }
u32 padUp() { return s_up; }
PadStick padLeftStick() { return s_left; }
PadStick padRightStick() { return s_right; }
PadTouch padTouch() { return s_touch; }
int padRearTouches(float* xs, float* ys, int most)
{
	int n = 0;
	for (; n < s_rearN && n < most; n++)
		xs[n] = s_rearXs[n], ys[n] = s_rearYs[n];
	return n;
}

// The motion sensors in the frame the game's gyro aim was made for (gyroPlayerSpace, mwworld/player.hpp): [0] about the
// console's left-right axis, [1] about the one out of the screen, [2] about the one through its top edge. The Vita's own: x
// right, y through the top edge, z out of the screen toward the player, turns by the right hand in radians a second. A turn
// about x lifts the view where the game's [0] lowers it, hence the sign
void padMotionStart()
{
	sceMotionStartSampling();
	sceMotionSetDeadband(SCE_FALSE);             // (the game learns the resting offset itself)
}
void padMotionStop() { sceMotionStopSampling(); }
bool padGyroDps(float out[3])
{
	SceMotionSensorState s;
	memset(&s, 0, sizeof(s));
	out[0] = out[1] = out[2] = 0.0f;
	if (sceMotionGetSensorState(&s, 1) < 0)
		return false;
	const float k = 57.29578f;
	out[0] = -s.gyro.x * k;
	out[1] = s.gyro.z * k;
	out[2] = s.gyro.y * k;
	return true;
}
bool padAccel(float out[3])
{
	// (gravity itself, 512 to the g: lying on its back the Vita reads -1 on z)
	SceMotionSensorState s;
	memset(&s, 0, sizeof(s));
	out[0] = out[2] = 0.0f;
	out[1] = -512.0f;
	if (sceMotionGetSensorState(&s, 1) < 0)
		return false;
	out[0] = s.accelerometer.x * 512.0f;
	out[1] = s.accelerometer.z * 512.0f;
	out[2] = s.accelerometer.y * 512.0f;
	return true;
}
