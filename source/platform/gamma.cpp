#include "platform/sys.hpp"
#include <math.h>
#include <stdlib.h>
#include "platform/gamma.hpp"
#include "components/debug/debuglog.hpp"

int g_gammaPct = 100;
int g_autoGamma = -1;

// Where the light reading ends: at or under kDimLux no lift, at or over kBrightLux kMaxLift, between them along log(lux).
// Tuned from a New 3DS's own log: QTM read 27-61 lux in the dark, about 110 in a dim room and 1400-1900 in bright light
// (it reads far lower than a light meter: 500 / 10000 left the lift at 1.15 in the brightest light it saw). The full
// lift, 2 (1.5 was too little in bright light on the console), comes at 800, under the bright light it read, so a lit
// room already gets most of it; a dim room none. The camera's 0..255 mean has its own two ends and lift, still guesses
// (internal plan: gamma.md).
// Sunlight: a tour of real rooms on a New 3DS read 0 in the dark, 600-1000 in a room lit by
// daylight, and 1380-1500 alike in indirect sun, direct sun indoors and direct sun outdoors (QTM tops out there). At
// lift 2 the top screen was unreadable from indirect sun on, so past kBrightLux the lift goes on up to kSunLift at
// kSunLux. (Turning the backlight up to level 5 in sun as well was tried: it came on only in direct sun, where the
// glare hid the difference, and it overrode the player's own setting).
// The camera (2DS, Old 3DS) on the same steps, from a tour on an Old 2DS: a lit garage read 123 and looked right at 2;
// indirect daylight outdoors read 165, and at 1.75 (the old curve: full lift 2 at 200) a dark interior stayed too dark.
// So kBrightLuma gives 2 and kSunLuma 3, as a lit room and the sun do on QTM.
// Past the full lift the light can only rise to the textures' own colours, and Gamma's slider over that did little on
// the console: in sun the whole 3D picture is also multiplied by up to kSunGain (combiner stage 5: mwrender's
// bindPipeline), the fog and the sky with it, the HUD not
static const float kMaxLift = 2.0f;
static const float kSunLift = 3.0f;
static const float kDimLux = 200.0f, kBrightLux = 800.0f, kSunLux = 1300.0f;
static const float kDimLuma = 60.0f, kBrightLuma = 120.0f, kSunLuma = 165.0f;
static const float kSunGain = 1.6f;
static const float kGainPerSec = 0.3f;           // the gain moves at most this far a second (as the value: no jumps)
static const float kMinGamma = 0.8f, kMaxGamma = 4.0f;     // (Gamma's slider over 100 still adds to the full lift)
static const float kPollSecs = 3.0f;             // QTM read this often
static const float kLuxSmoothSecs = 6.0f;        // a thumb over the camera or an exposure jump doesn't pump the picture
static const float kEasePerSec = 0.5f;           // the value used moves at most this far a second

static GammaSensor s_sensor = SENSOR_NONE;
static float s_lux = -1.0f;                      // smoothed QTM reading (-1: none yet)
static float s_lift = 1.0f;
static float s_loggedLift = -1.0f;
static float s_value = -1.0f;                    // the value used (-1: not yet, the first update sets it whole)
static float s_gain = 1.0f;                      // the bright-light gain used
static float s_pollIn = 0.0f;
static float s_testLux = -1.0f;
static int s_testLuma = -1;
static volatile int s_camLuma = -1;              // the loading screen's camera reading (written by its thread)
static bool s_camRunning = false;
static int s_camFailures = 0;
static bool s_qtmOpen = false;                   // QTM's session is open (only while Auto gamma reads from it)
static bool s_qtmReal = false;                   // ... as a real qtmInit (a test's LUX: opens none)

// QTM drives the head tracking and its IR LED beside the inner camera: a session is held only while Auto gamma polls it
static bool qtmSessionOpen()
{
	if (s_qtmOpen)
		return true;
	s_qtmReal = false;
	s_qtmOpen = true;
	return s_qtmOpen;
}

static void qtmSessionClose()
{
	if (!s_qtmOpen)
		return;
	s_qtmOpen = s_qtmReal = false;
}

static float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static float liftFor(float t, float maxLift)
{
	return 1.0f + (maxLift - 1.0f) * clampf(t, 0.0f, 1.0f);
}

static void setLift(float lift, const char* from, float reading)
{
	s_lift = lift;
	if (fabsf(lift - s_loggedLift) >= 0.05f)
	{
		logf("gamma: %s %.0f, lift %.2f", from, reading, lift);
		s_loggedLift = lift;
	}
}

static void useLux(float lux)
{
	if (!(lux >= 0.0f) || !isfinite(lux))
		return;
	// Smoothed on log(lux), as the lift is read: in lux a drop from 2000 to 100 took half a minute to show
	float k = s_lux < 0.0f ? 1.0f : fminf(1.0f, kPollSecs / kLuxSmoothSecs);
	if (k >= 1.0f)
		s_lux = lux;
	else
		s_lux = expf(logf(fmaxf(s_lux, 1.0f)) + (logf(fmaxf(lux, 1.0f)) - logf(fmaxf(s_lux, 1.0f))) * k);
	float l = logf(fmaxf(s_lux, 1.0f));
	float lift = s_lux <= kBrightLux
		? liftFor((l - logf(kDimLux)) / (logf(kBrightLux) - logf(kDimLux)), kMaxLift)
		: kMaxLift + (kSunLift - kMaxLift) * clampf((l - logf(kBrightLux)) / (logf(kSunLux) - logf(kBrightLux)), 0.0f, 1.0f);
	setLift(lift, "lux", lux);
}

static void useLuma(int luma)
{
	if (luma < 0)
		return;
	float lift = luma <= kBrightLuma
		? liftFor((luma - kDimLuma) / (kBrightLuma - kDimLuma), kMaxLift)
		: kMaxLift + (kSunLift - kMaxLift) * clampf((luma - kBrightLuma) / (kSunLuma - kBrightLuma), 0.0f, 1.0f);
	setLift(lift, "camera luma", (float)luma);
}


// (the Vita has no camera reading: a test's LUMA stands in for one)
static void camRead()
{
	s_camLuma = -1;
}

void gammaInit()
{
	s_sensor = SENSOR_NONE;
	logf("gamma: light reading %s", s_sensor == SENSOR_QTM ? "QTM lux" : s_sensor == SENSOR_CAMERA
		? "inner camera at loading screens" : "none");
}

void gammaExit()
{
	gammaLoadEnd();
	qtmSessionClose();
}

bool gammaQtmOpen()
{
	return s_qtmOpen;
}

GammaSensor gammaSensor()
{
	return s_sensor;
}

bool gammaAutoOn()
{
	return s_sensor != SENSOR_NONE && (g_autoGamma > 0 || (g_autoGamma < 0 && s_sensor == SENSOR_QTM));
}

float gammaLift()
{
	return gammaAutoOn() ? s_lift : 1.0f;
}

float gammaValue()
{
	return s_value < 0.0f ? 1.0f : s_value;
}

// The bright-light gain: none up to the full lift, kSunGain at the sun's
static float gainTarget()
{
	return 1.0f + (kSunGain - 1.0f) * clampf((gammaLift() - kMaxLift) / (kSunLift - kMaxLift), 0.0f, 1.0f);
}

float gammaSunGain()
{
	return s_gain;
}

static float gammaTarget()
{
	return clampf(g_gammaPct / 100.0f * gammaLift(), kMinGamma, kMaxGamma);
}

float gammaUpdate(float dt)
{
	bool readQtm = s_sensor == SENSOR_QTM && gammaAutoOn();
	if (!readQtm && s_qtmOpen)
	{
		qtmSessionClose();
		s_pollIn = 0.0f;                 // (on again: read at once)
	}
	if (readQtm && (s_pollIn -= dt) <= 0.0f)
	{
		s_pollIn = kPollSecs;
		float lux = s_testLux;
		bool open = qtmSessionOpen();
		(void)open;
		useLux(lux);
	}
	float target = gammaTarget();
	if (s_value < 0.0f)
		s_value = target;
	else if (s_value < target)
		s_value = fminf(target, s_value + kEasePerSec * dt);
	else if (s_value > target)
		s_value = fmaxf(target, s_value - kEasePerSec * dt);
	float gain = gainTarget();
	s_gain = s_gain < gain ? fminf(gain, s_gain + kGainPerSec * dt) : fmaxf(gain, s_gain - kGainPerSec * dt);
	return s_value;
}

void gammaLoadStart()
{
	if (s_sensor != SENSOR_CAMERA || !gammaAutoOn() || s_camRunning)
		return;
	if (s_testLuma >= 0)
	{
		s_camLuma = s_testLuma;
		s_camRunning = true;
		return;
	}
	s_camRunning = true;
	camRead();
}

void gammaLoadEnd()
{
	if (!s_camRunning)
		return;
	s_camRunning = false;
	if (s_camLuma < 0)
	{
		if (s_camFailures++ == 0)
			logf("gamma: no camera reading at this load (the last one stays)");
		return;
	}
	useLuma(s_camLuma);
	s_value = gammaTarget();         // (behind the loading screen: no easing)
	s_gain = gainTarget();
}

void gammaTestLux(float lux)
{
	s_sensor = SENSOR_QTM;
	s_testLux = lux;
	s_pollIn = 0.0f;
}

void gammaTestLuma(int luma)
{
	s_sensor = SENSOR_CAMERA;
	s_testLux = -1.0f;
	s_testLuma = luma;
}
