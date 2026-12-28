// The automatic benchmark (benchmark.hpp, TESTING.md)
#include "testdrive/benchmark.hpp"
#include "components/debug/debuglog.hpp"
#include "components/debug/logkeep.hpp"
#include "components/debug/measure.hpp"
#include "components/debug/testswitch.hpp"
#include "mwbase/session.hpp"
#include "platform/console.hpp"
#include "platform/pad.hpp"
#include "testdrive/autoinput.hpp"
#include "version.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

bool g_benchmarkAsked = false;
const char* const kBenchmarkStart = "\x02" "benchmark";

static const char* const kSetup = VITAWIND_BENCH_DIR "/setup.txt";
static const char* const kRoute = VITAWIND_BENCH_DIR "/route.txt";
static const char* const kCopy = VITAWIND_BENCH_DIR "/save.json";

// ---- a point of the route: walked to, or jumped to (a door, a teleport: a direct move, through the loading screen
// when it is another cell). An interior is named; outdoors the square under the point is the cell
struct RoutePoint
{
	bool jump = false;
	float pos[3] = {}, yaw = 0.0f;
	bool interior = false;
	std::string cell;          // (an interior's name)
};

static std::string encoded(const std::string& s)
{
	std::string out = s;
	std::replace(out.begin(), out.end(), ' ', '%');
	return out;
}
static std::string decoded(const std::string& s)
{
	std::string out = s;
	std::replace(out.begin(), out.end(), '%', ' ');
	return out;
}

static std::vector<RoutePoint> readRoute()
{
	std::vector<RoutePoint> out;
	FILE* f = fopen(kRoute, "r");
	if (!f)
		return out;
	char line[256], kind[8], where[8], cell[160];
	while (fgets(line, sizeof(line), f))
	{
		RoutePoint p;
		cell[0] = 0;
		const int n = sscanf(line, "%7s %f %f %f %f %7s %159s", kind, &p.pos[0], &p.pos[1], &p.pos[2], &p.yaw, where, cell);
		if (n < 4)
			continue;
		p.jump = strcmp(kind, "walk") != 0;
		p.interior = n >= 6 && strcmp(where, "in") == 0;
		p.cell = n >= 7 ? decoded(cell) : "";
		out.push_back(p);
	}
	fclose(f);
	return out;
}

std::string benchmarkSave()
{
	char line[256] = "";
	if (FILE* f = fopen(kSetup, "r"))
	{
		if (!fgets(line, sizeof(line), f))
			line[0] = 0;
		fclose(f);
	}
	std::string s = line;
	while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
		s.pop_back();
	return s.compare(0, 5, "save ") == 0 ? s.substr(5) : "";
}

void benchmarkSetSave(const std::string& path)
{
	mkdir(VITAWIND_BENCH_DIR, 0777);
	if (FILE* f = fopen(kSetup, "w"))
	{
		fprintf(f, "save %s\n", path.c_str());
		fclose(f);
	}
}

int benchmarkRoutePoints()
{
	return (int)readRoute().size();
}

// ---- recording
static bool s_recording = false;
static std::vector<RoutePoint> s_rec;
static float s_recClock = 0.0f, s_lastFeet[3] = {};
static int s_lastCell = -1;

bool benchmarkRecording() { return s_recording; }

static RoutePoint here(Session& s, bool jump)
{
	World& w = s.w;
	RoutePoint p;
	p.jump = jump;
	memcpy(p.pos, w.player.feet, sizeof(p.pos));
	p.yaw = w.player.yaw;
	p.interior = w.current >= 0 && w.cells[w.current].interior;
	if (p.interior)
		p.cell = w.cells[w.current].name.str();
	return p;
}

void benchmarkRecordToggle(Session& s)
{
	if (!s_recording)
	{
		s_rec.clear();
		s_rec.push_back(here(s, true));          // (where it starts: the run goes there first if the save isn't there)
		memcpy(s_lastFeet, s.w.player.feet, sizeof(s_lastFeet));
		s_lastCell = s.w.current;
		s_recClock = 0.0f;
		s_recording = true;
		logf("benchmark: recording the route from %s", s.w.cellName().c_str());
		s.notify("Recording the route. Walk it, then Options > Testing > Stop recording.");
		return;
	}
	s_recording = false;
	s_rec.push_back(here(s, false));
	mkdir(VITAWIND_BENCH_DIR, 0777);
	if (FILE* f = fopen(kRoute, "w"))
	{
		for (const RoutePoint& p : s_rec)
			fprintf(f, "%s %.0f %.0f %.0f %.3f %s %s\n", p.jump ? "jump" : "walk", p.pos[0], p.pos[1], p.pos[2], p.yaw,
				p.interior ? "in" : "out", p.interior ? encoded(p.cell).c_str() : "-");
		fclose(f);
	}
	logf("benchmark: route recorded, %d points (%s)", (int)s_rec.size(), kRoute);
	s.notify("Route recorded: " + std::to_string(s_rec.size()) + " points.");
}

void benchmarkRecordTick(Session& s)
{
	if (!s_recording)
		return;
	World& w = s.w;
	s_recClock += s.frameDt;
	if (s_recClock < 0.25f)
		return;
	s_recClock = 0.0f;
	const float* f = w.player.feet;
	const float jx = f[0] - s_lastFeet[0], jy = f[1] - s_lastFeet[1];
	// (another cell, or farther than a run covers in a quarter of a second: a door or a teleport)
	const bool jumped = w.current != s_lastCell && (w.cells[w.current].interior || (s_lastCell >= 0 && w.cells[s_lastCell].interior))
		? true : jx * jx + jy * jy > 900.0f * 900.0f;
	memcpy(s_lastFeet, f, sizeof(s_lastFeet));
	s_lastCell = w.current;
	if (jumped)
	{
		s_rec.push_back(here(s, true));
		logf("benchmark: route: a jump to %s", w.cellName().c_str());
		return;
	}
	const RoutePoint& last = s_rec.back();
	const float dx = f[0] - last.pos[0], dy = f[1] - last.pos[1], dz = f[2] - last.pos[2];
	// (a point every 160 units: the replay follows the line between them, so a bend is kept)
	if (dx * dx + dy * dy + dz * dz > 160.0f * 160.0f && s_rec.size() < 4000)
		s_rec.push_back(here(s, false));
}

// ---- the run
static std::vector<RoutePoint> s_route;
struct Pass
{
	std::string name;
	int fps = 40;
	bool quiet = false;
	int loadMs = -1;
	std::vector<float> frames;
	int skipped = 0;
	bool open = false;
	// (the route's walk, for comparing runs like for like: how much of its length was skipped past, how often it was held
	// up, and whether it reached the end)
	bool walking = false, reachedEnd = false;
	int heldUp = 0;
	float skippedLength = 0.0f;
};
static std::vector<Pass> s_passes;

// The walked part of the route's length (its doors and teleports left out)
static float routeLength()
{
	float n = 0.0f;
	for (size_t i = 1; i < s_route.size(); i++)
		if (!s_route[i].jump)
			n += hypotf(s_route[i].pos[0] - s_route[i - 1].pos[0], s_route[i].pos[1] - s_route[i - 1].pos[1]);
	return n;
}

static u64 s_loadAsked = 0;
static int s_loadMs = -1;           // (the engine's own measure of the load: benchmarkLoadTook)
static bool s_done = false, s_shown = false;
static std::string s_saveName;

std::string benchmarkBegin()
{
	const std::string from = benchmarkSave();
	s_route = readRoute();
	if (from.empty() || s_route.size() < 2)
	{
		logf("benchmark: not started: %s", from.empty() ? "no save chosen" : "no route recorded");
		return "";
	}
	FILE* in = fopen(from.c_str(), "rb");
	if (!in)
	{
		logf("benchmark: not started: %s can't be read", from.c_str());
		return "";
	}
	mkdir(VITAWIND_BENCH_DIR, 0777);
	FILE* out = fopen(kCopy, "wb");
	bool ok = out != nullptr;
	static char buf[64 * 1024];
	size_t n, bytes = 0;
	while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0)
	{
		ok = fwrite(buf, 1, n, out) == n;
		bytes += n;
	}
	fclose(in);
	if (out)
		fclose(out);
	if (!ok)
	{
		logf("benchmark: not started: the copy of %s couldn't be written", from.c_str());
		remove(kCopy);
		return "";
	}
	s_saveName = from.substr(from.find_last_of('/') + 1);
	g_benchmarkGuard = true;
	logf("mark: benchmark begins: %s copied to %s (%u KB), the route %d points; your saves and settings.txt are not written "
		"until the game closes", from.c_str(), kCopy, (unsigned)(bytes / 1024), (int)s_route.size());
	return kCopy;
}

void benchmarkSteps(ScriptedSteps& out)
{
	out.lines.clear();
	auto step = [&](float secs, const std::string& tokens) {
		char line[512];
		snprintf(line, sizeof(line), "%.1f 0 0 0 0 %s", secs, tokens.c_str());
		out.lines.push_back(line);
	};
	// (#38 fix: the route is followed by the benchmark's own steering, benchmarkSteer, along the recorded line. The
	// scripted tests' WALKTO planned its own way over the cells' path grid, stopped at every point and turned on the spot,
	// and jumped or warped when it judged itself stuck: the user saw it leave the route and "stutter around". The step
	// lasts until the route's end, at most 15 minutes)
	auto walk = [&]() { step(900.0f, "BENCH:follow"); };
	// (the dice, the hour and the weather set again at each pass: a load reads the copy's). A walking pass: to the route's
	// start, 6 s standing for what that brought in, then timed from there to the route's end
	const std::string same = "+GOD+SEED:38+HOUR:12";
	auto walkingPass = [&](const char* name, int fps, bool checks) {
		step(1.0f, std::string("BENCH:pass:") + name + ":" + std::to_string(fps) + ":" + (checks ? "on" : "off") + same);
		step(3.0f, "BENCH:jump:0");
		step(6.0f, "BENCH:wait");
		step(0.1f, "BENCH:time");
		walk();
		step(0.1f, "BENCH:end");
	};
	walkingPass("40", 40, true);
	step(0.5f, "BENCH:reload");
	walkingPass("40-checks-off", 40, false);
	step(0.5f, "BENCH:reload");
	walkingPass("30", 30, true);
	// a load of the same save again (what's kept in memory through a load), then a move far along the route (another cell's
	// loading screen when it has one): each timed from the load, the 15 s after it, standing
	step(0.5f, "BENCH:reload");
	step(0.1f, "BENCH:pass:reload:40:on" + same);
	step(0.1f, "BENCH:time");
	step(15.0f, "BENCH:wait");
	step(0.1f, "BENCH:end");
	step(0.5f, "BENCH:elsewhere");
	step(0.1f, "BENCH:pass:load-elsewhere:40:on" + same);
	step(0.1f, "BENCH:time");
	step(15.0f, "BENCH:wait");
	step(0.1f, "BENCH:end");
	step(1.0f, "BENCH:done");
}

// The benchmark's own picture: Very high (300 / 300 / 300, Smoothest), Far detail off, the full view, at this limit. In
// memory only: settings.txt is not written while it runs
static void benchmarkPicture(Session& s, int fps)
{
	g_picture.view = 300, g_picture.detail = 300, g_picture.people = 300, g_picture.motion = 2;
	pictureShareOf(g_picture);
	g_picture.scenery = 0;
	g_picture.fpsCap = fps;
	pictureApply();
	s.viewMode = Session::VIEW_MAX;
	s.viewScale = s.viewDrawn = g_profile.viewScaleMax;
}

static void teleportTo(Session& s, const RoutePoint& p)
{
	World& w = s.w;
	const int cell = p.interior ? w.cellIndex(p.cell) : w.gridCell((int)floorf(p.pos[0] / 8192.0f), (int)floorf(p.pos[1] / 8192.0f));
	if (cell < 0)
	{
		logf("benchmark: no cell %s for a jump: left where it is", p.interior ? p.cell.c_str() : "outside");
		return;
	}
	s.teleportPlayer(cell, p.pos, p.yaw);
}

static float percentile(std::vector<float> v, float q)
{
	if (v.empty())
		return 0.0f;
	std::sort(v.begin(), v.end());
	return v[std::min(v.size() - 1, (size_t)(q * (v.size() - 1)))];
}

static std::string passLine(const Pass& p)
{
	float secs = 0.0f;
	int pauses = 0;
	for (float f : p.frames)
		secs += f / 1000.0f, pauses += f > 100.0f;
	const float fps = secs > 0.0f ? p.frames.size() / secs : 0.0f, low = percentile(p.frames, 0.99f);
	char line[384], load[32] = "", route[160] = "";
	if (p.loadMs >= 0)
		snprintf(load, sizeof(load), ", load %.1f s", p.loadMs / 1000.0f);
	// (a walking pass: how faithfully the route was followed. A pass that skipped part of it, was held up repeatedly or
	// didn't reach the end walked a different route: the report tool and its reader compare it with care, not as equal)
	if (p.walking)
	{
		const float length = routeLength();
		const int walked = length > 0.0f ? (int)roundf(100.0f * fmaxf(0.0f, 1.0f - p.skippedLength / length)) : 100;
		const bool like = p.reachedEnd && p.skipped == 0 && p.heldUp <= 2;
		snprintf(route, sizeof(route), "; route walked %d%%, held up %d, skipped %d%s%s", walked, p.heldUp, p.skipped,
			p.reachedEnd ? "" : ", did not reach the end", like ? "" : " (NOT LIKE FOR LIKE: compare with care)");
	}
	snprintf(line, sizeof(line), "%s: %.1f fps, 1%% low %.0f fps, middle frame %.1f ms, %d pauses over 0.1 s, %.0f s timed%s%s%s",
		p.name.c_str(), fps, low > 0.0f ? 1000.0f / low : 0.0f, percentile(p.frames, 0.5f), pauses, secs, load,
		p.quiet ? ", checks off" : "", route);
	return line;
}

// ---- following the route (benchmarkSteer): the stick held forward, the view turned smoothly toward the next point of
// the recorded line (a point passed within 180 units, so the line's bends are kept without stopping at each), a door or a
// teleport taken as recorded. No headway for 2.5 s: a jump; again: moved on to the next point (counted as skipped)
static bool s_follow = false, s_followEnded = false;
static size_t s_leg = 1;
static float s_followClock = 0.0f, s_stuckClock = 0.0f, s_stuckAt[3] = {};
static int s_stuckTries = 0;

static void followStart(Session& s)
{
	if (!s_passes.empty())
		s_passes.back().walking = true;
	s_follow = s_route.size() >= 2;
	s_followEnded = !s_follow;
	s_leg = 1;
	s_followClock = s_stuckClock = 0.0f;
	s_stuckTries = 0;
	memcpy(s_stuckAt, s.w.player.feet, sizeof(s_stuckAt));
}

static void followDone(const char* how)
{
	if (!s_passes.empty() && strcmp(how, "walked to its end") == 0)
		s_passes.back().reachedEnd = true;
	s_follow = false;
	s_followEnded = true;
	logf("benchmark: route %s after %.0f s", how, s_followClock);
}

bool benchmarkFollowEnded()
{
	const bool e = s_followEnded;
	s_followEnded = false;
	return e;
}

void benchmarkSteer(Session& s, PlayerInput& in, u32& down, float dt)
{
	if (!s_follow || !g_benchmarkGuard || s_done)
		return;
	Player& p = s.w.player;
	s_followClock += dt;
	// (#38 fix) A message box, a menu or a conversation stops the player as it does in play (Session::menuOpen): the
	// scripted tests' walk clicked boxes away, and this follower at first didn't, so a box that came up at the start (a
	// script's message, a crime noticed) held the character still for the whole pass. Clicked away and closed as a player
	// would, said in the log; the time isn't counted as being held up
	if (!s.messages.empty())
	{
		static bool pressA = false;
		if (!pressA)
		{
			logf("benchmark: a message in the way, clicked away: \"%.60s\"", s.messages.front().text.c_str());
			down |= KEY_A;
		}
		pressA = !pressA;                // (A on one frame, let go the next)
		s_stuckClock = 0.0f;
		memcpy(s_stuckAt, p.feet, sizeof(s_stuckAt));
		return;
	}
	if (s.screen != SCR_NONE || s.dlg.open)
	{
		logf("benchmark: a %s open in the way: closed", s.dlg.open ? "conversation" : "menu");
		s.closeScreen();
		s_stuckClock = 0.0f;
		memcpy(s_stuckAt, p.feet, sizeof(s_stuckAt));
		return;
	}
	// what else stops a player's stick, said once every 5 s (the follower's hold-up then moves on as below)
	static float whyClock = 0.0f;
	whyClock -= dt;
	if (whyClock <= 0.0f && (!s.w.controlsEnabled || s.w.effectTotal(45) > 0.0f || p.loadSpeed <= 0.0f))
	{
		logf("benchmark: the character can't move: %s", !s.w.controlsEnabled ? "a script turned the controls off"
			: s.w.effectTotal(45) > 0.0f ? "paralysed" : "carrying too much");
		whyClock = 5.0f;
	}
	// (a line every 10 s: where the follow is, for the log's reader)
	static float statusClock = 0.0f;
	static float statusAt[2] = {};
	statusClock += dt;
	if (statusClock >= 10.0f)
	{
		logf("benchmark: following, point %zu of %zu, moved %.0f in 10 s", s_leg, s_route.size(),
			hypotf(p.feet[0] - statusAt[0], p.feet[1] - statusAt[1]));
		statusClock = 0.0f;
		statusAt[0] = p.feet[0], statusAt[1] = p.feet[1];
	}
	if (s_followClock > 890.0f)
	{
		followDone("cut short (15 minutes)");
		return;
	}
	// a door or a teleport, as recorded: there at once (the loading screen when it's another cell)
	if (s_leg < s_route.size() && s_route[s_leg].jump)
	{
		teleportTo(s, s_route[s_leg]);
		s_leg++;
		s_stuckClock = 0.0f;
		s_stuckTries = 0;
		memcpy(s_stuckAt, s_route[s_leg - 1].pos, sizeof(s_stuckAt));
		return;
	}
	// points close by are passed (the next one aimed at: no stop at each)
	while (s_leg < s_route.size() && !s_route[s_leg].jump)
	{
		const float dx = s_route[s_leg].pos[0] - p.feet[0], dy = s_route[s_leg].pos[1] - p.feet[1];
		if (dx * dx + dy * dy > 180.0f * 180.0f)
			break;
		s_leg++;
	}
	if (s_leg >= s_route.size())
	{
		followDone("walked to its end");
		return;
	}
	if (s_route[s_leg].jump)
		return;                    // (taken next frame)
	const RoutePoint& to = s_route[s_leg];
	const float dx = to.pos[0] - p.feet[0], dy = to.pos[1] - p.feet[1];
	// turned toward it at up to 4 radians a second, as a thumb on the stick would (a snap at each point read as a stutter);
	// slower forward while facing well away from it, so a sharp bend is turned, not run wide
	float turn = remainderf(atan2f(dx, dy) - p.yaw, 6.2831853f);
	const float most = 4.0f * dt;
	p.yaw += fmaxf(-most, fminf(most, turn));
	p.pitch = 0.0f;
	if (p.swimming && fabsf(to.pos[2] - p.feet[2]) > 60.0f)
		p.pitch = fmaxf(-0.9f, fminf(0.9f, atan2f(to.pos[2] - p.feet[2], fmaxf(hypotf(dx, dy), 1.0f))));
	in.moveX = 0.0f;
	in.moveY = fabsf(turn) > 1.2f ? 0.3f : 1.0f;
	// no headway: a jump first (a step, a crate's edge), then on to the next point
	s_stuckClock += dt;
	if (s_stuckClock >= 2.5f)
	{
		const float mx = p.feet[0] - s_stuckAt[0], my = p.feet[1] - s_stuckAt[1];
		if (mx * mx + my * my < 80.0f * 80.0f)
		{
			if (++s_stuckTries == 1)
			{
				in.jump = true;
				logf("benchmark: held up at %.0f %.0f %.0f: a jump", p.feet[0], p.feet[1], p.feet[2]);
				if (!s_passes.empty())
					s_passes.back().heldUp++;
			}
			else
			{
				logf("benchmark: held up at %.0f %.0f %.0f: moved on to the route's next point", p.feet[0], p.feet[1], p.feet[2]);
				if (!s_passes.empty())
				{
					s_passes.back().skipped++;
					s_passes.back().skippedLength += hypotf(to.pos[0] - p.feet[0], to.pos[1] - p.feet[1]);
				}
				teleportTo(s, to);
				s_leg++;
				s_stuckTries = 0;
			}
		}
		else
			s_stuckTries = 0;
		s_stuckClock = 0.0f;
		memcpy(s_stuckAt, p.feet, sizeof(s_stuckAt));
	}
}

static void showResults(Session& s, bool stopped)
{
	if (s_done)
		return;
	s_done = true;
	g_measureQuiet = false;
	if (!s_passes.empty() && s_passes.back().open)
	{
		s_passes.back().open = false;
		logf("benchmark: %s", passLine(s_passes.back()).c_str());
	}
	std::string text = std::string(stopped ? "Benchmark stopped early" : "Benchmark finished") + " (" + s_saveName + ", build " +
		std::to_string(kVitaWindBuild) + ", switches: " + testSwitchSummary() + ").\n";
	for (const Pass& p : s_passes)
		text += passLine(p) + "\n";
	text += "\nThe results are in the log and in the benchmark folder: Pack logs on the Testing page puts them in the file "
		"to send. The game closes now; your saves and settings are as they were.";
	const std::string path = std::string(VITAWIND_BENCH_DIR "/results-") + logLaunchName() + ".txt";
	if (FILE* f = fopen(path.c_str(), "w"))
	{
		fputs(text.c_str(), f);
		fclose(f);
	}
	s_follow = false;
	logf("mark: benchmark %s; results in %s", stopped ? "stopped early (Start)" : "done", path.c_str());
	s.messages.clear();
	s.messageBox(text, { "Close the game" });
	s_shown = true;
}

void benchmarkStop(Session& s)
{
	if (g_benchmarkGuard && !s_done)
		showResults(s, true);
}

bool benchmarkHandsBack() { return g_benchmarkGuard && s_done; }

std::optional<bool> benchmarkOp(Session& s, const std::vector<std::string>& a)
{
	if (a[0] != "BENCH" || a.size() < 2)
		return std::nullopt;
	World& w = s.w;
	const std::string& what = a[1];
	if (what == "pass" && a.size() >= 5)
	{
		Pass p;
		p.name = a[2];
		p.fps = atoi(a[3].c_str());
		p.quiet = a[4] == "off";
		p.loadMs = s_loadMs;
		s_loadAsked = 0;
		s_loadMs = -1;
		benchmarkPicture(s, p.fps);
		w.setWeatherHere(0);
		g_measureQuiet = p.quiet;
		logf("mark: benchmark pass %s (limit %d%s)%s", p.name.c_str(), p.fps, p.quiet ? ", the always-on checks off" : "",
			p.loadMs >= 0 ? (", its load took " + std::to_string(p.loadMs) + " ms").c_str() : "");
		s_passes.push_back(p);
		return true;
	}
	if (what == "wait")
		return true;
	if (what == "time")
	{
		if (!s_passes.empty())
			s_passes.back().open = true;
		return true;
	}
	if (what == "follow")
	{
		followStart(s);
		return true;
	}
	if (what == "jump" && a.size() >= 3)
	{
		const size_t i = (size_t)atoi(a[2].c_str());
		if (i < s_route.size())
			teleportTo(s, s_route[i]);
		return true;
	}
	if (what == "reload" || what == "elsewhere")
	{
		if (!s_passes.empty())
			s_passes.back().open = false;
		s_loadAsked = sysTimeMs();
		if (what == "reload")
		{
			s.reloadPath = kCopy;
			s.wantReload = true;
		}
		else
		{
			// the route's point farthest from where it stands, another cell if it has one
			size_t far = s_route.size() - 1;
			float best = -1.0f;
			for (size_t i = 0; i < s_route.size(); i++)
			{
				const float dx = s_route[i].pos[0] - w.player.feet[0], dy = s_route[i].pos[1] - w.player.feet[1];
				const float d = dx * dx + dy * dy + (s_route[i].interior != (w.current >= 0 && w.cells[w.current].interior) ? 1e12f : 0.0f);
				if (d > best)
					best = d, far = i;
			}
			teleportTo(s, s_route[far]);
		}
		return true;
	}
	if (what == "end")
	{
		if (!s_passes.empty())
		{
			s_passes.back().open = false;
			logf("benchmark: %s", passLine(s_passes.back()).c_str());
		}
		g_measureQuiet = false;
		return true;
	}
	if (what == "done")
	{
		showResults(s, false);
		return true;
	}
	return true;
}

void benchmarkFrame(Session& s, float frameMs)
{
	if (!g_benchmarkGuard)
		return;
	// no button is pressed while it runs: the Vita kept from going to sleep or dimming its screen (the user had to touch
	// it), each second until the game closes. Only under the benchmark: play keeps the console's own timers
	static u64 awakeAt = 0;
	if (sysTimeMs() - awakeAt >= 1000)
	{
		sysStayAwake();
		awakeAt = sysTimeMs();
	}
	if (!s_passes.empty())
	{
		Pass& p = s_passes.back();
		if (p.open && !s_done && !s.menuOpen())
			p.frames.push_back(frameMs);
	}
	// the results read and closed: the game closes (the next start is an ordinary one; nothing of the player's written)
	if (s_shown && s.messages.empty())
		s.wantQuit = true;
}

void benchmarkLoadTook(int ms)
{
	if (g_benchmarkGuard && s_loadAsked)
		s_loadMs = std::max(s_loadMs, ms);
}

void benchmarkLegFailed(const char* why)
{
	if (g_benchmarkGuard)
		logf("benchmark: a leg the walk gave up on (%s): the next one starts from here", why);
}
