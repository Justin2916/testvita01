// The player's settings (settings.txt): controls, gyro, subtitles, read at start and written on change
#include "components/debug/measure.hpp"
#include <cstdarg>
#include <algorithm>
#include <array>
#include <functional>
#include <sys/stat.h>
#include <tex3ds.h>
#include <citro2d.h>
#include "mwbase/session.hpp"
#include "mwinput/bindings.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "platform/console.hpp"
#include "components/debug/debuglog.hpp"
#include "platform/display.hpp"
#include "platform/gamma.hpp"
#include "platform/pad.hpp"
#include <malloc.h>

static const char* kSettingsPath = "ux0:data/vitawind/settings.txt";
#ifdef __vita__
int g_controlLayout = CONTROLS_VITA;
#else
int g_controlLayout = CONTROLS_SKYRIM;
#endif
int g_gyroAim = 0;                // gyro aim starts off (until it is tried on the device): Options turns it on
int g_lookSpeed = kLookDefaultPct, g_geTurnSpeed = 100, g_stylusSpeed = 100;
bool g_stylusButtons = true;
int g_stickZonePct = kStickZoneDefaultPct;
int g_rearTouchX = kRearTouchDefaultPct, g_rearTouchY = kRearTouchDefaultPct;
int g_textSizePct = kTextSizeDefaultPct;
bool g_invertY = false;
bool g_geLookAhead = true;       // (on, as GoldenEye 64's; scripted runs start with it off: LOOKAHEAD:on)
bool g_subtitles = true;
int g_depthMode = DEPTH_16_IN_3D;
static int s_gyroSens = 100;      // gyro aim's sensitivity, kept while it is off

void Session::loadSettings()
{
	// An Old 3DS starts with the GoldenEye layout: one with no C-stick or ZL / ZR (those need a Circle Pad Pro there)
	if (g_profile.goldenEyeAtStart)
		g_controlLayout = CONTROLS_GOLDENEYE;
	// A scripted run starts at gamma 1.00 with Auto gamma off, whatever settings.txt a case before left (Azahar's SD card
	// keeps it), and has no light reading of its own (Azahar's and the PC's would be noise): GAMMA:, AUTOGAMMA:, LUX:,
	// CAMLUMA: change them. (A test reload keeps what the case set: main)
	if (autotest)
	{
		g_gammaPct = 100;
		g_autoGamma = 0;
		g_lookSpeed = g_geTurnSpeed = g_stylusSpeed = 100;
		g_stylusButtons = true;
		g_stickZonePct = kStickZoneDefaultPct;
		g_rearTouchX = g_rearTouchY = kRearTouchDefaultPct;
		g_textSizePct = kTextSizeDefaultPct;
		g_invertY = false;
		g_geLookAhead = false;
		g_subtitles = true;
		g_depthMode = DEPTH_24;          // (DEPTH16:on asks for the 16-bit buffer)
	}
	// (#36) Keep it smooth is gone: the Vita's view is always as far as set, never closing in by itself (the frame rate
	// limit alone holds the speed), a first start with no file too. A scripted run's VIEWSCALE: and ADAPTVIEW: still
	// try the closing-in view (testdrive/opspose.cpp); the 3DS's Min / Mid / Max / Auto stay for its own menu
	if (kOneScreen && !autotest)
		viewMode = VIEW_MAX;
	FILE* f = fopen(kSettingsPath, "r");
	if (!f)
		return;
	bool gyroOff = false, gyroOn = false, sawView = false, sawViewPct = false, sawShares = false;
	int pictureVersion = 0;            // (#36: pictureversion=36, the dials in #36's terms)
	char line[64];
	while (fgets(line, sizeof(line), f))
	{
		// (an older file's stereo= line is left unread: the 3D slider alone decides)
		if (bindingsRead(line)) {}
		else if (vitaControls() && strncmp(line, "controls=", 9) == 0) {}      // (the Vita has its own)
		else if (strncmp(line, "difficulty=", 11) == 0) difficulty = atoi(line + 11);
		else if (strncmp(line, "effects=", 8) == 0) effectsVolume = atoi(line + 8);
		else if (strncmp(line, "music=", 6) == 0) musicVolume = atoi(line + 6);
		else if (strncmp(line, "controls=classic", 16) == 0) g_controlLayout = CONTROLS_CLASSIC;
		else if (strncmp(line, "combat=gbac", 11) == 0) combatMode = COMBAT_GBAC;
		else if (strncmp(line, "numbers=on", 10) == 0) hitIndicators = true;
		else if (strncmp(line, "numbers=off", 11) == 0) hitIndicators = false;
		else if (strncmp(line, "autosavedoor=", 13) == 0) autosaveDoor = std::max(0, std::min(60, atoi(line + 13)));
		else if (strncmp(line, "autosavetravel=", 15) == 0) autosaveTravel = strncmp(line + 15, "off", 3) != 0;
		else if (strncmp(line, "autosaverest=", 13) == 0) autosaveRest = strncmp(line + 13, "off", 3) != 0;
		else if (strncmp(line, "bestattack=", 11) == 0) bestAttack = strncmp(line + 11, "on", 2) == 0;
		else if (strncmp(line, "combat=vanilla", 14) == 0) combatMode = COMBAT_VANILLA;
		else if (strncmp(line, "controls=xbox", 13) == 0) g_controlLayout = CONTROLS_SKYRIM;
		else if (strncmp(line, "controls=skyrim", 15) == 0) g_controlLayout = CONTROLS_SKYRIM;
		else if (strncmp(line, "controls=goldeneye", 18) == 0) g_controlLayout = CONTROLS_GOLDENEYE;
		else if (strncmp(line, "controls=stylus", 15) == 0) g_controlLayout = CONTROLS_STYLUS;
		else if (strncmp(line, "gyroaim=off", 11) == 0) gyroOff = true;
		else if (strncmp(line, "gyroaim=on", 10) == 0) gyroOn = true;
		else if (strncmp(line, "gyrosens=", 9) == 0 && atoi(line + 9) > 0) s_gyroSens = atoi(line + 9);
		else if (autotest) {}
		else if (strncmp(line, "viewpct=", 8) == 0) g_picture.view = atoi(line + 8), sawViewPct = true;
		else if (strncmp(line, "pictureversion=", 15) == 0) pictureVersion = atoi(line + 15);
		else if (strncmp(line, "detailshare=", 12) == 0) g_picture.detailShare = std::max(1, atoi(line + 12)), sawShares = true;
		else if (strncmp(line, "peopleshare=", 12) == 0) g_picture.peopleShare = std::max(1, atoi(line + 12)), sawShares = true;
		else if (strncmp(line, "detail=", 7) == 0) g_picture.detail = atoi(line + 7);
		else if (strncmp(line, "people=", 7) == 0) g_picture.people = atoi(line + 7);
		else if (strncmp(line, "motion=", 7) == 0) g_picture.motion = atoi(line + 7);
		else if (strncmp(line, "stats=", 6) == 0) g_picture.stats = strncmp(line + 6, "on", 2) == 0;
		else if (strncmp(line, "fardetail=", 10) == 0) g_picture.scenery = atoi(line + 10);
		else if (strncmp(line, "hud=", 4) == 0) g_picture.hud = atoi(line + 4);
		else if (strncmp(line, "minimap=", 8) == 0) g_picture.minimap = strncmp(line + 8, "off", 3) != 0;
		else if (strncmp(line, "fpscap=", 7) == 0)
		{
			const int c = atoi(line + 7);
			g_picture.fpsCap = c == 20 || c == 30 || c == 40 || c == 45 || c == 50 ? c : 60;
		}
		else if (strncmp(line, "aimfps=", 7) == 0) g_picture.aim = atoi(line + 7) == 30 ? 30 : 60;
		else if (strncmp(line, "antialias=", 10) == 0) g_picture.antialias = atoi(line + 10);
		else if (strncmp(line, "gamma=", 6) == 0)
			g_gammaPct = std::max(kGammaMinPct, std::min(kGammaMaxPct, atoi(line + 6)));
		else if (strncmp(line, "autogamma=on", 12) == 0) g_autoGamma = 1;
		else if (strncmp(line, "autogamma=off", 13) == 0) g_autoGamma = 0;
		else if (strncmp(line, "stickzone=", 10) == 0)
			g_stickZonePct = std::max(kStickZoneMinPct, std::min(kStickZoneMaxPct, atoi(line + 10)));
		else if (strncmp(line, "textsize=", 9) == 0)
			g_textSizePct = std::max(kTextSizeMinPct, std::min(kTextSizeMaxPct, atoi(line + 9)));
		else if (strncmp(line, "reartouchx=", 11) == 0)
			g_rearTouchX = std::max(kRearTouchMinPct, std::min(kRearTouchMaxPct, atoi(line + 11)));
		else if (strncmp(line, "reartouchy=", 11) == 0)
			g_rearTouchY = std::max(kRearTouchMinPct, std::min(kRearTouchMaxPct, atoi(line + 11)));
		else if (strncmp(line, "lookspeed=", 10) == 0) g_lookSpeed = std::max(kLookMinPct, std::min(kLookMaxPct, atoi(line + 10)));
		else if (strncmp(line, "geturn=", 7) == 0) g_geTurnSpeed = std::max(kGeTurnMinPct, std::min(kGeTurnMaxPct, atoi(line + 7)));
		else if (strncmp(line, "stylusbuttons=", 14) == 0) g_stylusButtons = strncmp(line + 14, "off", 3) != 0;
		else if (strncmp(line, "stylusspeed=", 12) == 0)
			g_stylusSpeed = std::max(kStylusMinPct, std::min(kStylusMaxPct, atoi(line + 12)));
		// (an older file's geaim= is left unread: the GoldenEye aim looks at the look speed)
		else if (strncmp(line, "lookahead=", 10) == 0) g_geLookAhead = strncmp(line + 10, "on", 2) == 0;
		else if (strncmp(line, "inverty=", 8) == 0) g_invertY = strncmp(line + 8, "on", 2) == 0;
		else if (strncmp(line, "subtitles=", 10) == 0) g_subtitles = strncmp(line + 10, "off", 3) != 0;
		else if (strncmp(line, "depth=", 6) == 0 && !autotest)
			g_depthMode = strncmp(line + 6, "24", 2) == 0 ? DEPTH_24 : strncmp(line + 6, "16in3d", 6) == 0 ? DEPTH_16_IN_3D : DEPTH_16;
		else if (strncmp(line, "view=", 5) == 0)
		{
			viewMode = strncmp(line + 5, "min", 3) == 0 ? VIEW_MIN : strncmp(line + 5, "max", 3) == 0 ? VIEW_MAX
				: strncmp(line + 5, "mid", 3) == 0 ? VIEW_MID : VIEW_AUTO;
			sawView = true;
		}
		// (an older file's dynview=: off was the whole view)
		else if (strncmp(line, "dynview=", 8) == 0 && !sawView)
			viewMode = strncmp(line + 8, "off", 3) == 0 ? VIEW_MAX : VIEW_AUTO;
	}
	fclose(f);
	bindingsLoaded();
	bool converted = false;
	if (!autotest)
	{
		if (kOneScreen)
			viewMode = VIEW_MAX;         // (an older file's view=auto read above)
		// (#36) A file from before #36: the dials put in today's terms once, the picture as it was (pictureFromBefore36)
		if (sawViewPct && pictureVersion < 36)
		{
			const PictureDials was = g_picture;
			pictureFromBefore36(g_picture);
			converted = true;
			logf("settings: the picture's dials from before #36 put in #36's terms: view %d%% small things %d%% people %d%% "
				"(were %d%% %d%% %d%%)", g_picture.view, g_picture.detail, g_picture.people, was.view, was.detail, was.people);
		}
		else if (!sawShares)
			pictureShareOf(g_picture);
		// (#37) #36's Very high, 300 / 310 / 300, is 300 / 300 / 300 now (as the user asked: the preset and View's reset
		// agree): a file that has exactly it is moved to it once. Small things 10 m nearer at 300 m; nothing else differs
		if (sawViewPct && pictureVersion < 37 && pictureFrom36(g_picture))
		{
			converted = true;
			logf("settings: #36's Very high (300%% / 310%% / 300%%) is 300%% / 300%% / 300%% from #37");
		}
		pictureApply();
		viewScale = viewDrawn = g_profile.viewScaleMax;
	}
	// Gyro aim as it was left, at its sensitivity (it was turned off at every start while untried on the device, and
	// the setting seemed not to be kept). A scripted run starts with it off
	g_gyroAim = gyroOn && !gyroOff && !autotest ? s_gyroSens : 0;
	if (converted)
		saveSettings();                  // (once: the file says pictureversion=37 from now on)
}

void Session::saveSettings()
{
	// (#38) the benchmark plays with settings of its own, in memory: the player's file stays as it was
	if (g_benchmarkGuard)
	{
		logf("settings: not written (the benchmark is running: your settings.txt is kept as it was)");
		return;
	}
	std::string text;
	auto put = [&text](const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
		char line[256];
		va_list args;
		va_start(args, fmt);
		vsnprintf(line, sizeof(line), fmt, args);
		va_end(args);
		text += line;
	};
	put("difficulty=%d\neffects=%d\nmusic=%d\n", difficulty, effectsVolume, musicVolume);
	// (the Skyrim layout is written under the name it had, xbox: a file from either build reads in the other)
	static const char* kLayouts[5] = { "xbox", "classic", "goldeneye", "stylus", "vita" };
	put("controls=%s\n", kLayouts[g_controlLayout >= 0 && g_controlLayout < 5 ? g_controlLayout : 0]);
	text += bindingsWrite();
	if (g_gyroAim > 0)
		s_gyroSens = g_gyroAim;
	put("gyroaim=%s\ngyrosens=%d\n", g_gyroAim > 0 ? "on" : "off", s_gyroSens);
	put("combat=%s\n", combatMode == COMBAT_GBAC ? "gbac" : "vanilla");
	put("numbers=%s\n", hitIndicators ? "on" : "off");
	put("bestattack=%s\n", bestAttack ? "on" : "off");
	put("autosavedoor=%d\nautosavetravel=%s\nautosaverest=%s\n", autosaveDoor, autosaveTravel ? "on" : "off",
		autosaveRest ? "on" : "off");
	put("gamma=%d\n", g_gammaPct);
	if (g_autoGamma >= 0)                // (not chosen: the console's default, on with QTM)
		put("autogamma=%s\n", g_autoGamma ? "on" : "off");
	put("lookspeed=%d\ngeturn=%d\ninverty=%s\n", g_lookSpeed, g_geTurnSpeed, g_invertY ? "on" : "off");
	put("stylusspeed=%d\nstylusbuttons=%s\n", g_stylusSpeed, g_stylusButtons ? "on" : "off");
	put("stickzone=%d\n", g_stickZonePct);
	put("reartouchx=%d\nreartouchy=%d\n", g_rearTouchX, g_rearTouchY);
	put("textsize=%d\n", g_textSizePct);
	put("lookahead=%s\n", g_geLookAhead ? "on" : "off");
	put("subtitles=%s\n", g_subtitles ? "on" : "off");
	put("depth=%s\n", g_depthMode == DEPTH_24 ? "24" : g_depthMode == DEPTH_16_IN_3D ? "16in3d" : "16");
	put("view=%s\n", viewMode == VIEW_MIN ? "min" : viewMode == VIEW_MAX ? "max" : viewMode == VIEW_MID ? "mid" : "auto");
	put("viewpct=%d\ndetail=%d\npeople=%d\nmotion=%d\naimfps=%d\nantialias=%d\n", g_picture.view, g_picture.detail,
		g_picture.people, g_picture.motion, g_picture.aim, g_picture.antialias);
	put("pictureversion=37\ndetailshare=%d\npeopleshare=%d\n", g_picture.detailShare, g_picture.peopleShare);
	put("fardetail=%d\nfpscap=%d\n", g_picture.scenery, g_picture.fpsCap);
	if (g_picture.stats >= 0)
		put("stats=%s\n", g_picture.stats ? "on" : "off");
	put("hud=%d\nminimap=%s\n", g_picture.hud, g_picture.minimap ? "on" : "off");
	put("dynview=%s\n", viewMode == VIEW_AUTO ? "on" : "off");     // (for an older build reading the file)
	// (#38) what changed, for the log: "mark: setting fpscap 40 -> 30" (the report cuts a session at these)
	{
		std::string before;
		if (FILE* old = fopen(kSettingsPath, "r"))
		{
			char buf[1024];
			size_t n;
			while ((n = fread(buf, 1, sizeof(buf), old)) > 0)
				before.append(buf, n);
			fclose(old);
		}
		auto valueOf = [](const std::string& all, const std::string& key) {
			size_t at = 0;
			while (at < all.size())
			{
				size_t end = all.find('\n', at);
				if (end == std::string::npos)
					end = all.size();
				if (all.compare(at, key.size() + 1, key + "=") == 0)
					return all.substr(at + key.size() + 1, end - at - key.size() - 1);
				at = end + 1;
			}
			return std::string("(none)");
		};
		size_t at = 0;
		int told = 0;
		while (at < text.size() && !before.empty() && told < 12)
		{
			size_t end = text.find('\n', at), eq = text.find('=', at);
			if (end == std::string::npos)
				end = text.size();
			if (eq != std::string::npos && eq < end)
			{
				const std::string key = text.substr(at, eq - at), now = text.substr(eq + 1, end - eq - 1), was = valueOf(before, key);
				if (was != now)
				{
					logf("mark: setting %s %s -> %s", key.c_str(), was.c_str(), now.c_str());
					told++;
				}
			}
			at = end + 1;
		}
	}
	FILE* f = fopen(kSettingsPath, "w");
	if (!f)
		return;
	fwrite(text.data(), 1, text.size(), f);
	fclose(f);
}
