// Loading screens, the logos and the title screen (mwgui/loadingscreen.hpp)
#include "components/debug/testswitch.hpp"
#include "testdrive/benchmark.hpp"
#include "version.hpp"
#include "platform/sys.hpp"
#include "platform/pad.hpp"
#include <citro2d.h>
#include <citro3d.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <string>
#include <sys/stat.h>
#include <vector>
#include "mwsound/soundmanagerimp.hpp"
#include "platform/linear.hpp"
#include "components/debug/debuglog.hpp"
#include "platform/gamma.hpp"
#include "mwrender/screenshotmanager.hpp"
#include "components/files/zfile.hpp"
#include "mwbase/session.hpp"
#include "mwinput/inputmanagerimp.hpp"
#include "mwgui/savegamedialog.hpp"
#include <algorithm>
#include "mwgui/loadingscreen.hpp"
#include "mwgui/widgets.hpp"
#include "mwgui/brand.hpp"
#include "platform/display.hpp"
#include "components/vfs/manager.hpp"

// Clears the 3D screen's target to an 0xRRGGBBAA colour. The GPU's fill writes the value's low bits as they
// are, so the Old 3DS's 16-bit target (platform/console.hpp rgb565) takes the colour packed as RGB565: an RGBA8 black
// fills it blue.
void clearTop(C3D_RenderTarget* target, u32 rgba)
{
	if (g_profile.rgb565)
		rgba = ((rgba >> 27) & 0x1F) << 11 | ((rgba >> 18) & 0x3F) << 5 | ((rgba >> 11) & 0x1F);
	C3D_RenderTargetClear(target, C3D_CLEAR_ALL, rgba, 0);
}

// Loading screens show one of Morrowind's splash pictures (a new one for each load)
std::vector<ArtRef> g_splashes;
static std::string s_splashFor;
static int s_splash = -1;

// On the Vita's one screen: one of Morrowind's splash pictures whole, and over its foot what is loading, a light running
// along the edge while it does, and the loader's last word
static void drawLoadingWide(const char* text, const char* detail, float seconds)
{
	using namespace Brand;
	const char* savedAt = g_mainAt;
	UiInput none = {};
	uiBeginFrame(none);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	MARK("loading screen: draw");
	linearRetire(true);
	displayLayout(DISPLAY_PLAY);
	C3D_RenderTargetClear(C2D_Canvas(), C3D_CLEAR_ALL, 0x000000FF, 0);
	C2D_SceneBegin(C2D_Canvas());
	if (!g_splashes.empty())
	{
		if (s_splashFor != text)
		{
			s_splashFor = text;
			s_splash = rand() % g_splashes.size();
		}
		const ArtRef& a = g_splashes[s_splash];
		const float h = kW * 240.0f / 400.0f;
		uiArt(a.file, a.w, a.h, 0, (kH - h) / 2, kW, h);
	}
	else
		backdrop(0.0f);
	const float foot = 92, y = kH - foot;
	plate(0, y, kW, foot, 0.78f);
	uiRect(0, y, kW, 2, fade(kBronze, 0.6f));
	// (the light: where it is follows the clock, so a load that has stopped shows by its standing still)
	const float run = fmodf(sysTimeMs() % 2400 / 2400.0f, 1.0f) * (kW + 240) - 240;
	const u32 on = kGold, off = fade(kGold, 0.0f);
	C2D_DrawTriangle(run, y, off, run + 240, y, on, run, y + 2, off, 0.5f);
	C2D_DrawTriangle(run, y + 2, off, run + 240, y, on, run + 240, y + 2, on, 0.5f);
	Brand::text(kMargin, y + 14, 1.0f, kBone, text);
	if (seconds >= 1.0f)
	{
		char buf[32];
		snprintf(buf, sizeof(buf), "%.0f s", seconds);
		Brand::text(kW - kMargin, y + 18, 0.7f, kAsh, buf, 1);
	}
	if (detail)
	{
		std::string line = detail;
		line = line.substr(0, line.find('\n'));
		while (line.size() > 4 && uiTextWidth(line, 0.5f) > kW - 2 * kMargin)
			line = line.substr(0, line.size() - 5) + "...";
		Brand::text(kMargin, y + 56, 0.5f, kAsh, line);
	}
	MARK("loading screen: frame end");
	C3D_FrameEnd(0);
	g_mainAt = savedAt;
}

void drawLoading(C3D_RenderTarget* top, C3D_RenderTarget* bottom, const char* text,
	const char* detail, float seconds)
{
	if (kOneScreen)
		return drawLoadingWide(text, detail, seconds);
	// (marked: the Old 3DS froze on hardware right after New game, before anything the load logs)
	const char* savedAt = g_mainAt;
	UiInput none = {};
	MARK("loading screen: ui");
	uiBeginFrame(none);
	MARK("loading screen: frame begin");
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	MARK("loading screen: draw");
	linearRetire(true);
	C2D_Prepare();
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	clearTop(top, 0x000000FF);
	C2D_SceneBegin(top);
	if (!g_splashes.empty())
	{
		if (s_splashFor != text)
		{
			s_splashFor = text;
			s_splash = rand() % g_splashes.size();
		}
		const ArtRef& a = g_splashes[s_splash];
		if (uiArt(a.file, a.w, a.h, 0, 0, 400, 240))
		{
			uiRect(0, 204, 400, 36, 0xA0000000);
			uiTextCentered(200, 212, 0.5f, col::text, text);
		}
		else
		{
			uiTextCentered(200, 100, 0.8f, col::header, "Morrowind");
			uiTextCentered(200, 132, 0.5f, col::textDim, text);
		}
	}
	else
	{
		uiTextCentered(200, 100, 0.8f, col::header, "Morrowind");
		uiTextCentered(200, 132, 0.5f, col::textDim, text);
	}
	uiClearBottom(bottom, C2D_Color32(10, 8, 6, 255));
	C2D_SceneBegin(bottom);
	uiTextCentered(160, 40, 0.5f, col::textDim, "Vita-Wind");
	// What the loader is doing (its last log line), so a hang shows where it stopped
	if (seconds >= 0.0f)
	{
		char buf[32];
		snprintf(buf, sizeof(buf), "%.0f s", seconds);
		uiTextCentered(160, 80, 0.45f, col::textDim, buf);
	}
	if (detail)
	{
		float y = 110;
		for (auto& line : uiWrap(detail, 300, 0.42f))
		{
			uiText(10, y, 0.42f, col::text, line);
			y += uiLineHeight(0.42f);
			if (y > 220)
				break;
		}
	}
	MARK("loading screen: frame end");
	C3D_FrameEnd(0);
	g_mainAt = savedAt;
}

// While a load runs, each log line the main thread writes redraws the loading screen with it
// (a few times a second at most)
static struct
{
	C3D_RenderTarget *top, *bottom;
	std::string title;
	u64 start, drawn;
	uintptr_t mainThread;
	std::string last;
} s_progress;

static void loadingProgress(const char* line)
{
	if (sysThreadSelf() != s_progress.mainThread)
		return;
	s_progress.last = line;
	u64 now = sysTimeMs();
	if (now - s_progress.drawn < 150)
		return;
	s_progress.drawn = now;
	drawLoading(s_progress.top, s_progress.bottom, s_progress.title.c_str(), line, (now - s_progress.start) / 1000.0f);
}

// The game's own font and frames for the logos and the title screen: game.json's "ui" alone, before the game loads
// (it is loaded again with the rest). Without it they write in the 3DS's system font
void loadStartupTheme(const char* dataDir)
{
	UiThemeDef t;
	if (gameLoadUiTheme((std::string(dataDir) + "/game.json").c_str(), t))
		uiLoadTheme(dataDir, t);
}

// The title music (OpenMW's titleMusic): Data Files' own, else the converter's fixed name; started once, for the
// Morrowind logo and the title screen after it (game.json isn't read yet)
static bool s_titleMusicOn = false;
void startTitleMusic(const char* dataDir)
{
	struct stat st;
	if (s_titleMusicOn)
		return;
	static const char* kTitle = "Music/Special/morrowind title.mp3";
	if (Vfs::exists(kTitle))
	{
		logf("title music: playing");
		audioMusicPlay({ kTitle }, 0.3f, false);
		s_titleMusicOn = true;
		return;
	}
	if (stat((std::string(dataDir) + "/music/music_special_morrowind_title.snd").c_str(), &st) != 0)
	{
		logf("title music: not in %s/music", dataDir);
		return;
	}
	logf("title music: playing");
	audioMusicPlay({ "music_special_morrowind_title.snd" }, 0.3f, false);   // (once: OpenMW streams it once, then the menu is quiet)
	s_titleMusicOn = true;
}

// The Morrowind logo's last frame, kept for the title screen to dissolve from: the two pictures are drawn differently
// (the movie's emblem is larger), so a cut between them looked like a zoom out even with the lettering matched
struct StartupFrame { C3D_Tex tex; u32 w = 0, h = 0; float zoom = 1.0f; bool ok = false; };
static StartupFrame s_lastFrame;
static const int kTitleDissolveFrames = 40;     // (2/3 s at the screen's 60 Hz)

// A movie at startup, before any game is loaded (Session::playMovie needs one): the converter's .mwv (u32 frames,
// fps x 100, width, height; then each frame's size and its .t3x) on the top screen, its sound (music/movie_<name>.snd)
// on the music channel when it has one, zoomed `zoom` times about the middle. A, B, START or a tap skips it. OpenMW's startup: the company logo
// (Movies_Company_Logo), then the main menu's title music with the Morrowind logo over it (Movies_Morrowind_Logo)
void startupMovie(C3D_RenderTarget* top, C3D_RenderTarget* bottom, const char* dataDir, const char* name,
	float zoom, bool keepLast)
{
	FILE* f = fopen((std::string(dataDir) + "/movies/" + name + ".mwv").c_str(), "rb");
	if (!f)
		return;
	char magic[4];
	u32 hdr[4];
	if (fread(magic, 4, 1, f) != 1 || memcmp(magic, "MWV1", 4) != 0 || fread(hdr, 4, 4, f) != 4 || !hdr[2] || !hdr[3])
	{
		fclose(f);
		return;
	}
	u32 frames = hdr[0], fps100 = hdr[1] ? hdr[1] : 1000, mw = hdr[2], mh = hdr[3];
	struct stat st;
	std::string snd = std::string("movie_") + name + ".snd";
	if (stat((std::string(dataDir) + "/music/" + snd).c_str(), &st) == 0)
	{
		audioMusicPlay({ snd }, 0.8f);
		s_titleMusicOn = false;              // (the music channel is the movie's now)
	}
	logf("startup movie: %s, %u frames", name, (unsigned)frames);
	C3D_Tex tex;
	bool texOk = false;
	int shown = -1;
	u64 start = sysTimeMs();
	u32 loops = 0;
	(void)start;
	(void)loops;
	for (;;)
	{
		padScan();
		if (padDown() & (KEY_A | KEY_B | KEY_START | KEY_TOUCH))
			break;
#ifdef __vita__
		int want = (int)((sysTimeMs() - start) * fps100 / 100000);
#else
		int want = (int)(loops++ * fps100 / 3000);       // (the PC build: a fixed 1/30 s a frame, as its recordings step)
#endif
		if (want >= (int)frames)
			break;
		bool ended = false;
		while (shown < want)
		{
			u32 size = 0;
			if (fread(&size, 4, 1, f) != 1 || size > (1 << 20))
			{
				ended = true;
				break;
			}
			shown++;
			if (shown < want)
			{
				fseek(f, size, SEEK_CUR);
				continue;
			}
			std::vector<u8> buf(size);
			if (fread(buf.data(), 1, size, f) != size)
			{
				ended = true;
				break;
			}
			LinearGuard guard;
			if (texOk)
				deferredTexDelete(&tex);
			Tex3DS_Texture t = Tex3DS_TextureImport(buf.data(), size, &tex, nullptr, false);
			texOk = t != nullptr;
			if (t)
			{
				Tex3DS_TextureFree(t);
				C3D_TexSetFilter(&tex, GPU_LINEAR, GPU_LINEAR);
			}
		}
		if (ended)
			break;
		audioUpdate();
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		linearRetire(true);
		C2D_Prepare();
		C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
		clearTop(top, 0x000000FF);
		C2D_SceneBegin(top);
		if (texOk)
		{
			Tex3DS_SubTexture sub = { (u16)mw, (u16)mh, 0.0f, 1.0f, (float)mw / tex.width, 1.0f - (float)mh / tex.height };
			C2D_Image img = { &tex, &sub };
			// The whole width, cut at the top and bottom (the logos are 4:3): fitted to the height they stood 320 wide in
			// black bars, and the title screen's picture after the Morrowind logo filled all 400 of a sudden
			float k = fmaxf(400.0f / mw, 240.0f / mh) * zoom;
			C2D_DrawImageAt(img, (400.0f - mw * k) / 2.0f, (240.0f - mh * k) / 2.0f, 0.5f, nullptr, k, k);
		}
		uiClearBottom(bottom, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(bottom);
		uiTextCentered(160, 110, 0.45f, col::textDim, kOneScreen ? "Cross: skip" : "A: skip");
		C3D_FrameEnd(0);
	}
	fclose(f);
	if (texOk && keepLast)
	{
		s_lastFrame.tex = tex;
		s_lastFrame.w = mw;
		s_lastFrame.h = mh;
		s_lastFrame.zoom = zoom;
		s_lastFrame.ok = true;
	}
	else if (texOk)
	{
		LinearGuard guard;
		deferredTexDelete(&tex);
	}
	// (a skipped movie's sound gives way to the title music, which takes the music channel next)
}

// Title screen: new game or any save. Returns the save path, "" for a new game, "quit" on START. notice: shown under
// the title (a save that wouldn't read). showFrames > 0: shown that many frames whatever the saves, then "" (VITAWIND_INTRO)
std::function<bool(bool first)> g_titleOptions;

static std::string titleScreenWide(const char* dataDir, const char* notice)
{
	using namespace Brand;
	std::vector<SaveInfo> saves = savesList(dataDir);
	uiArtDir(dataDir);
	startTitleMusic(dataDir);
	displayLayout(DISPLAY_PLAY);              // (touches in the canvas's pixels)
	// The newest save that is the player's own: what Continue goes on with
	int newest = -1;
	enum { CONTINUE, NEW_GAME, LOAD, OPTIONS, QUIT };
	std::vector<int> items;
	// (again after a save is deleted: Continue and Load game as the saves left have them)
	auto relist = [&]() {
		newest = -1;
		for (size_t i = 0; i < saves.size(); i++)
			if (!saves[i].bundled && (newest < 0 || (saves[i].order != saves[newest].order ? saves[i].order > saves[newest].order
				: saves[i].time > saves[newest].time)))
				newest = (int)i;
		items.clear();
		if (newest >= 0)
			items.push_back(CONTINUE);
		items.push_back(NEW_GAME);
		if (!saves.empty())
			items.push_back(LOAD);
		if (g_titleOptions)
			items.push_back(OPTIONS);
		items.push_back(QUIT);
	};
	relist();
	int focus = 0, row = 0;
	bool loading = false, was = false, dragged = false, options = false, optionsFirst = false;
	// (#37) Square on a save in Load game: deleted once Yes is chosen, asked as the game's Saves screen asks
	// (Brand::confirm); nothing under the question hears the keys or touches meanwhile
	bool deleting = false;
	float scroll = 0.0f, shown = 0.0f;
	int lastX = 0, lastY = 0, pressX = 0, pressY = 0;
	u64 lastTick = sysTick();
	for (;;)
	{
		audioUpdate();
		padScan();
		u32 down = padDown();
		const u32 held = padHeld();
		UiInput ui = {};
		const PadTouch tp = padTouch();
		const bool touching = held & KEY_TOUCH;
		if (touching)
		{
			ui.touching = true;
			ui.touchX = tp.px, ui.touchY = tp.py;
			if (!was)
				dragged = false, pressX = tp.px, pressY = tp.py;
			else
			{
				ui.dragDX = tp.px - lastX, ui.dragDY = tp.py - lastY;
				dragged = dragged || abs(tp.px - pressX) + abs(tp.py - pressY) > kTapSlop * 2;
			}
			lastX = tp.px, lastY = tp.py;
		}
		else if (was && !dragged)
			ui.tapped = true, ui.tapX = lastX, ui.tapY = lastY;
		was = touching;
		const u64 tick = sysTick();
		ui.dt = fminf((float)(tick - lastTick) / kSysTickHz, 0.1f);
		lastTick = tick;
		ui.down = down, ui.held = held, ui.repeat = true;
		uiBeginFrame(ui);
		down = uiIn().down;                        // (with a held direction's repeats)
		// (the question has them: the menu and the saves under it neither move nor choose)
		const u32 menuDown = deleting ? 0 : down;

		std::string result = "\x01";
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		linearRetire(true);
		C3D_RenderTargetClear(C2D_Canvas(), C3D_CLEAR_ALL, 0x000000FF, 0);
		C2D_SceneBegin(C2D_Canvas());
		// (Options: the game's own Options screen over the title's picture, until it's closed)
		if (options)
		{
			backdrop(0.55f);
			options = g_titleOptions(optionsFirst);
			optionsFirst = false;
			C3D_FrameEnd(0);
			if (!options && g_benchmarkAsked)
				return kBenchmarkStart;       // (#38: Options > Testing > Run the benchmark)
			continue;
		}
		shown = fminf(1.0f, fmaxf(0.0f, shown + (loading ? ui.dt : -ui.dt) * 6.0f));
		backdrop(0.10f + 0.45f * shown);
		// the menu, a row under the title (five choices narrower, to fit the screen)
		const float mh = 58, mw = fminf(212.0f, (kW - 2 * kMargin) / (float)items.size()), my = 406,
			left = (kW - items.size() * mw) / 2;
		plate(0, my - 12, kW, mh + 24, 0.72f);
		uiRect(0, my - 12, kW, 2, fade(kBronze, 0.6f));
		if (!loading)
		{
			const int n = (int)items.size();
			if (menuDown & (KEY_RIGHT | KEY_DOWN)) focus = (focus + 1) % n;
			if (menuDown & (KEY_LEFT | KEY_UP)) focus = (focus + n - 1) % n;
		}
		int chosen = -1;
		for (size_t i = 0; i < items.size(); i++)
		{
			static const char* const kWords[] = { "Continue", "New game", "Load game", "Options", "Quit" };
			const bool on = (int)i == focus;
			std::string note;
			if (items[i] == CONTINUE)
				note = saves[newest].place.empty() ? saves[newest].title : saves[newest].place;
			if ((choice(left + i * mw, my, mw - 8, mh, kWords[items[i]], note, on) && !deleting)
				|| (on && !loading && (menuDown & KEY_A)))
				chosen = items[i], focus = (int)i;
		}
		// the saves, on the right, once asked for
		if (shown > 0.0f)
		{
			const float px = 200, py = 40 + 20 * (1.0f - shown), pw = kW - 2 * 200, ph = 340, rh = 58;
			plate(px, py, pw, ph, 0.80f * shown);
			uiRect(px, py, pw, 2, fade(kBronze, shown));
			Brand::text(px + 20, py + 12, 0.95f, fade(kBone, shown), "Load game");
			const float ly = py + 58, lh = ph - 70;
			const int n = (int)saves.size();
			if (loading && !deleting)
			{
				if (down & KEY_DOWN) row = (row + 1) % n;
				if (down & KEY_UP) row = (row + n - 1) % n;
				if (down & (KEY_UP | KEY_DOWN))
					scroll = fminf(fmaxf(scroll, row * rh + rh - lh), row * rh);
				if (ui.touching && ui.touchX >= px)
					scroll -= ui.dragDY;
				if ((down & KEY_Y) && row < n && !saves[row].bundled)
					deleting = true;
			}
			scroll = fmaxf(0.0f, fminf(scroll, n * rh - lh));
			C2D_Clip(px, ly, pw, lh);
			for (int i = 0; i < n; i++)
			{
				const float ry = ly + i * rh - scroll;
				if (ry + rh < ly || ry > ly + lh)
					continue;
				const SaveInfo& s = saves[i];
				const bool hit = choice(px + 8, ry, pw - 16, rh - 4, s.name.empty() ? s.title : s.name + (s.place.empty() ? "" : ", " + s.place),
					s.detail, loading && i == row);
				if (loading && !deleting && ((hit && ui.tapY >= ly && ui.tapY < ly + lh) || (i == row && (down & KEY_A) && chosen < 0)))
					result = s.path;
			}
			C2D_ClipOff();
			if (loading && (menuDown & KEY_B))
				loading = false;
		}
		if (chosen == CONTINUE)
			result = saves[newest].path;
		else if (chosen == NEW_GAME)
			result = "";
		else if (chosen == LOAD)
			loading = !loading;
		else if (chosen == OPTIONS)
			options = optionsFirst = true, loading = false;
		else if (chosen == QUIT)
			result = "quit";
		if (notice)
		{
			plate(0, 20, kW, 44, 0.8f);
			Brand::text(kW / 2, 28, 0.74f, C2D_Color32(240, 110, 90, 255), notice, 0);
		}
		float hx = hint(CROSS, kMargin, kH - 34, loading ? "Load" : "Choose");
		if (loading)
			hx = hint(CIRCLE, hx, kH - 34, "Back");
		if (loading && row < (int)saves.size() && !saves[row].bundled)
			hint(SQUARE, hx, kH - 34, "Delete");
		// (#37: the build number in the name's own line, after it: #36 drew it over the name)
		// (#38: "test launch" after it while a comparison switch is on, Options > Testing)
		Brand::text(kW - kMargin, kH - 32, 0.56f, kAsh, std::string(kName) + "  build " + std::to_string(kVitaWindBuild) +
			(testSwitchAny() ? "  test launch" : ""), 1);
		if (deleting)
		{
			const int answer = row < (int)saves.size() ? confirm("Delete " + saves[row].title + "?", "Yes", "No") : 0;
			if (answer == 1 && deleteSaveFiles(saves[row]))
			{
				saves = savesList(dataDir);
				relist();
				row = saves.empty() ? 0 : std::min(row, (int)saves.size() - 1);
				focus = std::min(focus, (int)items.size() - 1);
				if (saves.empty())
					loading = false;
			}
			if (answer >= 0)
				deleting = false;
			result = "\x01";                 // (nothing chosen under the question)
		}
		C3D_FrameEnd(0);
		if (result != "\x01")
			return result;
	}
}

std::string titleScreen(C3D_RenderTarget* top, C3D_RenderTarget* bottom, const char* dataDir,
	const char* notice, int showFrames)
{
	if (kOneScreen && showFrames <= 0)
		return titleScreenWide(dataDir, notice);
	std::vector<SaveInfo> saves = savesList(dataDir);
	if (saves.empty() && showFrames <= 0)
		return "";
	UiList list;
	SaveFilter filter;           // All as it opens
	int focus = 1;
	bool wasTouching = false, dragged = false;
	int lastX = 0, lastY = 0, pressX = 0, pressY = 0;
	// Morrowind's own main menu (OpenMW's MainMenu): its picture on the top screen and the title music, from the
	// converter's fixed names (game.json isn't read yet). Without them the title is plain text, as before
	uiArtDir(dataDir);
	startTitleMusic(dataDir);
	struct stat st;
	// Test hook (run-emu.ps1 without -Cams/-Inputs): screenshot the title screen, then load the first save
	bool shotTest = stat("ux0:data/vitawind/autoshot", &st) == 0;
	int frame = 0, dissolve = 0;
	u64 lastTick = 0;
	for (;;)
	{
		audioUpdate();                       // (the title music streams: nothing else feeds it before the game runs)
		if (showFrames > 0 && ++frame >= showFrames)
			return "";
		if (shotTest && ++frame == 60)
		{
			C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
			linearRetire(true);
			logf("title shot: %s", screenshotSave("ux0:data/vitawind/shot_title.bmp") ? "saved" : "FAILED");
			C3D_FrameEnd(0);
			return saves[0].path;
		}
		padScan();
		u32 down = padDown(), held = padHeld();
		if (down & KEY_START)
			return "quit";
		UiInput ui = {};
		PadTouch tp = padTouch();
		if (held & KEY_TOUCH)
		{
			ui.touching = true;
			ui.touchX = tp.px;
			ui.touchY = tp.py;
			if (wasTouching)
			{
				ui.dragDX = tp.px - lastX;
				ui.dragDY = tp.py - lastY;
				if (abs(tp.px - pressX) + abs(tp.py - pressY) > kTapSlop)
					dragged = true;
			}
			else
			{
				dragged = false;
				pressX = tp.px;
				pressY = tp.py;
			}
			lastX = tp.px;
			lastY = tp.py;
		}
		else if (wasTouching && !dragged)
		{
			ui.tapped = true;
			ui.tapX = lastX;
			ui.tapY = lastY;
		}
		wasTouching = held & KEY_TOUCH;
		ui.down = down;
		ui.held = held;
		ui.stickY = readStickScroll();
		ui.stickX = readStickTurn();
		u64 tick = sysTick();
		ui.dt = lastTick ? fminf((float)(tick - lastTick) / kSysTickHz, 0.1f) : 0.0f;
		lastTick = tick;
		uiBeginFrame(ui);

		std::string result = "\x01";
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		linearRetire(true);
		C2D_Prepare();
		C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
		clearTop(top, 0x000000FF);
		C2D_SceneBegin(top);
		bool art = uiArt("art/menu_morrowind.t3x", 400, 240, 0, 0, 400, 240);
		// the Morrowind logo's last frame dissolves into the picture
		if (s_lastFrame.ok)
		{
			int d = ++dissolve;
			if (d < kTitleDissolveFrames && art)
			{
				const StartupFrame& lf = s_lastFrame;
				Tex3DS_SubTexture sub = { (u16)lf.w, (u16)lf.h, 0.0f, 1.0f, (float)lf.w / lf.tex.width,
					1.0f - (float)lf.h / lf.tex.height };
				C2D_Image img = { const_cast<C3D_Tex*>(&lf.tex), &sub };
				C2D_ImageTint tint;
				C2D_AlphaImageTint(&tint, 1.0f - (float)d / kTitleDissolveFrames);
				float k = fmaxf(400.0f / lf.w, 240.0f / lf.h) * lf.zoom;
				C2D_DrawImageAt(img, (400.0f - lf.w * k) / 2.0f, (240.0f - lf.h * k) / 2.0f, 0.5f, &tint, k, k);
			}
			else
			{
				LinearGuard guard;
				deferredTexDelete(&s_lastFrame.tex);
				s_lastFrame.ok = false;
			}
		}
		if (art)
		{
			uiRect(0, notice ? 186 : 208, 400, notice ? 54 : 32, 0xA0000000);
			if (notice)
				uiTextCentered(200, 192, 0.5f, col::health, notice);
			// (in Morrowind's font the line is wider than the screen at 0.5: as large as fits)
			static const char* kHint = "Choose a save on the touch screen, or start a new game";
			float hs = 0.5f;
			while (hs > 0.3f && uiTextWidth(kHint, hs) > 388.0f)
				hs -= 0.02f;
			uiTextCentered(200, 216, hs, col::text, kHint);
		}
		else
		{
			uiTextCentered(200, 80, 0.9f, col::header, "Morrowind");
			uiTextCentered(200, 120, 0.5f, col::textDim, "Choose a save on the touch screen, or start a new game");
			if (notice)
				uiTextCentered(200, 150, 0.5f, col::health, notice);
		}
		uiClearBottom(bottom, C2D_Color32(10, 8, 6, 255));
		C2D_SceneBegin(bottom);
		uiRect(0, 0, 320, 20, col::panelLight);
		uiRect(0, 20, 320, 1, col::border);
		uiText(6, 2, 0.55f, col::header, "Load game");
		// (whose saves: all, or one character's; the list of characters, while it is open, takes the screen)
		if (!uiSaveFilter(filter, list, saves, 24, 22))
		{
			std::vector<int> at = saveFiltered(filter, saves);
			std::vector<SaveInfo> shown;
			for (int i : at)
				shown.push_back(saves[i]);
			if (!shown.empty() && list.selected >= (int)shown.size())
				list.selected = (int)shown.size() - 1;
			int pick = uiSaveList(list, shown, 4, 50, 312, 150);
			if (down & KEY_RIGHT) focus = (focus + 1) % 2;
			if (down & KEY_LEFT) focus = (focus + 1) % 2;
			if (uiButton(4, 208, 154, 28, "New game", focus == 0))
				result = "";
			bool load = uiButton(162, 208, 154, 28, "Load", focus == 1) || (pick >= 0 && (down & KEY_A) && focus == 1);
			if (load && list.selected >= 0 && list.selected < (int)shown.size())
				result = saves[at[list.selected]].path;
		}
		C3D_FrameEnd(0);
		if (result != "\x01")
			return result;
	}
	return "quit";
}

// The largest texture edge the data was converted with (level.py --max-tex, game.json "max_tex"); 0 for
// data converted before it was recorded. game.json is small: its big sections are in game_<name>.json. (It is
// compressed, MWZ1: read as raw bytes the key was never found, and this said 0 whatever the data)
int dataMaxTex(const char* dataDir)
{
	std::string path = std::string(dataDir) + "/game.json";
	char* text = zreadAll(path.c_str());
	if (!text)
		return 0;
	const char* at = strstr(text, "\"max_tex\":");
	int v = at ? atoi(at + 10) : 0;
	free(text);
	return v;
}

// An Old 3DS given the New 3DS's data (build\mw3ds.cia rather than build\vitawind-o3ds.cia): its textures do
// not fit the Old 3DS's memory and the first load stops on a black screen. Says which copy to install and
// waits for START (scripted runs save a picture and go on to quit).
void wrongConsoleScreen(C3D_RenderTarget* top, C3D_RenderTarget* bottom, int maxTex)
{
	static const char* kLines[] = {
		"This copy of Vita-Wind was made for the New 3DS.",
		"",
		"Its textures need more memory than an Old 3DS",
		"or 2DS has, so the game would stop on a black",
		"screen while loading.",
		"",
		"Install the Old 3DS copy instead. On the",
		"old-3ds branch, build it with",
		"tools\\build\\build-cia-mods.ps1 -Old3ds",
		"and install build\\vitawind-o3ds.cia.",
	};
	char detail[64];
	snprintf(detail, sizeof(detail), "textures up to %d texels (an Old 3DS takes %d)", maxTex, kOld3dsMaxTex);
	struct stat st;
	bool scripted = stat("ux0:data/vitawind/autoinput.txt", &st) == 0 || stat("ux0:data/vitawind/autocam.txt", &st) == 0
		|| stat("ux0:data/vitawind/autoshot", &st) == 0;
	for (int frame = 1;; frame++)
	{
		padScan();
		if (padDown() & KEY_START)
			return;
		UiInput none = {};
		uiBeginFrame(none);
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		linearRetire(true);
		bool shot = scripted && frame == 60;
		if (shot)
			logf("wrong console shot: %s", screenshotSave("ux0:data/vitawind/shot_console.bmp") ? "saved" : "FAILED");
		C2D_Prepare();
		C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
		clearTop(top, 0x000000FF);
		C2D_SceneBegin(top);
		uiTextCentered(200, 24, 0.7f, col::header, "Wrong copy for this console");
		for (size_t i = 0; i < sizeof(kLines) / sizeof(kLines[0]); i++)
			uiTextCentered(200, 64 + 15 * i, 0.5f, i >= 8 ? col::header : col::text, kLines[i]);
		uiClearBottom(bottom, C2D_Color32(10, 8, 6, 255));
		C2D_SceneBegin(bottom);
		uiTextCentered(160, 40, 0.5f, col::textDim, "Vita-Wind");
		uiTextCentered(160, 110, 0.5f, col::text, "Press START to quit");
		uiTextCentered(160, 200, 0.4f, col::textDim, detail);
		C3D_FrameEnd(0);
		if (shot)
			return;
	}
}

// The sound output wouldn't open (platform/audioout.hpp): the game would be silent with no word why. Says so and goes on
// without sound on A (scripted runs save a picture and go on)
void noSoundScreen(C3D_RenderTarget* top, C3D_RenderTarget* bottom)
{
	static const char* kLines[] = {
		"The Vita's sound output couldn't be",
		"opened, so the game can't play any sound.",
		"",
		"Restarting the game, or the Vita,",
		"usually brings it back.",
	};
	struct stat st;
	bool scripted = stat("ux0:data/vitawind/autoinput.txt", &st) == 0 || stat("ux0:data/vitawind/autocam.txt", &st) == 0
		|| stat("ux0:data/vitawind/autoshot", &st) == 0;
	for (int frame = 1;; frame++)
	{
		padScan();
		if (padDown() & (KEY_A | KEY_START))
			return;
		UiInput none = {};
		uiBeginFrame(none);
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		linearRetire(true);
		bool shot = scripted && frame == 60;
		if (shot)
			logf("no sound shot: %s", screenshotSave("ux0:data/vitawind/shot_nosound.bmp") ? "saved" : "FAILED");
		C2D_Prepare();
		C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
		clearTop(top, 0x000000FF);
		C2D_SceneBegin(top);
		uiTextCentered(200, 24, 0.7f, col::header, "No sound");
		for (size_t i = 0; i < sizeof(kLines) / sizeof(kLines[0]); i++)
			uiTextCentered(200, 64 + 15 * i, 0.5f, i >= 3 ? col::header : col::text, kLines[i]);
		uiClearBottom(bottom, C2D_Color32(10, 8, 6, 255));
		C2D_SceneBegin(bottom);
		uiTextCentered(160, 40, 0.5f, col::textDim, "Vita-Wind");
		uiTextCentered(160, 110, 0.5f, col::text, kOneScreen ? "Press Cross to play without sound" : "Press A to play without sound");
		C3D_FrameEnd(0);
		if (shot)
			return;
	}
}

LoadingProgress::LoadingProgress(C3D_RenderTarget* top, C3D_RenderTarget* bottom, const std::string& title)
{
	s_progress.top = top;
	s_progress.bottom = bottom;
	s_progress.title = title;
	s_progress.start = s_progress.drawn = sysTimeMs();
	s_progress.mainThread = sysThreadSelf();
	logSetHook(loadingProgress);
	gammaLoadStart();                // (the camera reading, where it is the light sensor: hidden by the load)
}

// The last step, whatever the throttle skipped, and that the first frame comes next: if the
// screen stays like this, the first frame hung (the GPU)
LoadingProgress::~LoadingProgress()
{
	gammaLoadEnd();
	logSetHook(nullptr);
	std::string text = s_progress.last + "\n\nLoaded. Starting the first frame...";
	drawLoading(s_progress.top, s_progress.bottom, s_progress.title.c_str(), text.c_str(),
		(sysTimeMs() - s_progress.start) / 1000.0f);
}
