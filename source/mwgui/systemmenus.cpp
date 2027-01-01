// The Vita's other menus, on its whole display: the game menu, the options with the buttons' page, questions and messages, what
// a chest or a body holds. The tabbed ones are in menus.cpp
#include "mwbase/momentnote.hpp"
#include "platform/sys.hpp"
#include "components/debug/logpack.hpp"
#include "components/debug/testswitch.hpp"
#include "testdrive/benchmark.hpp"
#include "version.hpp"
#include <algorithm>
#include <citro2d.h>
#include <cmath>
#include <functional>

#include "components/debug/debuglog.hpp"
#include "mwbase/session.hpp"
#include "mwgui/brand.hpp"
#include "mwgui/savegamedialog.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwinput/bindings.hpp"
#include "mwsound/soundmanagerimp.hpp"
#include "platform/console.hpp"
#include "platform/gamma.hpp"
#include "platform/pad.hpp"

namespace B = Brand;

extern bool g_gyroCalibrate;      // (mwinput/inputmanagerimp.cpp)

// ---- Start

void Session::drawWideGameMenu()
{
	const UiInput& in = uiIn();
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.62f));
	// (save and quit: the word on screen first, then the save, which takes seconds late in a game, then the quit)
	if (quitSaving)
	{
		B::text(B::kW / 2, B::kH / 2 - 20, 1.1f, B::kBone, quitSaving < 0 ? "Game saved. Closing..." : w.game.gmstLabel("snotifymessage4", "Saving..."), 0);
		if (quitSaving < 0)
			wantQuit = true;
		else if (++quitSaving > 2)
			quitSaving = save() ? -1 : 0;
		return;
	}
	if (quitAsk)
	{
		drawQuitAsk();
		return;
	}
	// (#38: Note this moment, for a test: a picture and what was going on, TESTING.md)
	enum { RESUME, QUICKSAVE, SAVES, REST, OPTIONS, NOTE, QUIT, COUNT };
	const std::string names[COUNT] = { "Return to game", "Quick save", "Save and load", w.game.gmst("srestmenuxbox", "Rest / Wait"),
		"Options", "Note this moment", "Quit" };
	const bool can = !wantName && pendingMenus.empty();
	const bool enabled[COUNT] = { true, can, !wantName, restEnabled(), true, true, true };
	if (in.down & KEY_DOWN)
		focus = (focus + 1) % COUNT;
	if (in.down & KEY_UP)
		focus = (focus + COUNT - 1) % COUNT;
	const float mw = 380, mh = 56, x = 84, y = (B::kH - COUNT * mh) / 2;
	B::plate(0, 0, x + mw + 40, B::kH, 0.66f);
	uiRect(x + mw + 40, 0, 1, B::kH, B::fade(B::kBronze, 0.8f));
	int hit = -1;
	for (int i = 0; i < COUNT; i++)
		if (B::choice(x, y + i * mh, mw, mh - 6, names[i], "", i == focus, enabled[i]) || (i == focus && enabled[i] && (in.down & KEY_A)))
			hit = i;
	// who and where, beside it
	const float sx = x + mw + 84;
	B::text(sx, 170, 1.2f, B::kBone, w.stats.name);
	const ClassDef* c = w.playerClass();
	B::text(sx, 212, 0.72f, B::kGold, w.game.gmstLabel("slevel", "Level") + " " + std::to_string(w.stats.level) + (c ? " " + c->name : std::string()));
	B::text(sx, 244, 0.72f, B::kAsh, w.game.cellLabel(w.cellName()));
	B::text(sx, 270, 0.72f, B::kAsh, dateText());
	B::text(sx, B::kH - 76, 0.55f, B::fade(B::kAsh, 0.7f), B::fitted("Vita-Wind build " + std::to_string(kVitaWindBuild) +
		(testSwitchAny() ? "  test launch: " + std::string(testSwitchSummary()) : ""), 0.55f, B::kW - sx - 24));
	B::hints({ { B::CROSS, "Choose" }, { B::CIRCLE, "Return to game" } }, B::kName);
	if (hit < 0 && !(in.down & KEY_B))
		return;
	playSound(-1, "Menu Click");
	if (hit == QUIT)
	{
		quitAsk = true;
		focus = 0;
		return;
	}
	closeScreen();
	if (hit == QUICKSAVE)
		autosave();                    // (the writer thread's, as the door's: it says so itself when done)
	else if (hit == SAVES)
	{
		saveList = savesList(dataDir);
		openScreen(SCR_SAVES);
	}
	else if (hit == REST)
		openRest(false);
	else if (hit == NOTE)
		noteAsk();
	else if (hit == OPTIONS)
		openScreen(SCR_OPTIONS);
}

// ---- options

void Session::drawWideOptions()
{
	static const Screen kTabs[6] = { SCR_OPTIONS, SCR_AUDIO, SCR_DISPLAY, SCR_LOOK, SCR_CONTROLS, SCR_TESTING };
	int at = 0;
	while (at < 5 && kTabs[at] != screen)
		at++;
	const UiInput kept = uiIn();
	if (bindingPick >= 0)
		uiBlock();
	const int to = B::tabs({ "Game", w.game.gmstLabel("saudio", "Audio"), "Picture", w.game.gmstLabel("scontrols", "Controls"), "Buttons", "Testing" }, at);
	if (to >= 0 && to != at)
	{
		openScreen(kTabs[to]);
		uiBlock();
	}
	const UiInput& in = uiIn();
	bool changed = false;
	if (screen == SCR_CONTROLS)
	{
		drawWideButtons(kept);
		return;
	}
	// A setting: its name, what it is now, what it is for. frac 0 to 1: shown as a bar too, which a finger can drag (set)
	struct Option { std::string name, value, note; std::function<void(int)> step; float frac = -1.0f; std::function<void(float)> set; };
	std::vector<Option> options;
	auto number = [&](const std::string& name, const std::string& value, const std::string& note, int& v, int lo, int hi, int by) {
		Option o = { name, value, note, [&v, lo, hi, by](int d) { v = std::max(lo, std::min(hi, v + d * by)); } };
		o.frac = (float)(v - lo) / (hi - lo);
		o.set = [&v, lo, hi, by](float f) { v = lo + (int)roundf(f * (hi - lo) / by) * by; };
		options.push_back(o);
	};
	auto onOff = [](bool on) { return std::string(on ? "On" : "Off"); };
	auto flag = [&](const std::string& name, bool& v, const std::string& note) {
		options.push_back({ name, onOff(v), note, [&v](int) { v = !v; } });
	};
	char buf[48];
	int rearFirst = -1;                  // (the rear pad's two rows, on the Controls page)
	if (screen == SCR_OPTIONS)
	{
		number(w.game.gmstLabel("sdifficulty", "Difficulty"), std::to_string(difficulty), "0 is Morrowind's own. Above it foes hit harder and take less.", difficulty, -100, 100, 10);
		options.push_back({ "Combat", combatMode == COMBAT_GBAC ? "Glancing blows" : "Morrowind's", combatMode == COMBAT_GBAC
			? "A miss glances for half the damage, a strong hit can be critical. The same damage on average."
			: "Every blow is rolled to hit or miss.", [this](int) { combatMode = combatMode == COMBAT_GBAC ? COMBAT_VANILLA : COMBAT_GBAC; } });
		flag("Damage numbers", hitIndicators, "What each blow does, by the crosshair.");
		flag("Best attack", bestAttack, "Always the weapon's best attack. Off: how you move chooses chop, slash or thrust.");
		flag(w.game.gmstLabel("ssubtitles", "Subtitles"), g_subtitles, "Spoken lines are written out.");
		number("HUD size", std::to_string(g_picture.hud) + "%", "The bars, the weapon and spell, and the map while you play.", g_picture.hud, kHudMinPct, kHudMaxPct, 10);
		number("Text size", std::to_string(g_textSizePct) + "%", "What people say, the subtitles and the message boxes.", g_textSizePct,
			kTextSizeMinPct, kTextSizeMaxPct, kTextSizeStepPct);
		flag("Minimap", g_picture.minimap, "The map in the corner while you play.");
		options.push_back({ "Autosave at doors", autosaveDoor == 0 ? "Never" : autosaveDoor == 1 ? "Every door"
			: "Every " + std::to_string(autosaveDoor) + " minutes", autosaveDoor == 0 ? "Doors never save the game."
			: autosaveDoor == 1 ? "Every door saves the game." : "A door saves the game once this long has passed since the last save.",
			[this](int by) {
				static const int kSteps[5] = { 0, 1, 5, 10, 15 };
				int at = 0;
				while (at < 4 && kSteps[at] != autosaveDoor)
					at++;
				autosaveDoor = kSteps[(at + by + 5) % 5];
			} });
		flag("Autosave after travel", autosaveTravel, "Silt striders, boats and guild guides save the game when you arrive.");
		flag("Autosave before rest", autosaveRest, "Resting or waiting saves the game first.");
		options.push_back({ "Performance", onOff(g_picture.stats > 0), "The frame rate and the memory left, along the top.", [](int) { g_picture.stats = g_picture.stats <= 0; } });
	}
	else if (screen == SCR_AUDIO)
	{
		number(w.game.gmstLabel("seffects", "Effects"), std::to_string(effectsVolume) + "%", "Voices, steps, weapons, weather.", effectsVolume, 0, 100, 5);
		number(w.game.gmstLabel("smusic", "Music"), std::to_string(musicVolume) + "%", "", musicVolume, 0, 100, 5);
	}
	else if (screen == SCR_DISPLAY)
	{
		PictureDials& d = g_picture;
		auto percent = [](int v) { return std::to_string(v) + "%"; };
		// (view, small things, people, motion. #36: each a share of the original's farthest view, 7168; Balanced's and High's
		// draw clutter as far as theirs did in #35. #37: Very high 300 / 300 / 300, as View's reset sets it (#36: 310 %,
		// #35's clutter to the unit))
		static const struct { const char* name; int v[4]; } kQuality[5] = { { "Light", { 100, 40, 90, 0 } },
			{ "Balanced", { 140, 70, 150, 1 } }, { "High", { 200, 140, 200, 1 } }, { "Very high", { 300, 300, 300, 2 } },
			{ "Ultra", { 400, 400, 400, 2 } } };
		int q = -1;
		for (int k = 0; k < 5; k++)
			if (d.view == kQuality[k].v[0] && d.detail == kQuality[k].v[1] && d.people == kQuality[k].v[2] && d.motion == kQuality[k].v[3])
				q = k;
		options.push_back({ "Quality", q < 0 ? "Custom" : kQuality[q].name, "Sets the four below it. Light is the fastest.", [&d, q](int by) {
			const int* v = kQuality[q < 0 ? 3 : std::max(0, std::min(4, q + by))].v;
			d.view = v[0], d.detail = v[1], d.people = v[2], d.motion = v[3];
			pictureShareOf(d);
		} });
		// (#36) View is the master: moved, Small things and People are set to its own % (#37), and can be set on their own
		// after it
		auto linked = [&](const std::string& name, const std::string& note, int& v, int lo, int hi, bool master) {
			Option o = { name, percent(v), note, [&d, &v, lo, hi, master](int dir) {
				v = std::max(lo, std::min(hi, v + dir * 10));
				master ? pictureFollowView(d) : pictureShareOf(d);
			} };
			o.frac = (float)(v - lo) / (hi - lo);
			o.set = [&d, &v, lo, hi, master](float f) {
				v = std::max(lo, std::min(hi, lo + (int)roundf(f * (hi - lo) / 10) * 10));
				master ? pictureFollowView(d) : pictureShareOf(d);
			};
			options.push_back(o);
		};
		linked("View distance", "How far you see outdoors. 100% is Morrowind's own farthest. Moving it sets Small things and People to it.",
			d.view, kViewMinPct, kViewMaxPct, true);
		linked("Small things", "How far off plants, crates and the like are drawn. 100% is as far as Morrowind's own view.",
			d.detail, kDetailMinPct, kDetailMaxPct, false);
		linked("People", d.people > 112
			? "People are drawn as far as the loaded cells reach from about 112%; above that, this sets how far their hands and faces stay in full detail."
			: "How far off people are drawn, and drawn in full. 100% is as far as Morrowind's own view.",
			d.people, kPeopleMinPct, kPeopleMaxPct, false);
		static const char* kMotion[3] = { "Light", "Smooth", "Smoothest" };
		options.push_back({ "People's movement", kMotion[d.motion], "How often each person in view is animated.", [&d](int by) { d.motion = (d.motion + by + 3) % 3; } });
		// (of its own, not one of Quality's: what it costs is out of proportion to the rest)
		options.push_back({ "Far detail", d.scenery == 0 ? "Off" : d.scenery == 1 ? "One cell further" : "Two cells further",
			"Far land and buildings in full, not simplified. Costs a lot of speed.", [&d](int by) { d.scenery = (d.scenery + by + kSceneryMax + 1) % (kSceneryMax + 1); } });
		// (#36: Keep it smooth and "60, view adapts" are gone: the view is always as far as set, and this alone holds the
		// speed)
		options.push_back({ "Frame rate limit", d.fpsCap >= 60 ? "60 a second" : std::to_string(d.fpsCap) + " a second",
			d.fpsCap >= 60 ? "As fast as it goes, up to 60, the view always as far as set."
			: d.fpsCap == 20 || d.fpsCap == 30 ? "Held to an even rate: steadier, without the jumps from 50 down to 30."
			: "Held to this rate, a frame up for one refresh and two by turns, the game's clock stepping with them.",
			[&d](int by) {
				static const int kCaps[6] = { 20, 30, 40, 45, 50, 60 };
				int at = 5;
				for (int i = 0; i < 6; i++)
					if (kCaps[i] == d.fpsCap)
						at = i;
				d.fpsCap = kCaps[(at + by + 6) % 6];
			} });
		options.push_back({ "Antialiasing", d.antialias == 4 ? "4x" : d.antialias == 2 ? "2x" : "Off", "Smooths edges. Changes when Vita-Wind next starts.",
			[&d](int by) { const int at = ((d.antialias == 4 ? 2 : d.antialias == 2 ? 1 : 0) + by + 3) % 3; d.antialias = at * 2; } });
		snprintf(buf, sizeof(buf), "%.2f", g_gammaPct / 100.0f);
		number("Brightness", buf, "1.00 is Morrowind's own. Higher helps in daylight.", g_gammaPct, kGammaMinPct, kGammaMaxPct, kGammaStepPct);
	}
	else if (screen == SCR_TESTING)
	{
		// (#38, TESTING.md) What a test run needs, without files made by hand: the benchmark, the logs in one file to send,
		// and the comparison switches, each on for the next start only. What's read from the card is read again every 2 s
		// while the page is open, not every frame
		static u64 s_read = 0;
		static int s_points = 0, s_waiting = 0;
		static std::vector<SaveInfo> s_saves;
		static std::string s_from, s_packNote;
		if (sysTimeMs() - s_read > 2000 || s_read == 0)
		{
			s_read = sysTimeMs();
			s_points = benchmarkRoutePoints();
			s_waiting = logPackWaiting();
			s_from = benchmarkSave();
			s_saves.clear();
			for (SaveInfo& si : savesList(dataDir))
				if (!si.openmw)
					s_saves.push_back(si);
		}
		int chosen = -1;
		for (int i = 0; i < (int)s_saves.size(); i++)
			if (s_saves[i].path == s_from)
				chosen = i;
		const bool ready = chosen >= 0 && s_points >= 2;
		const std::string missing = chosen < 0 && s_points < 2 ? "Choose a save below and record a route first."
			: chosen < 0 ? "Choose the save it starts from below." : "Record a route first, below (in play).";
		options.push_back({ "Run the benchmark", !atTitle ? "At the title" : ready ? "Start" : "Not ready",
			!atTitle ? "Run it from the title screen's Options: it plays a copy of your save by itself, about 6 minutes."
			: !ready ? missing
			: "Plays a copy of the save along your route at 40, 40 with the checks off and 30, then two loads. About 6 minutes. "
			  "Start stops it. Your saves and settings stay as they are.",
			[this, ready](int) {
				if (!atTitle || !ready)
					return;
				g_benchmarkAsked = true;
				closeScreen();
			} });
		options.push_back({ "Benchmark save", chosen >= 0 ? s_saves[chosen].title : s_saves.empty() ? "No saves" : "Choose",
			chosen >= 0 ? "It starts from a copy of " + s_saves[chosen].title + " (" + s_saves[chosen].detail + "). The save itself is never changed."
			: "The save the benchmark starts from. Pick one standing near where the route begins.",
			[chosen](int by) {
				if (s_saves.empty())
					return;
				const int n = (int)s_saves.size();
				benchmarkSetSave(s_saves[chosen < 0 ? 0 : (chosen + by + n) % n].path);
				s_read = 0;
			} });
		options.push_back({ "Record the route", atTitle ? "In play" : benchmarkRecording() ? "Stop" : "Start",
			atTitle ? "Load a game, then come here and start: walk the route (a door or a teleport is fine), then Stop."
			: benchmarkRecording() ? "Recording. Stop when you are back where it should end. Then save the game there or near the start."
			: s_points >= 2 ? "A route of " + std::to_string(s_points) + " points is kept. Start records a new one in its place."
			: "Start, then walk the route the benchmark should take: a minute or two through a town is plenty.",
			[this](int) {
				if (atTitle)
					return;
				const bool starting = !benchmarkRecording();
				benchmarkRecordToggle(*this);
				s_read = 0;
				if (starting)
					closeScreen();
			} });
		options.push_back({ "Pack logs", "Pack", !s_packNote.empty() ? s_packNote
			: "Puts every log and note not sent yet (" + std::to_string(s_waiting) + " now) into one file to send: "
			  "ux0:data/vitawind/vitawind-logs.zip.",
			[](int) {
				const PackResult r = logPack();
				s_packNote = r.ok ? "Done: vitawind-logs.zip in ux0:data/vitawind/, " + std::to_string(r.files) + (r.files == 1 ? " file, " : " files, ") +
					std::to_string((unsigned)(r.bytes / 1024)) + " KB. Send that file." : "Not packed: " + r.why;
				s_read = 0;
			} });
		int count = 0;
		const TestSwitch* list = testSwitchList(&count);
		for (int k = 0; k < count; k++)
		{
			const TestSwitch& t = list[k];
			if (!t.comparison)
				continue;
			const bool now = testSwitch(t.name), next = testSwitchNextLaunch(t.name);
			options.push_back({ t.label, now && next ? "Now and next" : next ? "Next launch" : now ? "On now" : "Off",
				std::string(t.what) + (next ? " On at the next start only, then off by itself." : now ? " On for this launch."
				: " A for the next start only."),
				[name = t.name, next](int) { testSwitchSetNextLaunch(name, !next); } });
		}
	}
	else
	{
		snprintf(buf, sizeof(buf), "%.2fx", g_lookSpeed / 100.0f);
		number("Look speed", buf, "How fast the right stick turns the view.", g_lookSpeed, kLookMinPct, kLookMaxPct, kLookStepPct);
		number("Stick dead zone", std::to_string(g_stickZonePct) + "%", "Raise it if the view or your character drifts with the sticks at rest.",
			g_stickZonePct, kStickZoneMinPct, kStickZoneMaxPct, kStickZoneStepPct);
		number("Gyro aim", g_gyroAim > 0 ? std::to_string(g_gyroAim) + "%" : "Off", g_gyroAim > 0 ? "Turn the Vita to aim. Lay it down and press Triangle if the view drifts."
			: "Aim by turning the Vita, along with the right stick.", g_gyroAim, 0, 300, 25);
		flag("Invert look", g_invertY, g_invertY ? "Pushing up looks down." : "Pushing up looks up.");
		// The rear pad's area that counts (as Borderlands 2's "Scale back touch X / Y"): the picture beside the note shows it
		rearFirst = (int)options.size();
		number("Rear pad width", g_rearTouchX > 0 ? std::to_string(g_rearTouchX) + "%" : "Off",
			"How wide the part of the rear pad that presses its buttons is, from the middle. Lower it if holding the Vita presses them.",
			g_rearTouchX, kRearTouchMinPct, kRearTouchMaxPct, kRearTouchStepPct);
		number("Rear pad height", g_rearTouchY > 0 ? std::to_string(g_rearTouchY) + "%" : "Off",
			"How tall the part of the rear pad that presses its buttons is, from the middle. Lower it if holding the Vita presses them.",
			g_rearTouchY, kRearTouchMinPct, kRearTouchMaxPct, kRearTouchStepPct);
	}
	const int n = (int)options.size();
	focus = std::max(0, std::min(focus, n - 1));
	if (in.down & KEY_DOWN)
		focus = (focus + 1) % n;
	if (in.down & KEY_UP)
		focus = (focus + n - 1) % n;
	const float x = 130, w0 = B::kW - 2 * x, rh = n > 6 ? 42 : 52, y = B::kTop + (n > 6 ? 2 : 14);
	// More than fit above the note (Options with the autosaves): a window of them that follows the one chosen
	static int s_first = 0;
	const int fit = std::max(1, (int)((B::kFoot - y - 2 * uiLineHeight(0.68f) - 12) / rh));
	const int shown = std::min(n, fit);
	if (n <= fit)
		s_first = 0;
	s_first = std::max(0, std::min(s_first, n - shown));
	if (focus < s_first)
		s_first = focus;
	if (focus >= s_first + shown)
		s_first = focus - shown + 1;
	if (n > fit)
		B::scrollbar(x + w0 + 6, y, shown * rh - 6, s_first * rh, n * rh);
	for (int i = s_first; i < s_first + shown; i++)
	{
		Option& o = options[i];
		const float ry = y + (i - s_first) * rh;
		const bool on = i == focus;
		// (the name ends before the left arrow; a value fits between the arrows: UI_QUALITY.md)
		if (B::choice(x, ry, w0, rh - 6, B::fitted(o.name, 1.0f, w0 - 170 - 126 - 34), "", on))
			focus = i;
		const float vx = x + w0 - 170;
		int d = 0;
		if (on && (in.down & (KEY_RIGHT | KEY_A)) && (o.frac < 0.0f || (in.down & KEY_RIGHT)))
			d = 1;
		if (on && (in.down & KEY_LEFT))
			d = -1;
		// the arrows either side of it
		const u32 ac = on ? B::kGold : B::fade(B::kAsh, 0.5f);
		const float my = ry + rh / 2 - 3;
		C2D_DrawTriangle(vx - 106, my, ac, vx - 94, my - 8, ac, vx - 94, my + 8, ac, 0.5f);
		C2D_DrawTriangle(vx + 106, my, ac, vx + 94, my + 8, ac, vx + 94, my - 8, ac, 0.5f);
		if (uiHit(vx - 126, ry, 56, rh - 6))
			d = -1, focus = i;
		if (uiHit(vx + 70, ry, 56, rh - 6))
			d = 1, focus = i;
		B::text(vx, my - uiLineHeight(0.8f) / 2 - (o.frac >= 0.0f ? 4 : 0), 0.8f, on ? B::kBone : B::kGold, B::fitted(o.value, 0.8f, 166), 0);
		if (o.frac >= 0.0f)
		{
			uiRect(vx - 80, ry + rh - 15, 160, 4, B::fade(B::kAsh, 0.28f));
			uiRect(vx - 80, ry + rh - 15, 160 * o.frac, 4, on ? B::kGold : B::kBronze);
			if (in.touching && in.touchY >= ry && in.touchY < ry + rh - 6 && in.touchX >= vx - 80 && in.touchX <= vx + 80)
			{
				focus = i;
				o.set((in.touchX - (vx - 80)) / 160.0f);
				changed = true;
			}
		}
		if (d)
		{
			o.step(d);
			changed = true;
			playSound(-1, "Menu Click");
		}
	}
	const float ny = y + shown * rh + (n > 6 ? 8 : 18);
	const bool rearShown = rearFirst >= 0 && (focus == rearFirst || focus == rearFirst + 1);
	if (rearShown)
	{
		// the rear pad as seen from the front (its 1920 x 781 shape), the part that counts lit, the line between ZL and ZR,
		// and the fingers on it now: gold where they press, grey where they don't
		const float pw = 130, ph = 53, px = x + w0 - pw - 10, py = ny - 4;
		uiRect(px, py, pw, ph, B::fade(B::kNight, 0.8f));
		const float aw = pw * g_rearTouchX / 100.0f, ah = ph * g_rearTouchY / 100.0f;
		if (aw > 0 && ah > 0)
			uiRect(px + (pw - aw) / 2, py + (ph - ah) / 2, aw, ah, B::fade(B::kBronze, 0.55f));
		const u32 edge = B::fade(B::kAsh, 0.7f);
		uiRect(px, py, pw, 1, edge), uiRect(px, py + ph - 1, pw, 1, edge), uiRect(px, py, 1, ph, edge), uiRect(px + pw - 1, py, 1, ph, edge);
		uiRect(px + pw / 2, py + 3, 1, ph - 6, edge);
		B::text(px + pw * 0.25f, py + ph / 2 - uiLineHeight(0.5f) / 2, 0.5f, B::kAsh, "L", 0);
		B::text(px + pw * 0.75f, py + ph / 2 - uiLineHeight(0.5f) / 2, 0.5f, B::kAsh, "R", 0);
		float fx[4], fy[4];
		const int fingers = padRearTouches(fx, fy, 4);
		for (int k = 0; k < fingers; k++)
			uiRect(px + fx[k] * pw - 3, py + fy[k] * ph - 3, 6, 6, padRearCounts(fx[k], fy[k]) ? B::kGold : B::kAsh);
	}
	for (size_t i = 0; i < 2; i++)
	{
		std::vector<std::string> lines = uiWrap(options[focus].note, w0 - 40 - (rearShown ? 150 : 0), 0.68f);
		if (i < lines.size())
			B::text(x + 20, ny + i * uiLineHeight(0.68f), 0.68f, B::kAsh, lines[i]);
	}
	if (screen == SCR_DISPLAY && focus == n - 1)
		for (int i = 0; i < 16; i++)
		{
			// dark to light, as the brightness now shows it
			const int c = (int)(powf(i / 15.0f, 1.0f / gammaValue()) * 255.0f + 0.5f);
			uiRect(x + 20 + i * (w0 - 40) / 16, ny + 28, (w0 - 40) / 16 + 1, 18, C2D_Color32(c, c, c, 255));
		}
	B::hints({ { B::SQUARE, screen == SCR_TESTING ? "All off" : "Defaults" }, { B::TRIANGLE, screen == SCR_OPTIONS && !atTitle ? "Console" : screen == SCR_LOOK && g_gyroAim > 0 ? "Calibrate" : "" }, { B::CIRCLE, w.game.gmst("sclose", "Close") } });
	if (in.down & KEY_Y)
	{
		if (screen == SCR_OPTIONS)
			difficulty = 0, combatMode = COMBAT_VANILLA, hitIndicators = bestAttack = false, autosaveDoor = 5, autosaveTravel = autosaveRest = true, g_subtitles = true, g_textSizePct = kTextSizeDefaultPct, g_picture.hud = PictureDials().hud, g_picture.minimap = true, g_picture.stats = 0;
		else if (screen == SCR_AUDIO)
			effectsVolume = musicVolume = 100;
		else if (screen == SCR_TESTING)
		{
			int count = 0;
			const TestSwitch* list = testSwitchList(&count);
			for (int k = 0; k < count; k++)
				if (list[k].comparison)
					testSwitchSetNextLaunch(list[k].name, false);
		}
		else if (screen == SCR_DISPLAY)
		{
			const PictureDials was = g_picture;
			g_gammaPct = 100;
			g_picture = PictureDials();
			g_picture.hud = was.hud, g_picture.minimap = was.minimap, g_picture.stats = was.stats;      // (the Game page's)
		}
		else
			g_lookSpeed = kLookDefaultPct, g_stickZonePct = kStickZoneDefaultPct, g_invertY = false, g_gyroAim = 0,
			g_rearTouchX = g_rearTouchY = kRearTouchDefaultPct;
		changed = true;
	}
	if (changed)
	{
		audioSetScales(effectsVolume / 100.0f, musicVolume / 100.0f);
		if (screen == SCR_DISPLAY)
		{
			pictureApply();
			viewScale = viewDrawn = g_profile.viewScaleMax;
		}
		saveSettings();
	}
	if (screen == SCR_LOOK && g_gyroAim > 0 && (in.down & KEY_X))
		g_gyroCalibrate = true;
	else if (screen == SCR_OPTIONS && !atTitle && (in.down & KEY_X))
	{
		if (target >= 0)
			console.selected = target;
		closeScreen();
		consoleBack = 0.0f;
		openScreen(SCR_CONSOLE);
	}
	else if (in.down & KEY_B)
		closeScreen();
}

// What each button does, tapped and held: a layout to start from, then any of them changed. focus: 0 the layout, then the
// buttons' rows; list2.selected: the column (0 tapped, 1 held)
void Session::drawWideButtons(const UiInput& kept)
{
	const UiInput& in = uiIn();
	const int n = PAD_COUNT + 1;
	int& column = bindingColumn;
	if (in.down & KEY_DOWN)
		focus = (focus + 1) % n;
	if (in.down & KEY_UP)
		focus = (focus + n - 1) % n;
	const int preset = presetInUse();
	int usePresetNow = -1;
	const float x = 90, w0 = B::kW - 2 * x;
	{
		const bool on = focus == 0;
		if (B::choice(x, B::kTop, w0, 46, "Layout", "", on))
			focus = 0;
		const float vx = x + w0 - 170, my = B::kTop + 23;
		const u32 ac = on ? B::kGold : B::fade(B::kAsh, 0.5f);
		C2D_DrawTriangle(vx - 106, my, ac, vx - 94, my - 8, ac, vx - 94, my + 8, ac, 0.5f);
		C2D_DrawTriangle(vx + 106, my, ac, vx + 94, my + 8, ac, vx + 94, my - 8, ac, 0.5f);
		B::text(vx, my - uiLineHeight(0.8f) / 2, 0.8f, on ? B::kBone : B::kGold, presetName(preset), 0);
		const int d = (on && (in.down & (KEY_RIGHT | KEY_A))) || uiHit(vx + 60, B::kTop, 70, 46) ? 1
			: (on && (in.down & KEY_LEFT)) || uiHit(vx - 130, B::kTop, 70, 46) ? -1 : 0;
		// (through the layouts and the player's own, which stays kept: going past it loses nothing)
		if (d)
			usePresetNow = preset < 0 ? 0 : (preset + d + layoutCount()) % layoutCount();
	}
	// the buttons in a window of rows that follows the one chosen
	const float top = B::kTop + 76, rh = 37, h = B::kFoot - top;
	const int fits = (int)(h / rh);
	bindingTop = std::max(0, std::min(bindingTop, PAD_COUNT - fits));
	if (focus > 0)
		bindingTop = std::max(focus - fits, std::min(bindingTop, focus - 1));
	const float cx[2] = { x + 260, x + 520 };
	B::text(cx[0] + 12, top - 24, 0.6f, B::kAsh, "Tap");
	B::text(cx[1] + 12, top - 24, 0.6f, B::kAsh, "Hold");
	if (focus > 0 && (in.down & (KEY_LEFT | KEY_RIGHT)))
		column = 1 - column;
	for (int r = 0; r < fits && bindingTop + r < PAD_COUNT; r++)
	{
		const int b = bindingTop + r;
		const bool on = focus == b + 1;
		const float ry = top + r * rh;
		if (on)
			uiRect(x, ry, w0, rh - 3, B::fade(B::kBronze, 0.22f));
		float tx = x + 14;
		if (b <= PAD_TRIANGLE)
		{
			static const B::Button kGlyph[4] = { B::CROSS, B::CIRCLE, B::SQUARE, B::TRIANGLE };
			B::button(kGlyph[b], tx + 11, ry + rh / 2 - 2, 11);
			tx += 34;
		}
		B::text(tx, ry + rh / 2 - 2 - uiLineHeight(0.7f) / 2, 0.7f, on ? B::kBone : B::kGold, padButtonName(b));
		for (int c = 0; c < 2; c++)
		{
			// (attacking and jumping need the button whole; activate's, held, takes an item to place)
			const bool reserved = c == 1 && actHoldReserved(g_bindings[b].tap);
			const bool fixed = (c == 1 && actWantsHold(g_bindings[b].tap)) || reserved;
			const int act = c ? g_bindings[b].hold : g_bindings[b].tap;
			const bool here = on && column == c;
			uiRect(cx[c], ry + 1, 250, rh - 5, here ? B::fade(B::kBronze, 0.75f) : B::fade(B::kNight, 0.55f));
			B::text(cx[c] + 12, ry + rh / 2 - 2 - uiLineHeight(0.66f) / 2, 0.66f, fixed || act == ACT_NONE ? B::fade(B::kAsh, 0.6f) : here ? B::kBone : B::kGold,
				reserved ? "Take and place" : fixed ? "-" : act == ACT_NONE ? "Nothing" : actName(act));
			if (uiHit(cx[c], ry, 250, rh - 2))
			{
				focus = b + 1;
				column = c;
				if (!fixed)
					bindingPick = b * 2 + c;
			}
		}
		if (on && (in.down & KEY_A) && !(column == 1 && (actWantsHold(g_bindings[b].tap) || actHoldReserved(g_bindings[b].tap))))
			bindingPick = b * 2 + column;
	}
	B::scrollbar(x + w0 + 6, top, fits * rh, bindingTop * rh, PAD_COUNT * rh);
	// (a layout without these can't be played)
	const char* missing = buttonFor(ACT_ACTIVATE) == PAD_COUNT ? "No button activates things" : buttonFor(ACT_MENU) == PAD_COUNT ? "No button opens the menus"
		: buttonFor(ACT_ATTACK) == PAD_COUNT ? "No button attacks" : nullptr;
	B::hints({ { B::CROSS, focus ? "Change" : "Next layout" }, { B::CIRCLE, w.game.gmst("sclose", "Close") } }, missing ? missing : focus ? "Start is always the game menu" : presetNote(preset));
	if (usePresetNow >= 0)
	{
		usePreset(usePresetNow);
		saveSettings();
		playSound(-1, "Menu Click");
	}
	if (bindingPick < 0)
	{
		if (in.down & KEY_B)
			closeScreen();
		else if (in.down & KEY_A)
			uiBlock();
		return;
	}
	// ---- what it should do
	const int b = bindingPick / 2, c = bindingPick % 2;
	u8& act = c ? g_bindings[b].hold : g_bindings[b].tap;
	if (bindingOpened != bindingPick)
	{
		bindingOpened = bindingPick;
		bindingList = UiList();
		bindingList.selected = act;
		uiBlock();
	}
	else
		uiRestore(kept);
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.66f));
	const float lx = B::kW / 2 - 220, lw = 440;
	uiRect(lx, 40, lw, B::kH - 100, B::kNight);
	uiFrame(lx, 40, lw, B::kH - 100, "menu_thin_border", col::border);
	B::text(B::kW / 2, 52, 0.86f, B::kBone, std::string(padButtonName(b)) + (c ? ", held" : ", tapped"), 0);
	std::vector<B::Row> rows;
	std::vector<int> acts;
	for (int a = 0; a < ACT_COUNT; a++)
	{
		if (c == 1 && actWantsHold(a))
			continue;
		bool held;
		const int on = a == ACT_NONE ? PAD_COUNT : buttonFor(a, &held);
		rows.push_back({ actName(a), on == PAD_COUNT ? "" : std::string(held ? "hold " : "") + padButtonName(on), -1, a == act });
		acts.push_back(a);
	}
	const int pick = B::rows(bindingList, lx + 10, 90, lw - 24, B::kH - 160, 40, rows, true);
	B::hints({ { B::CROSS, "Choose" }, { B::CIRCLE, w.game.gmst("sback", "Back") } });
	if (pick >= 0)
	{
		act = (u8)acts[pick];
		if (c == 0 && (actWantsHold(act) || actHoldReserved(act)))
			g_bindings[b].hold = ACT_NONE;
		if (presetInUse() < 0 || presetInUse() == LAYOUT_CUSTOM)     // (a change: the player's own now, kept)
			keepCustomLayout();
		saveSettings();
		playSound(-1, "Menu Click");
	}
	if (pick >= 0 || (uiIn().down & KEY_B))
		bindingPick = bindingOpened = -1;
}

// ---- a message, or a question the game asks

void Session::drawWideMessage()
{
	MessageState& m = messages.front();
	const UiInput& in = uiIn();
	const int n = (int)m.buttons.size();
	if (m.text != messageShown)
	{
		messageShown = m.text;
		messageScroll = UiScroll();
	}
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.45f));
	UiTextSize reading(uiReadingSize());          // (the words; the buttons below at their own size)
	const float bw = 620, scale = 0.80f, lh = uiLineHeight(scale), rh = 42;
	std::vector<std::string> lines = uiWrap(m.text, bw - 60, scale);
	const float most = B::kH - 110 - n * rh, th = std::min(most, lines.size() * lh), h = th + n * rh + 52;
	const float x = (B::kW - bw) / 2, y = (B::kH - h) / 2;
	uiRect(x, y, bw, h, B::fade(B::kNight, 0.96f));
	uiFrame(x, y, bw, h, "menu_thin_border", col::border);
	if (in.touching && in.touchY > y && in.touchY < y + 20 + th)
		messageScroll.scroll -= in.dragDY;
	messageScroll.scroll = std::clamp(messageScroll.scroll + uiStickScroll() * 2.0f, 0.0f, std::max(0.0f, lines.size() * lh - th));
	C2D_Clip(x, y + 20, bw, th);
	for (size_t i = 0; i < lines.size(); i++)
		B::text(x + 30, y + 20 + i * lh - messageScroll.scroll, scale, B::kBone, lines[i]);
	C2D_ClipOff();
	uiSetTextMult(reading.was);
	B::scrollbar(x + bw - 16, y + 20, th, messageScroll.scroll, lines.size() * lh);
	messageTop = (int)(messageScroll.scroll / lh);
	messageLeft = std::max(0, (int)lines.size() - messageTop - (int)(th / lh));
	if (n > 0)
	{
		if (in.down & (KEY_DOWN | KEY_RIGHT))
			focus = (focus + 1) % n;
		if (in.down & (KEY_UP | KEY_LEFT))
			focus = (focus + n - 1) % n;
		focus = std::min(focus, n - 1);
	}
	int hit = -1;
	for (int i = 0; i < n; i++)
		if (B::choice(x + 20, y + 34 + th + i * rh, bw - 40, rh - 4, m.buttons[i], "", i == focus) || (i == focus && (in.down & KEY_A)))
			hit = i;
	if (hit < 0)
		return;
	playSound(-1, "Menu Click");
	if (m.fromScript)
		buttonPressed = hit;
	messages.erase(messages.begin());
	focus = 0;
	uiConsume(~0u);
}

// ---- what something holds, beside what one carries

void Session::drawWideContainer()
{
	Ref& c = w.refs[containerRef];
	const UiInput kept = uiIn();
	if (companionSharing && companionWarning)
		uiBlock();
	const UiInput& in = uiIn();
	const bool canPut = !pickpocketing;
	std::string load;
	if (c.recType == REC_CONT && c.obj && c.obj->capacity > 0.0f)
	{
		float weight = 0.0f;
		for (auto& e : c.contents)
			if (const Object* eo = w.game.object(e.second))
				weight += eo->weight * stockCount(e.first);
		load = std::to_string((int)weight) + " / " + std::to_string((int)c.obj->capacity);
	}
	float* profit = companionSharing ? companionProfitOf(containerRef) : nullptr;
	if (profit)
		load = w.game.gmst("sprofitvalue", "Profit:") + " " + std::to_string((int)*profit);
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.72f));
	std::vector<int> theirs, mine;
	std::vector<UiGridItem> cells[2];
	for (size_t i = 0; i < c.contents.size(); i++)
		theirs.push_back((int)i);
	sortListed(w.game, theirs, [&](int i) { return ItemListed{ w.game.object(c.contents[i].second), false, c.contents[i].condition, c.contents[i].charge }; });
	for (int i : theirs)
		cells[0].push_back(gridItem(w.game.object(c.contents[i].second), c.contents[i].second, stockCount(c.contents[i].first), false));
	for (size_t i = 0; i < w.inventory.size(); i++)
		mine.push_back((int)i);
	sortListed(w.game, mine, [&](int i) { return ItemListed{ w.game.object(w.inventory[i].id), w.inventory[i].equipped, w.inventory[i].condition, w.inventory[i].charge }; });
	for (int i : mine)
		cells[1].push_back(gridItem(w.game.object(w.inventory[i].id), w.inventory[i].id, w.inventory[i].count, w.inventory[i].equipped));
	// L and R, or the D-pad past the edge between them, go from one side to the other
	const int cols = 4;
	const float cell = 70, gw = cols * cell, gy = 76, gh = 280, xs[2] = { 24, B::kW - 24 - gw - 8 };
	UiGrid& other = containerGrid[containerPutting ? 0 : 1];
	const int now = containerPutting ? 1 : 0;
	if (canPut && ((in.down & (KEY_L | KEY_R)) || (!now && (in.down & KEY_RIGHT) && (grid.selected % cols == cols - 1 || grid.selected + 1 >= (int)cells[0].size()))
		|| (now && (in.down & KEY_LEFT) && grid.selected % cols == 0)))
	{
		containerGrid[now] = grid;
		grid = other;
		containerPutting = !containerPutting;
		uiConsume(KEY_L | KEY_R | KEY_LEFT | KEY_RIGHT);
		playSound(-1, "Menu Click");
	}
	const std::string titles[2] = { c.obj ? c.obj->name.str() : c.actor >= 0 ? w.game.actors[c.actor].name.str() : c.id.str(), w.game.gmst("sinventory", "Inventory") };
	int picked = -1, side = containerPutting ? 1 : 0;
	for (int s = 0; s < (canPut ? 2 : 1); s++)
	{
		const bool on = s == side;
		B::text(xs[s], 30, 0.92f, on ? B::kBone : B::kAsh, titles[s]);
		uiRect(xs[s], 62, gw, on ? 2 : 1, on ? B::kGold : B::fade(B::kBronze, 0.6f));
		UiGrid& g = on ? grid : containerGrid[s];
		const int was = g.selected;
		const int pick = B::grid(g, xs[s], gy, gw, gh, cell, cells[s], on);
		if (cells[s].empty())
			B::text(xs[s] + gw / 2, gy + 90, 0.76f, B::kAsh, s ? "Nothing" : "Empty", 0);
		if (on)
			picked = pick;
		else if (pick >= 0 || g.selected != was)
		{
			// (touched on the other side: that side it is now)
			containerGrid[side] = grid;
			grid = g;
			containerPutting = s == 1;
			picked = -1;
			side = s;
			break;
		}
	}
	if (!load.empty())
		B::text(xs[0] + gw, 36, 0.62f, B::kAsh, load, 1);
	// ---- the one chosen, between them
	const Object* shown = nullptr;
	InventoryItem state = { "", 0, false };
	if (side == 1 && grid.selected >= 0 && grid.selected < (int)mine.size())
	{
		state = w.inventory[mine[grid.selected]];
		shown = w.game.object(state.id);
	}
	else if (side == 0 && grid.selected >= 0 && grid.selected < (int)theirs.size())
	{
		const ContentItem& e = c.contents[theirs[grid.selected]];
		state = { lower(e.second), stockCount(e.first), false, e.condition, e.soul, e.charge };
		shown = w.game.object(e.second);
	}
	itemTip(shown, &state);
	drawTipCard(xs[0] + gw + 24, gy, canPut ? xs[1] - xs[0] - gw - 48 : 580, 412, shown ? shown->iconIx : -1);
	const bool corpse = (c.recType == REC_NPC_ || c.recType == REC_CREA) && c.dead;
	B::hints({ { B::CROSS, shown ? (side ? "Put in" : w.game.gmst("stake", "Take")) : "" }, { B::TRIANGLE, c.contents.empty() ? "" : w.game.gmst("stakeall", "Take All") },
		{ B::SQUARE, corpse ? w.game.gmst("sdisposeofcorpse", "Dispose of Corpse") : "" }, { B::CIRCLE, w.game.gmst("sclose", "Close") } },
		std::to_string((int)ceilf(w.encumbrance() - 0.001f)) + " / " + std::to_string((int)(w.game.gmstf("fencumbrancestrmult", 5.0f) * w.stats.attributes[ATTR_STRENGTH])));
	if (companionSharing && companionWarning)
	{
		uiRestore(kept);
		const int answer = wideConfirm(w.game.gmst("scompanionwarningmessage", "Your mercenary is poorer now than when he contracted with you.  Your mercenary will "
			"quit if you do not give him gold or goods to bring his Profit to a positive value."), w.game.gmst("scompanionwarningbuttonone", "Let the mercenary quit."), "Go back");
		if (answer == 1)
		{
			companionWarning = companionSharing = false;
			screen = SCR_DIALOGUE;
			closeScreen();
		}
		else if (answer == 0)
			companionWarning = false;
		return;
	}
	if ((in.down & KEY_Y) && corpse)
	{
		if (c.obj && !c.obj->script.empty())
			notify(w.game.gmst("sdisposecorpsefail", "You can not remove this corpse"));
		else
		{
			w.setEnabled(containerRef, false);
			closeScreen();
		}
		return;
	}
	if (picked >= 0 && side == 1 && picked < (int)mine.size())
		containerPut(mine[picked]);
	else if (picked >= 0 && side == 0 && picked < (int)theirs.size())
		containerPick(theirs[picked]);
	else if ((in.down & KEY_X) && !c.contents.empty())
		while (screen == SCR_CONTAINER && containerRef >= 0 && !w.refs[containerRef].contents.empty() && containerPick(0))
			;
	else if (in.down & KEY_B)
	{
		if (companionSharing)
			companionShareClose();
		else
		{
			if (c.recType == REC_CONT && (!c.obj || !c.obj->organic))
				playSound(-1, "chest close");
			closeScreen();
		}
	}
}

// One thing out of it; out of a living pocket a roll each time, harder the more it is worth. False: caught, it is all over
bool Session::containerPick(int i)
{
	Ref& c = w.refs[containerRef];
	if (pickpocketing)
	{
		const Object* o = w.game.object(c.contents[i].second);
		const float value = o ? (float)(o->value * stockCount(c.contents[i].first)) : 0.0f;
		if (pickpocketCaught(10.0f * w.game.gmstf("fpickpocketmod", 0.3f) * value))
		{
			logf("pickpocket: caught taking %s from %s", c.contents[i].second.c_str(), c.id.c_str());
			say(containerRef, "", w.game.gmst("scaughtstealingmessage", "Hey he's stealing my stuff!"));
			crimeSeen(CRIME_PICKPOCKET, 0, containerRef), reportCrime(containerRef, (int)w.game.gmstf("icrimepickpocket", 25));
			pickpocketing = false;
			closeScreen();
			return false;
		}
		w.markStolen(c.contents[i].second, stockCount(c.contents[i].first), c.idLower);
		useSkill(19, 1);
	}
	containerTake(i, !pickpocketing);
	return true;
}
