// The game (Engine): start-up, the title screen, loading, input and the frame loop, shared by the Vita build and the PC
// test build. Each build's entry file (source/platform/vita/main.cpp, tools/test/native/main_native.cpp) is a few lines:
// what differs between them goes through platform/platform.hpp and the platform's headers, so the two can't drift apart.
#include "mwbase/momentnote.hpp"
#include "testdrive/benchmark.hpp"
#include "version.hpp"
#include "platform/sys.hpp"
#include "platform/gpumem.hpp"
#include "platform/pad.hpp"
#include "platform/display.hpp"
#include "platform/textinput.hpp"
#include <citro2d.h>
#include <citro3d.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "engine.hpp"
#include "mwgui/setupscreen.hpp"
#include "mwstate/omwsave.hpp"
#include "mwsound/soundmanagerimp.hpp"
#include "mwrender/objectpaging.hpp"
#include "platform/linear.hpp"
#include "platform/memstat.hpp"
#include "components/debug/debuglog.hpp"
#include "components/debug/testswitch.hpp"
#include "components/debug/measure.hpp"
#include "components/debug/profile.hpp"
#include "mwrender/renderingmanager.hpp"
#include "platform/gamma.hpp"
#include "mwrender/screenshotmanager.hpp"
#include "components/files/zfile.hpp"
#include "platform/platform.hpp"
#include "testdrive/steprunner.hpp"
#include "mwinput/inputmanagerimp.hpp"
#include "mwgui/loadingscreen.hpp"
#include "components/vfs/iostats.hpp"
#include "components/vfs/manager.hpp"

// Game data: the memory card's copy wins (the converter's output, copied over), else a copy packed into the VPK
static const char* kCardDataDir = "ux0:data/vitawind/data";
static const char* kAppDataDir = "app0:data";
// Morrowind's own Data Files (its archives and loose files: components/vfs), which the Vita reads textures and sounds from
static const char* kDataFilesDir = "ux0:data/vitawind/Data Files";
// Without a folder of our own, the one OpenMW's Vita port uses (the same files, only ever read)
static const char* kOpenMwDataFilesDir = "ux0:data/openmw/Data Files";

// The platform's own parts let go of, last of all: at the quit, or when the start ends before play. The watchdog's thread
// first (it writes to the log), the log, then the screen and the GPU's memory it is drawn in
static void platformDown()
{
	Vfs::stopBackground();       // (already stopped on each way here: the last guard, before the log it writes to closes)
	watchdogStop();
	logExit();
	diagExit();
	gpuMemExit();
}

static const char* const kSavePath = kAutosavePath;

// The 3D view's targets, as the 3DS build made them (the right eye drawn only while stereo is on: never on the Vita, but
// for a test that asks): a pair with the 24-bit depth buffer and a pair with the 16-bit one (Engine::topDepth16). Made
// through the legacy citro3d layer, which draws nothing yet: the GXM renderer will make the Vita's own
void Engine::createTopTargets()
{
	GPU_COLORBUF colorFmt = g_profile.rgb565 ? GPU_RB_RGB565 : GPU_RB_RGBA8;
	for (int d = 0; d < 2; d++)
		for (int eye = 0; eye < 2; eye++)
			topPair[d][eye] = C3D_RenderTargetCreate(240, 400, colorFmt, d ? GPU_RB_DEPTH16 : GPU_RB_DEPTH24_STENCIL8);
	// (no room in VRAM for the second pair: 3D draws with the 24-bit one)
	if (!topPair[1][0] || !topPair[1][1])
	{
		logf("display: no VRAM for the 16-bit depth targets, 3D keeps 24 bits");
		for (int eye = 0; eye < 2; eye++)
		{
			if (topPair[1][eye])
				C3D_RenderTargetDelete(topPair[1][eye]);
			topPair[1][eye] = topPair[0][eye];
		}
	}
	useTopDepth(false);
}

// The screen's output comes from the pair in use (the other pair keeps its buffers, drawn on nothing)
void Engine::useTopDepth(bool depth16)
{
	top = topPair[depth16][0];
	topRight = topPair[depth16][1];
	C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT, 0);
	C3D_RenderTargetSetOutput(topRight, GFX_TOP, GFX_RIGHT, 0);
	topDepth16 = depth16;
	logf("display: top depth %s", depth16 ? "16-bit" : "24-bit and stencil");
}

int Engine::go()
{
	if (!prepare())
		return 0;
	while (frame())
	{
	}
	shutdown();
	return 0;
}

// Consoles, screens, the data, the title screen and the first session; false: the player quit before playing
bool Engine::prepare()
{
	// The log first (ux0:data/vitawind/log.txt): everything after it says how it went
	logInit();
	crashHandlerInstall(0);
	// (#38) the log describes the launch: how long the Vita had been on (a launch straight after a restart reads every
	// file from the card again: the first load is slower), then the comparison switches on
	{
		const u64 up = sysUptimeMs();
		logf("launch: the Vita on for %llu min %02llu s before this start%s", (unsigned long long)(up / 60000),
			(unsigned long long)(up / 1000 % 60), up < 180000 ? " (just restarted: the first load reads all from the card)" : "");
	}
	testSwitchesInit();
	// What this console can do (platform/console.hpp)
	consoleProfileInit(sysHeapBytes());
	// Morrowind's Data Files indexed, then the GPU's memory, and the diagnostic screen in it: from here on the Vita shows
	// the log as it grows
	struct stat st;
#ifdef __vita__
	// (#36: files read in 64 KB pieces, platform/vita/stdio.cpp; ux0:data/vitawind/smallreads present, the C library's own
	// 1 KB as before, for comparison runs. Before anything is read)
	{
		extern bool g_bigReads;
		g_bigReads = !testSwitch("smallreads");
		logf(g_bigReads ? "card: files read in 64 KB pieces (#36)"
			: "diagnostic: files read in the C library's 1 KB pieces as before #36 (smallreads): loading slower");
	}
#endif
	const char* dataFilesDir = kDataFilesDir;
	if (stat(kDataFilesDir, &st) != 0 && stat(kOpenMwDataFilesDir, &st) == 0)
		dataFilesDir = kOpenMwDataFilesDir;
	Vfs::init(dataFilesDir);
	Vfs::probeCard();                   // (the card measured once: how archives are read, BUILD_PERFORMANCE_HISTORY.md)
	gpuMemInit();
	diagInit();
	padInit();
	watchdogStart();
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * g_profile.cmdBufScale);
	C2D_Init(4096);
	C2D_Prepare();
	linearLockInit();
	logf("Vita-Wind build %d (commit %s)", kVitaWindBuild, VITAWIND_COMMIT);
	logf("Vita-Wind start, heap %lu KB, GPU memory %lu KB, CDRAM %lu KB", (unsigned long)(sysHeapBytes() / 1024),
		(unsigned long)(gpuMemTotal() / 1024), (unsigned long)(cdramTotal() / 1024));
	logf("console: %s CPU, %s heap (%d objects, %u KB of sounds kept)", g_profile.slowCpu ? "slow" : "fast",
		g_profile.smallHeap ? "small" : "large", g_profile.refBudget, g_profile.soundCacheBytes / 1024);
	// (the check of the threads' C library state, sys.cpp: more threads than its table holds, made before anything else
	// runs; ux0:data/vitawind/threadtest present)
	if (testSwitch("threadtest"))
		sysThreadTableTest(600);
	// (#34: the attack on sight's shortcut checked against the full sum each time it's taken, disagreements logged;
	// ux0:data/vitawind/fightcheck present. The check costs what the shortcut saves. #40: and the side check's list of
	// those fighting, and the rays that pass a cell by: mwmechanics/actors.cpp, mwphysics/physicssystem.cpp)
	{
		extern bool g_fightCheck;
		g_fightCheck = testSwitch("fightcheck");
		if (g_fightCheck)
			logf("diagnostic: the attack on sight's shortcut checked against the full sum, and #40's side check and rays the "
				"long way too (fightcheck): fights cost more");
		// (#35: the corner map's marker sizes worked out the way before #35 too, ux0:data/vitawind/mapcheck present: that
		// run keeps the pause after a load)
		extern bool g_mapCheck;
		g_mapCheck = testSwitch("mapcheck");
		if (g_mapCheck)
			logf("diagnostic: the map's marker sizes checked against the way before #35 (mapcheck): the pause after a load stays");
		// (#36: the cells in front and nearest first, mwworld/scene.cpp; ux0:data/vitawind/fixedcellorder present, the
		// order as before #36, for comparison runs)
		extern bool g_facingCellOrder;
		g_facingCellOrder = !testSwitch("fixedcellorder");
		logf(g_facingCellOrder ? "world: cells read nearest and in front first (#36)"
			: "diagnostic: cells read in the order before #36 (fixedcellorder): north, east, south, west, then the corners");
		// (#35's test, the normal way from #36, whatever the People's movement setting: the bones of those not on screen
		// left behind their clock, which moves on as ever; mwrender/animation.hpp. Its safety counts stay in the log.
		// ux0:data/vitawind/nooffscreenposes present: every actor's bones at its own rate as before #36, for comparison)
		// (#36: textures kept after their last cell lets them go, up to 32 MB while 40 MB of graphics memory stays free,
		// mwrender/objects.cpp; ux0:data/vitawind/nokeeptextures present, let go at once as before #36)
		g_keepTextures = !testSwitch("nokeeptextures");
		logf(g_keepTextures ? "textures: kept after their last cell lets them go, up to 32 MB while 40 MB of graphics memory "
			"stays free (#36)" : "diagnostic: textures let go as soon as no cell holds them, as before #36 (nokeeptextures)");
		g_offscreenPoses = !testSwitch("nooffscreenposes");
		logf(g_offscreenPoses ? "world: the bones of those out of view left behind their animation's clock (offscreenposes, "
			"normal from #36), brought up to it before anything shows or reads them; the clocks themselves as ever"
			: "diagnostic: every actor's bones worked out at its own rate as before #36 (nooffscreenposes)");
	}
	gammaInit();
	// The cells' collision and all a cell's read builds in an arena of their own, set aside while the heap is still whole
	// (platform/cellarena.hpp): about 1.1 MB a cell, nine and to spare
	cellArenaInit(g_profile.smallHeap ? (10u << 20) : (14u << 20));
	g_scriptArena.init(g_profile.smallHeap ? (1u << 20) : (2u << 20), "the script trees read back");

	createTopTargets();
	bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	clearTop(top, 0x000000FF);
	C3D_RenderTargetClear(bottom, C3D_CLEAR_ALL, 0x000000FF, 0);
	C3D_FrameEnd(0);
	rendererInit();
	uiInit();
	gpuPrewarmShaders();
	dataDir = stat(kCardDataDir, &st) == 0 ? kCardDataDir : kAppDataDir;
	logf("data dir %s", dataDir);
	Vfs::addLooseRoot(std::string(dataDir) + "/files");       // (the Vita converter's: tools/convert/vita.py)
	char gameJson[96];
	snprintf(gameJson, sizeof(gameJson), "%s/game.json", dataDir);
	if (stat(gameJson, &st) != 0)
		logf("NO GAME DATA: %s is missing. Convert your Morrowind with the converter and copy its data folder to "
			"%s (VITA.md)", gameJson, kCardDataDir);
	// (what is missing said on the screen, and what to do about it)
	if (!setupReady(dataDir, dataFilesDir))
	{
		Vfs::stopBackground();
		uiExit();
		rendererExit();
		C2D_Fini();
		C3D_Fini();
		platformDown();
		return false;
	}
	int maxTex = dataMaxTex(dataDir);
	logf("data: textures up to %d texels%s", maxTex, maxTex ? "" : " (not recorded: converted before max_tex)");
	if (!audioInit(dataDir))
		noSoundScreen(top, bottom);
	drawLoading(top, bottom, "Loading...");

	session = new Session();
	autoinput = loadAutoinput();
	session->autotest = !autoinput.empty();
	// The title's Options: the game's own Options screen, on the settings as saved (Session::start reads them again).
	// Each change is saved as it's made, as in play. ([this]: the session in use, also after a save that wouldn't load)
	g_titleOptions = [this](bool first) {
		if (first)
		{
			session->loadSettings();
			audioSetScales(session->effectsVolume / 100.0f, session->musicVolume / 100.0f);
			session->atTitle = true;
			session->openScreen(SCR_OPTIONS);
		}
		// (#37: the brightness moved on here too, as in play: only a loaded game moved it, so the Brightness bar's dark to
		// light preview stood still on the title's Options. A title frame is a sixtieth of a second, near enough)
		gammaUpdate(1.0f / 60.0f);
		session->drawWideOptions();
		if (session->screen != SCR_NONE)
			return true;
		session->atTitle = false;
		return false;
	};
	// (a scripted run makes each crosshair pick the long way too, and the two must agree: worldPick)
	g_pickCheck = session->autotest;
	logBuffered(!session->autotest);          // play: the log written every 2 s, tests every line
	u64 loadStart = sysTimeMs();
	// ux0:data/vitawind/start.txt: name of the cell to start in (e.g. "Seyda Neen"), skipping chargen,
	// or "save:<path>" to continue from that save (test runs skip the title screen)
	std::string startCell, startSave;
	if (FILE* sf = fopen("ux0:data/vitawind/start.txt", "r"))
	{
		char line[128] = {};
		if (fgets(line, sizeof(line), sf))
		{
			line[strcspn(line, "\r\n")] = 0;
			startCell = line;
		}
		fclose(sf);
		logf("start.txt: %s", startCell.c_str());
		if (startCell.compare(0, 5, "save:") == 0)
		{
			startSave = startCell.substr(5);
			startCell.clear();
		}
	}
	// Normal play: title screen to pick a save (autosave, own saves, bundled starting points) or a new
	// game. Scripted test runs and start.txt skip it and start fresh.
	testRun = session->autotest || stat("ux0:data/vitawind/autocam.txt", &st) == 0;
	// VITAWIND_INTRO (a recording of the start, tools/test/video.py): a scripted run first plays the logos and shows the
	// title screen for five seconds, then carries on as it would
	if (testRun && getenv("VITAWIND_INTRO"))
	{
		loadStartupTheme(dataDir);
		startupMovie(top, bottom, dataDir, "bethesda_logo");
		startTitleMusic(dataDir);
		startupMovie(top, bottom, dataDir, "mw_logo", kMwLogoZoom, true);
		titleScreen(top, bottom, dataDir, nullptr, 150);
	}
	if (!testRun && startCell.empty() && startSave.empty())
	{
		// The company logo, then the title music with the Morrowind logo over it, as OpenMW starts (each skippable)
		loadStartupTheme(dataDir);
		startupMovie(top, bottom, dataDir, "bethesda_logo");
		startTitleMusic(dataDir);
		startupMovie(top, bottom, dataDir, "mw_logo", kMwLogoZoom, true);
		startSave = titleScreen(top, bottom, dataDir);
		// (#38) Options > Testing > Run the benchmark: a copy of the chosen save, played by itself (testdrive/benchmark.hpp)
		while (startSave == kBenchmarkStart)
		{
			g_benchmarkAsked = false;
			const std::string copy = benchmarkBegin();
			if (!copy.empty())
			{
				startSave = copy;
				benchmarkRun = true;
				break;
			}
			startSave = titleScreen(top, bottom, dataDir, "The benchmark couldn't start: choose a save and record a route on "
				"Options > Testing first (the log says which was missing).");
		}
		if (startSave == "quit")
		{
			// The background Data Files check ended first: it reads the file tables to the end, and #30 tore them down
			// under it (the title's Quit crashed in mw-vfscheck)
			logf("title: quit");
			Vfs::stopBackground();
			delete session;
			audioExit();
			uiExit();
			rendererExit();
			C2D_Fini();
			C3D_Fini();
			platformDown();
			return false;
		}
		logf("title: %s", startSave.empty() ? "new game" : startSave.c_str());
		MARK("after the title");
		drawLoading(top, bottom, "Loading...");
		MARK("loading screen drawn");
		loadStart = sysTimeMs();
	}
	session->dataDir = dataDir;
	{
		LoadingProgress progress(top, bottom, "Loading...");
		loaded = session->start(dataDir, startCell, startSave.empty() ? nullptr : startSave.c_str());
		if (loaded)
		{
			logf("heap: session %d KB", mallinfo().uordblks / 1024);
			session->vm.load(session->w);
			session->vm.readAhead(session->w);          // (#34: the arms read on a thread while the load goes on)
			session->warmWeapon();          // (the first draw reads nothing: behind this loading screen)
			logf("heap: + view model %d KB", mallinfo().uordblks / 1024);
			uiLoadTheme(dataDir, session->w.game.ui);
			logf("heap: + ui theme %d KB", mallinfo().uordblks / 1024);
			g_splashes = session->w.game.art.splash;
		}
	}
	if (!testRun && !retryFromTitle(loaded))
	{
		logf("title: quit");
		Vfs::stopBackground();
		delete session;
		audioExit();
		uiExit();
		rendererExit();
		C2D_Fini();
		C3D_Fini();
		platformDown();
		return false;
	}
	session->savePath = kSavePath;      // test runs still save (at the end of scripted input)
	session->adoptOpenmw();
	if (benchmarkRun && loaded)
	{
		// (#38) the benchmark's steps, run as play runs: real frame times, the buffered log (not a test's autotest)
		benchmarkSteps(autoinput);
		inputIndex = 0;
		inputTime = 0.0f;
		session->autotest = false;
		logf("benchmark: %d steps", (int)autoinput.size());
	}
	memoryReserveTake();
	logf("load %s in %llu ms, linear free %lu KB, heap used %d KB", loaded ? "ok" : "FAILED",
		sysTimeMs() - loadStart, gpuMemAvail() / 1024, mallinfo().uordblks / 1024);

	RenderCamera spawnCam = { { session->w.player.feet[0], session->w.player.feet[1],
		session->w.player.feet[2] + PLAYER_EYE_HEIGHT }, session->w.player.yaw, 0.0f };
	autocam = loadAutocam(spawnCam);
	autoShot = autocam.empty() && autoinput.empty() && stat("ux0:data/vitawind/autoshot", &st) == 0;

	lastTick = sysTick();
	statTick = lastTick;
	return true;
}

// A save that won't read (Session::start's saveUnreadable): the title again to pick another, nothing started that would
// autosave over it. False: the player quit there
bool Engine::retryFromTitle(bool& loadedOut)
{
	while (!loadedOut && session->saveUnreadable)
	{
		// (a save made with Tribunal on data converted without it: told why)
		std::string needs = session->saveNeeds;
		if (!needs.empty())
			needs[0] = (char)toupper((unsigned char)needs[0]);
		std::string notice = needs.empty() ? "That save couldn't be read. Choose another, or a new game."
			: "That save needs the " + needs + " add-on, which this game data doesn't have. Choose another, or a new game.";
		if (!g_omwProblem.empty())
			notice.swap(g_omwProblem);
		g_omwProblem.clear();
		delete session;
		session = new Session();
		session->dataDir = dataDir;
		std::string pick = titleScreen(top, bottom, dataDir, notice.c_str());
		if (pick == "quit")
			return false;
		drawLoading(top, bottom, "Loading...");
		LoadingProgress progress(top, bottom, "Loading...");
		loadedOut = session->start(dataDir, "", pick.empty() ? nullptr : pick.c_str());
		if (loadedOut)
		{
			session->vm.load(session->w);
			session->vm.readAhead(session->w);          // (#34: the arms read on a thread while the load goes on)
			session->warmWeapon();          // (the first draw reads nothing: behind this loading screen)
			uiLoadTheme(dataDir, session->w.game.ui);
			g_splashes = session->w.game.art.splash;
		}
	}
	return true;
}

// One pass of the loop: input, the scripted step, the update, both screens drawn; false: the loop ends
bool Engine::frame()
{
	padScan();
	u32 down = padDown(), held = padHeld(), up = padUp();
	if (!loaded && (down & KEY_START))
		return false;
	if (loaded && session->wantQuit)
		return false;

	u64 now = sysTick();
	// (#38: each frame's own time, for the always-on checks' cost line and the last 10 s Note this moment keeps)
	measureFrame((float)(now - lastTick) * 1000.0f / kSysTickHz, loaded && !session->menuOpen());
	if (loaded)
		benchmarkFrame(*session, (float)(now - lastTick) * 1000.0f / kSysTickHz);
	// (capped, the step the frame's refreshes take, so motion is even on the screen: platform/vita/gxm.cpp paceDt)
	float dt = fminf(displayPacedDt((float)(now - lastTick) / kSysTickHz), 0.1f);
	lastTick = now;
	t += dt;

	// Touch: taps and drags for the bottom-screen UI
	UiInput ui = {};
	PadTouch tp = padTouch();
	bool touching = held & KEY_TOUCH;
	// The scripted tests press the classic buttons, or the layout a CONTROLS: step chose
	if (session->autotest)
		g_controlLayout = g_testLayout;
	g_testScripted = session->autotest;
	g_menuForInput = session->menuOpen();
	PlayerInput in = readInput(held, down, up, dt);
	bool autoShotNow = false;

	if (loaded && g_benchmarkGuard && (down & KEY_START))
		benchmarkStop(*session);           // (#38: Start stops the benchmark: its results so far)
	if (inputIndex < autoinput.size() && loaded && !benchmarkHandsBack())
	{
		runScriptedStep(session, autoinput, inputIndex, inputTime, dt, in, down, held, ui, touching, autoShotNow, driver, chainMode, stepBlocking, stepShot);
	}
	else if (touching)
	{
		ui.touching = true;
		ui.touchX = tp.px;
		ui.touchY = tp.py;
		if (touchWasDown)
		{
			ui.dragDX = tp.px - lastTouchX;
			ui.dragDY = tp.py - lastTouchY;
			if (abs(tp.px - pressX) + abs(tp.py - pressY) > kTapSlop)
				dragged = true;
		}
		else
		{
			dragged = false;
			pressX = tp.px;
			pressY = tp.py;
		}
		lastTouchX = tp.px;
		lastTouchY = tp.py;
	}
	else if (touchWasDown && !dragged)
	{
		ui.tapped = true;
		ui.tapX = lastTouchX;
		ui.tapY = lastTouchY;
	}
	touchWasDown = touching;
	ui.down = down;
	ui.held = held;
	ui.up = up;
	ui.stickY = inputIndex < autoinput.size() && loaded ? autoinput[inputIndex].stickY : readStickScroll();
	ui.stickX = inputIndex < autoinput.size() && loaded ? autoinput[inputIndex].stickX : readStickTurn();
	ui.dt = dt;
	// Directions held in a menu repeat (in play the D-pad's presses stay one each: quick keys, the view); a scripted
	// run's held keys press once a step unless a case asks for the player's repeat (KEYREPEAT:on)
	ui.repeat = loaded && g_menuForInput && (!session->autotest || g_testKeyRepeat);
	// Stylus layouts: a slide on the bottom screen in play turns the view (the HUD is the bottom screen then)
	stylusLook(ui, in, loaded && !session->menuOpen() && !session->wantName && !session->wantText
		&& !session->moviePlaying() && !session->playerDead);
	uiBeginFrame(ui);

	if (session->wantName)
	{
		if (session->autotest)
			session->setName("Tester");
		else
		{
			char name[32] = {};
			bool confirmed = textInput(name, sizeof(name), "What is your name?", "", TEXT_INPUT_NORMAL, 24, true);
			session->setName(confirmed ? name : "Stranger");
			lastTick = sysTick();
		}
	}
	// The name of the spell / item being made, or the journal's search: the system keyboard, starting from the
	// text there now (a name can't be left blank; an empty search shows everything again)
	if (session->wantText)
	{
		if (session->autotest)
			session->setText(true, session->typedText);
		else
		{
			char text[256] = {};
			bool search = session->wantText == Session::TEXT_SEARCH;
			bool console = session->wantText == Session::TEXT_CONSOLE;      // a script line (Options > Console)
			bool classDesc = session->wantText == Session::TEXT_CLASSDESC;  // the made class's description (may be empty)
			bool offer = session->wantText == Session::TEXT_OFFER;          // the gold offered in a barter: the number pad
			bool count = session->wantText == Session::TEXT_BARTERCOUNT;  // how many of a stack: the number pad, no more digits than the stack has
			bool note = session->wantText == Session::TEXT_MAPNOTE;       // a map note (left empty: an edited one goes)
			std::string countHint = "How many? (up to " + std::to_string(session->barterCountMax) + ")";
			int maxChars = offer ? 6 : count ? (int)std::to_string(session->barterCountMax).size()
				: console || classDesc || note ? 200 : 31;
			// (short: the Vita's keyboard shows it as its title, beside its own close button, and a long one ran under it)
			const char* hint = offer ? "Your offer (gold)" : count ? countHint.c_str() : console ? "Script line" : search ? "Search"
				: note ? "Map note"
				: classDesc ? "Describe your class" : session->wantText == Session::TEXT_CLASSNAME ? "Name your class"
				: session->screen == SCR_ENCHANT ? "Name the item" : "Name the spell";
			bool confirmed = textInput(text, sizeof(text), hint, session->textNow().c_str(),
				offer || count ? TEXT_INPUT_NUMBER : TEXT_INPUT_NORMAL, maxChars, !search && !console && !classDesc && !offer && !note);
			session->setText(confirmed, text);
			lastTick = sysTick();
		}
	}
	// A movie: the game waits; A, B or START skips it
	if (loaded && session->moviePlaying())
	{
		if (down & (KEY_A | KEY_B | KEY_START))
			session->stopMovie();
		else
			session->movieUpdate(dt);
		audioUpdate();                    // (the movie's sound streams on the music channel: the game's update that feeds it isn't running)
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		linearRetire();
		C2D_Prepare();
		C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
		if (kOneScreen)
		{
			displayLayout(DISPLAY_PLAY);
			C3D_RenderTargetClear(C2D_Canvas(), C3D_CLEAR_ALL, 0x000000FF, 0);
			C2D_SceneBegin(C2D_Canvas());
			session->movieDraw();
		}
		else
		{
			clearTop(top, 0x000000FF);
			C2D_SceneBegin(top);
			session->movieDraw();
			uiClearBottom(bottom, C2D_Color32(0, 0, 0, 255));
			C2D_SceneBegin(bottom);
			uiTextCentered(160, 110, 0.45f, col::textDim, "A: skip");
		}
		C2D_Flush();
		MARK("frame end");
		g_mainFrames++;
		C3D_FrameEnd(0);
		return true;
	}
	if (loaded)
	{
		if (down & KEY_START)
			session->toggleGameMenu();
		u64 updStart = sysTick();
		MARK("session update");
		session->frameDt = dt;         // (the frame's own time: a menu's panning goes on while the world stands still)
		session->update(in, session->worldPaused() || g_halt ? 0.0f : dt);      // (a menu stops the world; the test driver keeps its own clock)
		{
			extern void activityMarks(Session&);
			activityMarks(*session);       // (#38: "mark:" lines, the report's parts of a session)
			benchmarkRecordTick(*session);  // (#38: Options > Testing > Record the route)
			noteTick(*session);             // (#38: the game menu's Note this moment)
		}
		MARK("after update");
		extern float g_profWorldMs;
		g_profWorldMs += (sysTick() - updStart) * 1000.0f / kSysTickHz;
		// `new` ran out and spent the reserve: memory back before the next allocation finds none
		if (g_memoryLow)
			session->relieveMemory();
		session->pollSaveWriter();     // a door's autosave the writer thread finished: its meta line and notice
	}

	// Death screen asked to load the last save: start the session over from it
	if (loaded && session->wantReload)
	{
		bool testGodKept = session->testGod, testGodBlowsKept = session->testGodBlows, testLegitKept = session->testLegit;
		int gammaKept = g_gammaPct, autoGammaKept = g_autoGamma;     // (the new session reads settings.txt)
		drawLoading(top, bottom, "Loading...");
		std::string path = session->reloadPath.empty() ? kSavePath : session->reloadPath;
		const u64 reloadStart = sysTimeMs();
		logf("reload from %s, heap used %d KB", path.c_str(), mallinfo().uordblks / 1024);
		session->shutdown();
		logf("reload: after shutdown, heap used %d KB", mallinfo().uordblks / 1024);
		delete session;
		logf("reload: after the old session, heap used %d KB, %d zopen streams open", mallinfo().uordblks / 1024, zOpenCount());
		session = new Session();
		session->dataDir = dataDir;
		{
			LoadingProgress progress(top, bottom, "Loading...");
			loaded = session->start(dataDir, "", path.c_str());
			if (loaded)
			{
				session->vm.load(session->w);
				session->vm.readAhead(session->w);          // (#34: the arms read on a thread while the load goes on)
				session->warmWeapon();          // (the first draw reads nothing: behind this loading screen)
				uiLoadTheme(dataDir, session->w.game.ui);
		g_splashes = session->w.game.art.splash;
			}
		}
		if (!testRun && !retryFromTitle(loaded))
			return false;
		session->savePath = kSavePath;
		session->adoptOpenmw();
		// a test reload: still a test (and still invincible if it was), its Display settings kept as the case set them
		session->autotest = !autoinput.empty() && !g_benchmarkGuard;      // (#38: the benchmark's reload stays play)
		// (a scripted run makes each crosshair pick the long way too, and the two must agree: worldPick)
		g_pickCheck = session->autotest;
		if (session->autotest)
		{
			g_gammaPct = gammaKept;
			g_autoGamma = autoGammaKept;
		}
		logBuffered(!session->autotest);          // play: the log written every 2 s, tests every line
		session->testGod = testGodKept;
		session->testGodBlows = testGodBlowsKept;
		session->testLegit = testLegitKept;
		benchmarkLoadTook((int)(sysTimeMs() - reloadStart));
		lastTick = sysTick();
		return true;
	}

	// A door to another cell: show the loading screen for a frame, then load
	if (loaded && session->travelCell >= 0)
	{
		std::string text = "Loading " + session->w.cells[session->travelCell].name + "...";
		drawLoading(top, bottom, text.c_str());
		LoadingProgress progress(top, bottom, text);
		const u64 travelStart = sysTimeMs();
		session->finishTravel();
		benchmarkLoadTook((int)(sysTimeMs() - travelStart));
		lastTick = sysTick();
		return true;
	}

	RenderCamera cam = { { session->w.player.feet[0], session->w.player.feet[1],
		playerEyeZ(session->w.player) }, session->w.player.yaw, session->w.player.pitch };
	if (loaded)
		session->viewCamera(cam);            // third person: behind the player
	if (loaded && g_camHeld)
		cam = g_heldCam;
	bool autocamShot = false;
	if (poseIndex < autocam.size() && loaded)
	{
		const std::string& want = autocam[poseIndex].cell;
		int ci = want.empty() ? session->w.current : session->w.cellIndex(want);
		if (ci >= 0 && ci != session->w.current)
		{
			drawLoading(top, bottom, ("Loading " + want + "...").c_str());
			const LevelCell& lc = session->w.cells[ci];
			if (!lc.interior)
			{
				session->w.player.feet[0] = (lc.gx + 0.5f) * 8192.0f;
				session->w.player.feet[1] = (lc.gy + 0.5f) * 8192.0f;
			}
			session->w.enterCell(ci);
			lastTick = sysTick();
			return true;
		}
		cam = autocam[poseIndex].cam;
		if (++poseFrames == 4)
			autocamShot = true;
	}

	u64 workEnd = sysTick();       // the frame's update, before waiting for the GPU
	// The first frames after a load say how far they get (a GPU hang would stop in FrameBegin)
	static int traced = 0;
	bool trace = loaded && traced < 3;
	if (trace)
		logf("frame %d: begin", traced);
	// Pictures kept for long go to VRAM while nothing draws from them (platform/linear.hpp)
	texToVramNow();
	MARK("frame begin");
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	{
		u64 since = workEnd;
		drawProfAdd(DRAWP_WAIT, since);     // (how long the GPU still had on the last frame)
	}
	const u64 retireFrom = sysTick();
	linearRetire();                         // the GPU is done with what the update freed
	const float retireMs = sysTicksToMs(sysTick() - retireFrom);
	if (trace)
		logf("frame %d: GPU done with the previous frame", traced);
	if (autocamShot)
	{
		char path[64];
		snprintf(path, sizeof(path), "ux0:data/vitawind/shot_%02d.bmp", (int)poseIndex);
		screenshotSave(path);
		poseIndex++;
		poseFrames = 0;
		if (poseIndex == autocam.size())
			logf("autocam done");
	}
	if ((autoShot && t >= 3.0f) || autoShotNow)
	{
		autoShot = false;
		logf("autoshot: %s", screenshotSave("ux0:data/vitawind/shot.bmp") ? "saved" : "FAILED");
	}
	if (stepShot)
	{
		stepShot = false;
		char path[64];
		snprintf(path, sizeof(path), "ux0:data/vitawind/shot_step_%02d.bmp", stepShots++);
		logf("stepshot: %s %s", path, screenshotSave(path) ? "saved" : "FAILED");
	}
	if (!driver.failShot.empty())
	{
		logf("drive: screenshot %s %s", driver.failShot.c_str(), screenshotSave(driver.failShot.c_str()) ? "saved" : "FAILED");
		driver.failShot.clear();
	}
	// VITAWIND_FAILFAST=1 (the PC test build): the run ends at its first failure (after its screenshot): a fix is tried on
	// that, not on the failures it drags after it, each a step running to its limit. Never on the console
	else if (g_testFailed && platformFailFast())
	{
		logf("autoinput: stopped at the first failure (VITAWIND_FAILFAST)");
		platformRunOver();
	}

	u64 drawSince = sysTick();
	if (loaded)
		session->updateLocalMap();
	drawProfAdd(DRAWP_MAP, drawSince);

	// Stereo 3D: eases in and out; the screen leaves 3D mode only once the depth is gone
	float slider = g_test3dSlider >= 0.0f ? g_test3dSlider : 0.0f;       // (the Vita has no 3D screen: only a test's)
	float target = loaded && !autoShotNow && poseIndex >= autocam.size() ? session->stereoTarget(slider, dt) : 0.0f;
	float& amount = session->stereoAmount;
	amount = target > amount ? fminf(target, amount + dt * 2.0f) : fmaxf(target, amount - dt * 2.0f);
	bool wantStereo = amount > 0.0f || target > 0.0f;
	stereoOn = wantStereo;
	// (16 bits of depth: Options > Display, g_depthMode; a scripted run asks for it with DEPTH16:on)
	bool want16 = g_testDepth16 || g_depthMode == DEPTH_16 || (g_depthMode == DEPTH_16_IN_3D && wantStereo);
	if (want16 != topDepth16)
		useTopDepth(want16);
	// The slider's first third is the plain stereo view, its whole range: half the eye separation in world units
	// grows to kMaxEyeShift (a person's is ~4.5 units) and depth between near and far scales with it. The focus
	// (mwrender/renderingmanager.cpp) sets what sits on the screen
	const float kNearDepthTo = 1.0f / 3.0f;
	const float kMaxEyeShift = 3.0f;
	float nearDepth = fminf(1.0f, slider / kNearDepthTo);
	float shift = nearDepth * kMaxEyeShift * amount;
	// Past ~8 m a plain stereo view is flat (its depth goes as 1 / distance): the other two thirds add depth for
	// each doubling of the distance beyond (mwrender/renderingmanager.cpp kStereoKnee), evenly up to kFarDepthShare,
	// nearer things as the first third left them. Within the first third the shaders skip it (no GPU cost)
	const float kFarDepthShare = 1.0f;
	float farDepth = fminf(1.0f, fmaxf(0.0f, (slider - kNearDepthTo) / (1.0f - kNearDepthTo)));
	rendererSetStereoCurve(stereoOn ? kFarDepthShare * farDepth : 0.0f);
	// Through a werewolf's eyes in first person the world is seen wider (OpenMW's General_Werewolf_FOV; the arms keep
	// their own view); else the usual 60 degrees up and down
	extern float g_worldFovY;
	g_worldFovY = loaded && session->w.stats.werewolf && !session->thirdPerson && session->w.game.firstPerson.werewolfFov > 0.0f
		? session->w.game.firstPerson.werewolfFov : 60.0f;
	// Outdoors and in an interior under the sky (Mournhold's big areas) the fog closes in while frames run long, and with
	// the weather
	float fogScale = 1.0f;
	if (loaded && session->w.cells[session->w.current].underSky())
		fogScale = session->viewNow() * session->w.weatherFogScale();
	// (the horizon: distant land as far as the weather lets one see, not shortened with the detailed view; under
	// water no farther than the murk)
	rendererSetHorizon(loaded ? session->w.weatherFogScale() : 0.0f);
	if (loaded)
		session->w.drawScale = fogScale;

	const u8* fog = loaded ? session->w.here().fog : (const u8*)"\0\0\0\xff";
	u32 clear = (fog[0] << 24) | (fog[1] << 16) | (fog[2] << 8) | 0xFF;
	if (loaded)
	{
		// Day and night outdoors: the light, sky and fog for this hour
		float land[3], sky[3], dayFog[3];
		session->w.daylight(land, sky, dayFog);
		bool outdoors = session->w.cells[session->w.current].underSky() && session->w.game.hasWeather;
		// Night Eye adds light to everything, in the dark too (OpenMW's updateAmbient: the ambient + 0.7 x
		// min(1, magnitude / 100)); it was a scale on the time of day's colour, near black at night: no help
		rendererSetNightEye(0.7f * fminf(1.0f, session->w.effectTotal(43) / 100.0f));
		// Gamma (Display): the light curved, the fog and the clear colour with it
		rendererSetGamma(gammaUpdate(dt));
		rendererSetSunGain(gammaSunGain());
		// Light brightens what the player sees a little
		float boost = 1.0f + (session->w.effectTotal(41) > 0.0f ? 0.25f : 0.0f);
		if (boost > 1.0f)
		{
			for (int c = 0; c < 3; c++)
				land[c] = fminf(2.0f, land[c] * boost);
			outdoors = true;           // the tint applies indoors too while it lasts
		}
		// Under water (OpenMW's FogManager): Morrowind.ini's Underwater Color (12, 30, 37) weighed 0.85 against the
		// fog's colour, the fog thick from the eye (Underwater Fog) to the view's end
		Cell& here = session->w.here();
		bool underwater = here.hasWater() && playerEyeZ(session->w.player) < here.waterZ;
		rendererSetUnderwater(underwater, session->w.underwaterFog());
		if (underwater)
		{
			static const float kColour[3] = { 12.0f / 255.0f, 30.0f / 255.0f, 37.0f / 255.0f };
			for (int c = 0; c < 3; c++)
				dayFog[c] = kColour[c] * 0.85f + dayFog[c] * 0.15f;
			outdoors = true;
			rendererSetHorizon(0.0f);
		}
		rendererSetDaylight(land, sky, dayFog, outdoors);
		float side[4];
		session->w.sunSide(side);
		rendererSetSunSide(side);
		// Where the sun is and how hard it glares: the water's crests take its colour and its road runs out over the
		// surface (mwrender/water.cpp). After the daylight: the crest colour is built from the fog colour just set
		float waterRgb[3], waterSky[3];
		session->w.waterLook(waterRgb, waterSky);
		rendererSetWaterLook(waterRgb, waterSky);      // (before the sun: the crest colour is built from this sky)
		float sunDir[3], sunRgb[3], glare;
		session->w.sunLook(sunDir, sunRgb, glare);
		rendererSetSunLook(sunDir, sunRgb, glare);
		rendererSetWaterBlack(session->w.game.waterBlack, session->w.game.waterGain);
		// (#42) The surface as drawn: the converter lays the open sea kSeaDrawnUnder under the water level outside
		// (convert_cell.py SEA_DRAWN_UNDER; an interior's water at it). The sun road lay at the level itself, over shore
		// ground between the two where no water shows: light patches on Seyda Neen's beach that changed with the view
		rendererSetWaterPlane(here.hasWater() && !underwater, here.waterZ - (here.flags & CELL_INTERIOR ? 0.0f : kSeaDrawnUnder));
		if (outdoors)
			clear = ((u32)(dayFog[0] * 255) << 24) | ((u32)(dayFog[1] * 255) << 16) | ((u32)(dayFog[2] * 255) << 8) | 0xFF;
		u32 curved = 0xFF;
		for (int sh = 8; sh < 32; sh += 8)
			curved |= (u32)(fminf(1.0f, rendererCurve(((clear >> sh) & 0xFF) / 255.0f) * gammaSunGain()) * 255.0f + 0.5f)
				<< sh;
		clear = curved;
	}
	// (how the 3DS's two screens share the Vita's one this frame: platform/display.hpp)
	const bool displayPlaying = loaded && session->screen == SCR_NONE && session->messages.empty() && !session->wantName;
	const bool displayWide = loaded && session->wideScreen();          // (a menu made for the Vita: the canvas's too)
	displayLayout(!loaded ? DISPLAY_TITLE : displayPlaying || displayWide ? DISPLAY_PLAY : DISPLAY_MENU);
	float eyeCmd = 0.0f;
	float aimDepth = stereoOn && loaded ? session->aimDepth() : 0.0f;
	int hudDrawsLeft = 0, worldDrawsLeft = 0;
	static int uiPeakTop = 0, uiPeakBottom = 0;     // the most UI pieces drawn in a frame this second (citro2d objects)
	// Paused (a menu, a message, a talk) on a console held under 60 fps (an Old 3DS: 30 or 20): the world stands still,
	// so the top screen keeps the rate it had (drawn every second or third frame; a frame that skips it doesn't swap it)
	// and the frames go to the bottom screen, where the menu is, at 60. Character creation's turning face keeps its
	bool pausedBoost = loaded && session->menuOpen() && session->frameCap < 60 && !session->previewFace && !session->autotest;
	int topEvery = pausedBoost ? (session->frameCap <= 20 ? 3 : 2) : 1;
	bool drawTopNow = topEvery == 1 || g_mainFrames % topEvery == 0;
	for (int eye = 0; drawTopNow && eye < (stereoOn ? 2 : 1); eye++)
	{
		C3D_RenderTarget* target3d = eye ? topRight : top;
		clearTop(target3d, clear);
		C3D_FrameDrawOn(target3d);
		float cmdBefore = C3D_GetCmdBufUsage();
		// The right eye from the left eye's recorded GPU words (mwrender/renderingmanager.cpp): the world and the
		// extras in no CPU time. Without a record, or no room for it, it is drawn again
		bool replayed = false;
		if (loaded && eye == 1 && rendererReplayWorld(shift) >= 0)
			replayed = true;
		if (loaded && !replayed)
		{
			int worldDraws = rendererDrawWorld(session->w, cam, stereoOn ? (eye ? shift : -shift) : 0.0f, eye == 1, fogScale);
			// (the opaque extras before the world's blended surfaces: a world piece drawn after them painted over them)
			if (poseIndex >= autocam.size())
				session->drawOpaqueExtras(cam.pos, eye == 1);
			worldDraws += rendererDrawWorldBlended(eye == 1);
			// Both eyes draw the same things (the second reuses the first's lists): a count that differs is
			// something in one eye only
			if (eye == 0)
				worldDrawsLeft = worldDraws;
			else if (worldDraws != worldDrawsLeft)
				monitorOnce(("eyes:" + session->w.cellName()).c_str(), "the world drew %d things in the left eye and %d in the right (%s)",
					worldDrawsLeft, worldDraws, session->w.cellName().c_str());
		}
		drawSince = sysTick();
		if (loaded && !replayed && poseIndex >= autocam.size())
			session->drawExtras(cam.pos, eye == 1, !g_camHeld);
		drawProfAdd(DRAWP_EXTRAS, drawSince);
		if (loaded && eye == 0)
			rendererReplayEnd(worldDrawsLeft);
		if (eye == 0)
			eyeCmd = C3D_GetCmdBufUsage() - cmdBefore;

		C2D_Prepare();
		C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
		// The world's last draw leaves its blend / alpha test / culling behind: the UI needs
		// blending (glyphs are alpha-only), no alpha test, both faces
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
			GPU_ONE_MINUS_SRC_ALPHA);
		C3D_AlphaTest(false, GPU_ALWAYS, 0);
		C3D_CullFace(GPU_CULL_NONE);
		C2D_SceneBegin(target3d);
		// The HUD (subtitles, notes, crosshair) floats a little in front of the world: flat on the screen
		// surface, it sat behind what's nearer than the stereo focus (the speaker, the weapon) while
		// covering it, a depth clash that makes text hard to read. Left eye right, right eye left
		float hudShift = stereoOn ? nearDepth * 3.0f : 0.0f;
		C2D_ViewReset();
		C2D_ViewTranslate(eye ? -hudShift : hudShift, 0.0f);
		// The crosshair and the label of what it's on sit at the depth of what it points at (drawn
		// flat, they doubled while the eyes looked at the target): its stereo offset, less the HUD's
		session->aimShift = 0.0f;
		session->hudCam = cam;
		session->hudEye = eye;
		session->hudEyes = stereoOn ? 2 : 1;
		if (stereoOn && loaded)
			session->aimShift = rendererStereoPixels(aimDepth, eye ? shift : -shift) - (eye ? -hudShift : hudShift);
		extern int g_uiDraws;
		g_uiDraws = 0;
		const float saveBefore = g_profSaveMs;
		if (loaded)
		{
			if (!g_hudOff && kOneScreen && displayPlaying)
			{
				C2D_SceneBegin(C2D_Canvas());
				session->drawPlayHud();
			}
			else if (displayWide)
			{
				C2D_SceneBegin(C2D_Canvas());
				session->drawWide();
			}
			else if (!g_hudOff)
				session->drawTop();
			else
			{
				session->drawWerewolfView();
				session->drawHurtFlash();
			}
		}
		else
			uiTextCentered(200, 110, 0.6f, col::header, "Load failed - see ux0:data/vitawind/log.txt");
		// The same HUD in both eyes: a pass that drew a different number of things is a one-eye element
		if (loaded && stereoOn)
		{
			if (eye == 0)
				hudDrawsLeft = g_uiDraws;
			else if (g_uiDraws != hudDrawsLeft)
				session->noteHudMismatch(hudDrawsLeft, g_uiDraws);
		}
		// citro2d draws what it queued only when flushed, into whatever target is bound then: without this
		// the left eye's HUD went out after the right eye's target was bound, and both HUDs landed in one eye
		C2D_Flush();
		C2D_ViewReset();
		drawProfAdd(DRAWP_HUD, drawSince);
		g_profDraw[DRAWP_HUD] -= g_profSaveMs - saveBefore;      // (a save from a menu: shown as "save", not as the HUD)
		uiPeakTop = std::max(uiPeakTop, g_uiDraws);
	}
	// The HUD (no menu, no message up) is drawn every third frame, and then only what changed, over its picture kept on
	// the bottom screen (Session::drawHudKept): whole it is 330 pieces of text and frame, 5 ms of an Old 3DS's frame, and
	// most of it shows the same for minutes. Menus and messages draw every frame (taps, scrolling), and so does the HUD,
	// whole, while a finger is on the screen or just lifted: its buttons, quick slots and map read the tap as they draw
	bool hudOnly = loaded && session->screen == SCR_NONE && session->messages.empty() && !session->wantName;
	// (on the Vita's one screen the HUD is drawn with the world's frame above: Session::drawPlayHud)
	if ((kOneScreen && hudOnly) || displayWide)
		;
	else if (!hudOnly || g_mainFrames % 3 == 0 || ui.touching || ui.tapped)
	{
		extern int g_uiDraws, g_hudPieces;
		g_uiDraws = 0;
		if (hudOnly)
		{
			session->drawHudKept(bottom, ui.touching || ui.tapped, screenshotSavesFrame());
			g_hudPieces += g_uiDraws;
		}
		else
		{
			uiClearBottom(bottom, C2D_Color32(10, 8, 6, 255));
			C2D_SceneBegin(bottom);
			if (loaded)
				session->drawBottom();
		}
		drawProfAdd(DRAWP_BOTTOM, drawSince);
		uiPeakBottom = std::max(uiPeakBottom, g_uiDraws);
	}
	cmdPeak = fmaxf(cmdPeak, C3D_GetCmdBufUsage());
	if (trace)
		logf("frame %d: built (%d%% of the command buffer), submitting", traced, (int)(C3D_GetCmdBufUsage() * 100.0f));
	MARK("frame end");
	g_mainFrames++;
	C3D_FrameEnd(0);
	// The frame's drawing work (renderingmanager.cpp): kept for the log and the PC build's GPU estimate, counted afresh
	extern u32 g_frameDraws, g_frameTris, g_lastDraws, g_lastTris;
	static u32 secDraws = 0, secTris = 0;
	g_lastDraws = g_frameDraws;
	g_lastTris = g_frameTris;
	// (and the CPU's time for it, update and drawing commands: on the PC build what a test scales to the console's)
	extern float g_lastCpuMs;
	g_lastCpuMs = (float)(sysTick() - now) * 1000.0f / kSysTickHz;
	if (g_testThrottleFps > 0)
	{
		float left = 1000.0f / g_testThrottleFps - (float)(sysTick() - now) * 1000.0f / kSysTickHz;
		if (left > 0.0f)
			sysSleepNs((s64)(left * 1e6f));
	}
	secDraws += g_frameDraws;
	secTris += g_frameTris;
	g_frameDraws = g_frameTris = 0;
	if (trace)
		logf("frame %d: submitted", traced++);
	// The frame rate the session asks for (an Old 3DS: 30 or 20, Session::adaptView)
	static int capNow = 60;
	int capWant = session->autotest && !g_testFrameCap ? 60 : pausedBoost ? 60 : std::min(session->frameCap, g_picture.fpsCap);
	if (loaded && capWant != capNow)
	{
		capNow = capWant;
		C3D_FrameRate((float)capNow);
	}
	if (loaded)
	{
		session->noteRenderCost(C3D_GetProcessingTime(), C3D_GetDrawingTime(), stereoOn, eyeCmd);
		float updateMs = (float)(workEnd - now) * 1000.0f / kSysTickHz;
		// (not while a script runs: its steps would change the view by chance; GPUMODEL:on is a test of just that)
		if ((poseIndex >= autocam.size() && (inputIndex >= autoinput.size() || g_benchmarkGuard)) || g_testGpuModel)
			session->adaptView(fmaxf(updateMs + C3D_GetProcessingTime(), C3D_GetDrawingTime()));
	}

	// A slow frame says which of its parts took the time (one line a second, and another for one twice as slow)
	if (kOneScreen && loaded)
	{
		static const char* const kParts[PROF_COUNT] = { "world", "player", "stream", "ai", "scripts", "other", "detect", "fx",
			"greet", "sound", "tail", "screens", "controls", "scene", "aim", "viewmodel", "gravity", "effects" };
		static const char* const kDraws[DRAWP_COUNT] = { "wait", "sky", "cull", "opaque", "distant", "layers", "blend", "extras",
			"hud", "bottom", "map" };
		static float partsWere[PROF_COUNT], drawsWere[DRAWP_COUNT], saveWas = 0.0f;
		static u64 told = 0, frameWas = 0;
		static float toldMs = 0.0f;
		const float total = (float)(sysTick() - now) * 1000.0f / kSysTickHz, between = (float)(now - frameWas) * 1000.0f / kSysTickHz;
		if (total > 24.0f && (sysTimeMs() - told > 1000 || total > 2.0f * toldMs))
		{
			told = sysTimeMs();
			toldMs = total;
			std::string line;
			char part[48];
			for (int i = 0; i < PROF_COUNT + DRAWP_COUNT; i++)
			{
				const bool draw = i >= PROF_COUNT;
				const int k = draw ? i - PROF_COUNT : i;
				const float ms = draw ? g_profDraw[k] - drawsWere[k] : g_profParts[k] - partsWere[k];
				if (ms < 1.5f)
					continue;
				snprintf(part, sizeof(part), " %s%s %.1f", draw ? "draw " : "", draw ? kDraws[k] : kParts[k], ms);
				line += part;
			}
			if (g_profSaveMs - saveWas >= 1.5f)
			{
				snprintf(part, sizeof(part), " save %.1f", g_profSaveMs - saveWas);
				line += part;
			}
			logf("slow frame: %.1f ms (update %.1f, %.1f since the last began, memory back %.1f):%s", total,
				(float)(workEnd - now) * 1000.0f / kSysTickHz, between, retireMs, line.c_str());
		}
		frameWas = now;
		memcpy(partsWere, g_profParts, sizeof(partsWere));
		memcpy(drawsWere, g_profDraw, sizeof(drawsWere));
		saveWas = g_profSaveMs;
	}

	frames++;
	float statSecs = (float)(now - statTick) / kSysTickHz;
	if (statSecs >= 1.0f)
	{
		const u64 statsFrom = sysTick();
		session->fps = frames / statSecs;
		session->cpuMs = C3D_GetProcessingTime();
		session->gpuMs = C3D_GetDrawingTime();
		extern float g_profActorsMs, g_profWorldMs;
		extern int g_drawnBatches, g_culledBatches;
		const float* pp = g_profParts;
		// (ai is combatUpdate less the detection rays and the visual sweeps, which have their own parts)
		logf("profile per frame: update %.2fms (world %.2f player %.2f stream %.2f ai %.2f scripts %.2f other %.2f "
			"detect %.2f fx %.2f greet %.2f sound %.2f tail %.2f) actors drawn %.2fms, batches %d drawn %d culled, 3D %s",
			g_profWorldMs / frames, pp[PROF_WORLD] / frames, pp[PROF_PLAYER] / frames, pp[PROF_STREAM] / frames,
			(pp[PROF_AI] - pp[PROF_DETECT] - pp[PROF_FX]) / frames, pp[PROF_SCRIPTS] / frames, pp[PROF_OTHER] / frames,
			pp[PROF_DETECT] / frames, pp[PROF_FX] / frames, pp[PROF_GREET] / frames, pp[PROF_SOUND] / frames,
			pp[PROF_TAIL] / frames, g_profActorsMs / frames, g_drawnBatches, g_culledBatches, stereoOn ? "on" : "off");
		// (#33: the world update's parts, and a fixed sum timed on the main thread: the same work every second, so a
		// slower console or a busier main core shows there and not only in the game's own parts)
		{
			extern u64 g_worldPartUs[WORLD_PART_COUNT];
			extern u32 g_worldPoses, g_worldPosedActors;
			volatile float acc = 0.0f;
			const u64 c0 = sysTick();
			for (int i = 0; i < 1000; i++)
				acc = acc + sinf((float)i * 0.001f) * 0.5f;
			const u64 checkUs = sysTick() - c0;
			const float f = frames > 0 ? (float)frames : 1.0f;
			logf("profile world: weather %.2f choosing %.2f actors %.2f (posing %.2f: %.1f poses a frame, %.1f us each) doors %.2f "
				"the rest %.2f ms a frame; %.1f actors near; cpu check %llu us", g_worldPartUs[WORLD_PART_WEATHER] / 1000.0f / f,
				g_worldPartUs[WORLD_PART_CHOOSE] / 1000.0f / f, g_worldPartUs[WORLD_PART_ACTORS] / 1000.0f / f,
				g_worldPartUs[WORLD_PART_POSE] / 1000.0f / f, g_worldPoses / f,
				g_worldPoses ? (float)g_worldPartUs[WORLD_PART_POSE] / g_worldPoses : 0.0f, g_worldPartUs[WORLD_PART_DOORS] / 1000.0f / f,
				g_worldPartUs[WORLD_PART_REST] / 1000.0f / f, g_worldPosedActors / f, (unsigned long long)checkUs);
			for (auto& u : g_worldPartUs)
				u = 0;
			{
				const u64* sp = g_soundPartTicks;
				auto ms = [&](int k) { return (float)sp[k] * 1000.0f / kSysTickHz / f; };
				logf("profile sound: voices and mouths %.2f steps %.2f animation keys %.2f idle %.2f water and loops %.2f "
					"weather and music %.2f region %.2f mixer %.2f ms a frame", ms(SOUND_PART_VOICES), ms(SOUND_PART_STEPS),
					ms(SOUND_PART_ANIM), ms(SOUND_PART_IDLE), ms(SOUND_PART_LOOPS), ms(SOUND_PART_WEATHER), ms(SOUND_PART_REGION),
					ms(SOUND_PART_MIXER));
				for (auto& u : g_soundPartTicks)
					u = 0;
			}
			g_worldPoses = g_worldPosedActors = 0;
			// (#34, measurement only: the posing's people and creatures, drawn on screen the frame before or out of view;
			// near: those near enough to be posed, a frame)
			static const char* const kGroups[POSE_GROUP_COUNT] = { "people on screen", "people out of view",
				"creatures on screen", "creatures out of view" };
			std::string line;
			for (int g = 0; g < POSE_GROUP_COUNT; g++)
			{
				const PoseGroupCounts& c = g_poseGroups[g];
				char part[128];
				snprintf(part, sizeof(part), "%s%s %.1f near, %.1f poses %.2f ms (%.0f us each: clock %.0f, bones %.0f)", g ? "; " : "",
					kGroups[g], c.near / f, c.poses / f, c.us / 1000.0f / f, c.poses ? (float)c.us / c.poses : 0.0f,
					c.poses ? (float)c.clockUs / c.poses : 0.0f, c.poses ? (float)c.bonesUs / c.poses : 0.0f);
				line += part;
				g_poseGroups[g] = PoseGroupCounts();
			}
			logf("profile poses a frame: %s", line.c_str());
			// (#35, measurement only: the Motion setting's posing rates, and those the renderer drew that it didn't the
			// frame before: a second, their bones' age then, and how many had bones from an earlier frame than that one)
			const ViewEntryCounts& v = g_viewEntries;
			logf("profile poses: motion setting %d (%.0f, %.0f and %.0f a second: the %d most in view, the rest ahead, the rest); "
				"came into view %u times (%u not posed by the world yet), their bones %.0f ms old on average (most %u ms), %u of "
				"them from before that frame", g_picture.motion, g_profile.poseHz[0], g_profile.poseHz[1], g_profile.poseHz[2],
				g_profile.poseFull, v.came, v.unposed, v.came > v.unposed ? (float)v.ageMs / (v.came - v.unposed) : 0.0f, v.maxMs,
				v.notThisFrame);
			g_viewEntries = ViewEntryCounts();
			if (g_offscreenPoses)
			{
				const OffscreenPoseCounts& o = g_offscreenCounts;
				logf("offscreenposes: bones left behind %u times, worked out again a quarter of a second on %u times; brought up to "
					"the clock %u times before the view test, %u after it (none expected), %u for effects; %u checked for being left "
					"out wrongly, %u were (none expected)", o.left, o.refreshed, o.beforeView, o.afterView, o.forEffects, o.checked,
					o.wronglyHidden);
				g_offscreenCounts = OffscreenPoseCounts();
			}
		}
		logf("profile other: screens %.2f controls %.2f scene %.2f aim %.2f viewmodel %.2f gravity %.2f effects %.2f ms",
			pp[PROF_O_SCREENS] / frames, pp[PROF_O_CONTROLS] / frames, pp[PROF_O_SCENE] / frames, pp[PROF_O_AIM] / frames,
			pp[PROF_O_VIEWMODEL] / frames, pp[PROF_O_GRAVITY] / frames, pp[PROF_O_EFFECTS] / frames);
		const float* pd = g_profDraw;
		logf("profile draw: wait %.2f sky %.2f cull %.2f opaque %.2f distant %.2f layers %.2f actors %.2f blend %.2f "
			"extras %.2f hud %.2f bottom %.2f map %.2f ms, ui draws top %d bottom %d, "
			"calls disp %d rays %d floors %d steps %d objects %d, replay %d/%d, rays past a cell %d",
			pd[DRAWP_WAIT] / frames, pd[DRAWP_SKY] / frames, pd[DRAWP_CULL] / frames, pd[DRAWP_OPAQUE] / frames,
			pd[DRAWP_DISTANT] / frames, pd[DRAWP_LAYERS] / frames, g_profActorsMs / frames, pd[DRAWP_BLEND] / frames,
			pd[DRAWP_EXTRAS] / frames, pd[DRAWP_HUD] / frames, pd[DRAWP_BOTTOM] / frames, pd[DRAWP_MAP] / frames,
			uiPeakTop, uiPeakBottom, g_profCalls[PCALL_DISPOSITION] / frames, g_profCalls[PCALL_RAYS] / frames,
			g_profCalls[PCALL_FLOORS] / frames, g_profCalls[PCALL_STEPS] / frames, g_profCalls[PCALL_OBJECTS] / frames,
			g_replayCount, g_replayMissed, g_profCalls[PCALL_RAYS_PASSED] / frames);
		g_replayCount = g_replayMissed = 0;
		extern void hudPartsLog(float hudMs);
		hudPartsLog(pd[DRAWP_HUD] / frames);      // (the HUD's parts, when it was costly: mwgui/playhud.cpp)
		// (viewScale is the controller's, which moves in every mode; what is drawn is viewNow: #29's "40, full view" log
		// showed 60-300% here while it drew the whole view)
		// (#36: the view no longer closes in by itself, so the setting is the frame rate limit's: "40, full view" as before,
		// "60, full view" for none; a log before #36 can say "60, view adapts")
		{
			const int vm = session->viewMode;
			char setting[24];
			snprintf(setting, sizeof(setting), "%d, full view", g_picture.fpsCap >= 60 ? 60 : g_picture.fpsCap);
			logf("view distance %d%% (drawn %d%%, %s, limit %d, %s), frame work %.2fms, gpu work %u draws %u triangles a frame",
				(int)(session->viewScale * 100.0f), (int)(session->viewNow() * 100.0f),
				vm == Session::VIEW_AUTO ? "adapts" : vm == Session::VIEW_MAX ? "full" : vm == Session::VIEW_MIN ? "shortest" : "middle", g_picture.fpsCap,
				vm == Session::VIEW_AUTO ? "test, view adapts" : setting, session->workCost, secDraws / (frames ? frames : 1),
				secTris / (frames ? frames : 1));
		}
		{
			extern int g_distantSwaps, g_distantPartFrames, g_distantFrames;
			if (g_distantFrames)         // (outdoors, the distant land drawn: zeros too, so a log without the line is older)
				logf("distant: far cells swapped for their square %d times; a far cell drawn past the near view's end in %d of "
					"%d frames", g_distantSwaps, g_distantPartFrames, g_distantFrames);
			g_distantSwaps = g_distantPartFrames = g_distantFrames = 0;
		}
		secDraws = secTris = 0;
		g_profActorsMs = g_profWorldMs = 0.0f;
		for (auto& p : g_profParts)
			p = 0.0f;
		for (auto& p : g_profDraw)
			p = 0.0f;
		for (auto& c : g_profCalls)
			c = 0;
		uiPeakTop = uiPeakBottom = 0;
		extern int g_skippedDraws;
		// (mallinfo walks every block of the heap: some 10 ms of the Vita's 36 MB, a dropped frame each second. In play
		// its heap is measured once a minute; a scripted run, and the PC, every second)
		static int heapAge = 0;
		const bool walkHeap = !kOneScreen || session->autotest || heapAge == 59;
		heapAge = (heapAge + 1) % 60;
		const int heapUsedKb = (int)(heapUsedLately() / 1024);
		logf("fps %.1f cpu %.2fms gpu %.2fms linearFree %luKB heapUsed %dKB gpu commands peak %d%%%s",
			session->fps, session->cpuMs, session->gpuMs, gpuMemAvail() / 1024, heapUsedKb,
			(int)(cmdPeak * 100.0f), g_skippedDraws ? " (buffer full: draws skipped)" : "");
		cmdPeak = 0.0f;
		g_skippedDraws = 0;
		// The heap: the most used so far and, every few seconds, the biggest block left (fragmentation).
		// Never probed while a cell loads in the background: the probe briefly holds the biggest free
		// block (real allocations), and the streaming thread's own allocation then fails for nothing —
		// a spurious out-of-memory that purged far cells and churned the heap it was watching
		if (walkHeap)
			heapNote(heapInUse());      // (the arenas' spare room counted free, as the room checks count it)
		// The heap line at every walk (the Vita: once a minute, to follow memory through a long session, the distant block
		// with it); the biggest-block probe only every fifth, as before #30 (every 5 minutes on the Vita, 5 s on the PC):
		// it holds nearly all the free heap for a moment, and #30 had made it five times as often. Between probes the line
		// gives the last probe's answer and its age
		static int heapSecs = 4;         // (the first walk probes: a line from the first minute on)
		static size_t biggest = 0;
		static u64 biggestAt = 0;
		if (walkHeap && ++heapSecs >= 5 && !session->w.streamJob)
		{
			heapSecs = 0;
			biggest = heapLargestBlock();
			biggestAt = sysTimeMs();
		}
		if (walkHeap && (kOneScreen || heapSecs == 0) && biggestAt)
		{
			const auto mi = mallinfo();
			const unsigned ageS = (unsigned)((sysTimeMs() - biggestAt) / 1000);
			char age[32] = "";
			if (ageS > 1)
				snprintf(age, sizeof(age), " (probed %u s ago)", ageS);
			logf("heap: %dKB used, %uKB peak, %uKB in the biggest free block%s, %dKB in holes, %d objects in memory "
				"(%d slots), distant block %uKB", mi.uordblks / 1024, (unsigned)(heapHighWater() / 1024),
				(unsigned)(biggest / 1024), age, mi.fordblks / 1024, session->w.refsInMemory(), (int)session->w.refs.size(),
				(unsigned)(distantKeptBytes() / 1024));
			logf("threads: %d made so far, %d given no C library state at first", sysThreadsMade(), sysLibcStateRetries());
		}
		static int ioSecs = 0;
		if (++ioSecs >= 10)
		{
			ioSecs = 0;
			ioLogSummary();               // card reads by thread, and how busy each thread was (components/vfs/iostats.hpp)
			textureRereadLog(session->w.textures);      // textures read again after being let go (mwrender/objects.cpp)
		}
		uiCheckTheme();                   // the UI's textures still as loaded (a monitor)
		uiArtIdle();                      // pictures not shown for a while give their memory back
		frames = 0;
		statTick = now;
		logf("stats: %.1f ms to gather and log", (float)(sysTick() - statsFrom) * 1000.0f / kSysTickHz);
	}
	return true;
}

void Engine::shutdown()
{
	// Each step marked and timed, and the log left open to the last: a quit that hangs names its step in the
	// watchdog's line (log.txt and watchdog.txt) instead of ending the log at "exit"
	logf("exit");
	char exitTimes[256] = "";
	const char* stepName = nullptr;
	u64 exitStart = sysTimeMs(), stepStart = exitStart;
	auto exitStep = [&](const char* mark) {
		u64 now = sysTimeMs();
		size_t used = strlen(exitTimes);
		if (stepName)
			snprintf(exitTimes + used, sizeof(exitTimes) - used, "%s%s %llu", used ? ", " : "", stepName + 6, now - stepStart);
		stepName = mark;
		stepStart = now;
		MARK(mark);
	};
	exitStep("exit: data files check");
	Vfs::stopBackground();
	logf("threads: %d made this session, %d given no C library state at first", sysThreadsMade(), sysLibcStateRetries());
	exitStep("exit: sensors");
	gyroStop();
	// A background autosave still writing stops between blocks (the last good save stays); Save and quit wrote
	// synchronously before this, so the quit path never waits out a long card write here
	exitStep("exit: save writer");
	saveWriterStop();
	exitStep("exit: session shutdown");
	session->shutdown();
	exitStep("exit: session delete");
	delete session;
	// (the distant land outlives a session)
	exitStep("exit: distant land");
	distantFree();
	exitStep("exit: gamma");
	gammaExit();
	exitStep("exit: audio");
	audioExit();
	exitStep("exit: ui");
	uiExit();
	exitStep("exit: renderer");
	rendererExit();
	exitStep("exit: citro2d");
	C2D_Fini();
	exitStep("exit: citro3d");
	C3D_Fini();
	exitStep("exit: process");
	logf("exit: shut down in %llu ms (ms a step: %s)", sysTimeMs() - exitStart, exitTimes);
	platformDown();
}

int appMain()
{
	Engine engine;
	return engine.go();
}
