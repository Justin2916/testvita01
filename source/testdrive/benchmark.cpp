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
	// (#38 fix) when, seconds from the recording's start (the time in menus and message boxes left out), and the view's
	// pitch: a route recorded with them is replayed at the player's own pace and view. -1: an older route (points only)
	float t = -1.0f, pitch = 0.0f;
	// (#38 fix) the levitation's magnitude at that moment (0: on foot): the user's route levitated from the Vivec temple
	// onto Baar Dau with an enchanted staff, and the replay, which cast nothing, stayed below and fell behind
	float lev = 0.0f;
};

// A spell or a magic item the player cast while recording, at its moment ("cast <t> <what>" lines: what is the Magic
// screen's choice, a spell's id or "item:" and the item's): the replay casts it then, as the player did
struct RouteCast
{
	float t = 0.0f;
	std::string what;
};
static std::vector<RouteCast> s_routeCasts;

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
	s_routeCasts.clear();
	char line[256], kind[8], where[8], cell[160];
	while (fgets(line, sizeof(line), f))
	{
		RoutePoint p;
		cell[0] = 0;
		if (strncmp(line, "cast ", 5) == 0)
		{
			RouteCast c;
			if (sscanf(line, "cast %f %159s", &c.t, cell) == 2)
			{
				c.what = decoded(cell);
				s_routeCasts.push_back(c);
			}
			continue;
		}
		const int n = sscanf(line, "%7s %f %f %f %f %7s %159s %f %f %f", kind, &p.pos[0], &p.pos[1], &p.pos[2], &p.yaw, where, cell,
			&p.t, &p.pitch, &p.lev);
		if (n < 4)
			continue;
		p.jump = strcmp(kind, "walk") != 0;
		p.interior = n >= 6 && strcmp(where, "in") == 0;
		p.cell = n >= 7 && strcmp(cell, "-") != 0 ? decoded(cell) : "";
		if (n < 8)
			p.t = -1.0f;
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
static std::vector<RouteCast> s_recCasts;
static float s_recClock = 0.0f, s_recTime = 0.0f, s_lastFeet[3] = {};
static int s_lastCell = -1;

bool benchmarkRecording() { return s_recording; }

static RoutePoint here(Session& s, bool jump)
{
	World& w = s.w;
	RoutePoint p;
	p.jump = jump;
	memcpy(p.pos, w.player.feet, sizeof(p.pos));
	p.yaw = w.player.yaw;
	p.pitch = w.player.pitch;
	p.t = s_recTime;
	p.lev = w.player.levitate;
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
		s_recCasts.clear();
		s_recTime = 0.0f;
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
			fprintf(f, "%s %.0f %.0f %.0f %.3f %s %s %.2f %.3f %.0f\n", p.jump ? "jump" : "walk", p.pos[0], p.pos[1], p.pos[2], p.yaw,
				p.interior ? "in" : "out", p.interior ? encoded(p.cell).c_str() : "-", p.t, p.pitch, p.lev);
		for (const RouteCast& c : s_recCasts)
			fprintf(f, "cast %.2f %s\n", c.t, encoded(c.what).c_str());
		fclose(f);
	}
	logf("benchmark: route recorded, %d points and %d casts (%s)", (int)s_rec.size(), (int)s_recCasts.size(), kRoute);
	s.notify("Route recorded: " + std::to_string(s_rec.size()) + " points.");
}

void benchmarkNoteCast(const std::string& what)
{
	if (!s_recording || what.empty())
		return;
	s_recCasts.push_back({ s_recTime, what });
	logf("benchmark: route: a cast of %s at %.1f s", what.c_str(), s_recTime);
}

void benchmarkRecordTick(Session& s)
{
	if (!s_recording)
		return;
	World& w = s.w;
	// (#38 fix: the player's pace and view, four times a second, standing still included: the time in a menu or a message
	// box isn't counted, as the replay opens none: the Mazed Band's inventory and its question took 2 s of the user's route)
	if (s.menuOpen())
		return;
	s_recClock += s.frameDt;
	s_recTime += s.frameDt;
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
	// (14 minutes at most: the replay's step lasts 15)
	if (s_rec.size() < 3360)
		s_rec.push_back(here(s, false));
	else if (s_rec.size() == 3360)
	{
		s_rec.push_back(here(s, false));
		logf("benchmark: the route is 14 minutes long: the rest isn't recorded");
	}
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

static int s_partsTotal = 0;           // (the passes, for the on-screen "Benchmark 2 of 4" line)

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
	// (#38 fix: the pass with the always-on checks off is left out: the user's first full run measured their cost at
	// 0.12% of the frames' time, and a route walked at the player's pace takes minutes; BENCH:pass:<name>:<fps>:off still
	// runs one)
	walkingPass("40", 40, true);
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
	s_partsTotal = 0;
	for (const std::string& l : out.lines)
		s_partsTotal += l.find("BENCH:pass:") != std::string::npos;
}

// The benchmark's own picture: Very high (300 / 300 / 300, Smoothest), Far detail one cell further (#38 fix: as the user
// plays; it was off, and the user saw the far land come in at full detail later than in play), the full view, at this
// limit. In memory only: settings.txt is not written while it runs
static void benchmarkPicture(Session& s, int fps)
{
	g_picture.view = 300, g_picture.detail = 300, g_picture.people = 300, g_picture.motion = 2;
	pictureShareOf(g_picture);
	g_picture.scenery = 1;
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
	// (#39: the average frame time, not #38's middle one: a run of slow frames among quick ones moves it, as it moves the fps)
	snprintf(line, sizeof(line), "%s: %.1f fps, 1%% low %.0f fps, average frame %.1f ms, %d pauses over 0.1 s, %.0f s timed%s%s%s",
		p.name.c_str(), fps, low > 0.0f ? 1000.0f / low : 0.0f, p.frames.empty() ? 0.0f : 1000.0f * secs / p.frames.size(), pauses, secs, load,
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
static bool s_timed = false;          // (the route has its times: replayed at the player's pace and view)
static float s_replayT = 0.0f;        // (where in the route's time the replay is)

static void followStart(Session& s)
{
	s_timed = s_route.size() >= 2;
	for (const RoutePoint& r : s_route)
		s_timed = s_timed && r.t >= 0.0f;
	s_replayT = 0.0f;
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
	logf("benchmark: route %s after %.0f s%s", how, s_followClock, s_timed ? " (at the recorded pace)" : " (an older route: at a run)");
}

// ---- the timed replay (#38 fix). The user saw the first follower turn suddenly at each point and run the route in 71 s
// that they had walked in about 4 minutes, a 30 s stop outside the temple included. A route recorded with its times is
// played back as it was walked: the view turned as the player turned it (a smooth curve through the moments recorded,
// four a second), the character steered to be where the player was at that moment, a little ahead, by the stick
// forward and sideways as the player's thumb would (so standing where they stood, walking where they walked), a door
// or a teleport taken at its moment. Points are followed in order, so a stair's flights above and below play no part

static float unwrapNear(float a, float near)
{
	return near + remainderf(a - near, 6.2831853f);
}

// The route at a moment: a Catmull-Rom curve through the walked points around it (a jump ends the curve: the side
// toward it holds its end), the yaw unwrapped along it. The segment k (route[k] to route[k+1]) is returned
static size_t routeAt(float T, float pos[3], float& yaw, float& pitch)
{
	const size_t n = s_route.size();
	// (from the last answer on: the replay's moments only move forward, two a frame)
	static size_t hint = 0;
	size_t k = hint < n && s_route[hint].t <= T ? hint : 0;
	while (k + 1 < n && s_route[k + 1].t <= T)
		k++;
	if (k + 1 >= n || s_route[k + 1].jump)
	{
		memcpy(pos, s_route[k].pos, sizeof(float) * 3);
		yaw = s_route[k].yaw, pitch = s_route[k].pitch;
		hint = k;
		return k;
	}
	hint = k;
	const RoutePoint& p1 = s_route[k];
	const RoutePoint& p2 = s_route[k + 1];
	const RoutePoint& p0 = k > 0 && !p1.jump ? s_route[k - 1] : p1;
	const RoutePoint& p3 = k + 2 < n && !s_route[k + 2].jump ? s_route[k + 2] : p2;
	const float span = fmaxf(p2.t - p1.t, 0.01f);
	const float u = fminf(1.0f, fmaxf(0.0f, (T - p1.t) / span)), u2 = u * u, u3 = u2 * u;
	auto cr = [&](float a, float b, float c, float d) {
		return 0.5f * (2.0f * b + (c - a) * u + (2.0f * a - 5.0f * b + 4.0f * c - d) * u2 + (3.0f * b - a - 3.0f * c + d) * u3);
	};
	for (int i = 0; i < 3; i++)
		pos[i] = cr(p0.pos[i], p1.pos[i], p2.pos[i], p3.pos[i]);
	const float y1 = p1.yaw, y0 = unwrapNear(p0.yaw, y1), y2 = unwrapNear(p2.yaw, y1), y3 = unwrapNear(p3.yaw, y2);
	yaw = cr(y0, y1, y2, y3);
	pitch = p1.pitch + (p2.pitch - p1.pitch) * u;
	return k;
}

static void steerTimed(Session& s, PlayerInput& in, float dt)
{
	Player& p = s.w.player;
	const float before = s_replayT;
	s_replayT += dt;
	if (s_replayT >= s_route.back().t)
	{
		followDone("walked to its end");
		return;
	}
	// a door or a teleport whose moment came: taken (the loading screen when it's another cell)
	for (size_t i = 1; i < s_route.size(); i++)
		if (s_route[i].jump && s_route[i].t > before && s_route[i].t <= s_replayT)
		{
			teleportTo(s, s_route[i]);
			s_leg = i + 1;
			s_stuckClock = 0.0f;
			s_stuckTries = 0;
			memcpy(s_stuckAt, s_route[i].pos, sizeof(s_stuckAt));
			return;
		}
	// a cast whose moment came: the same choice on the Magic screen, cast as the player cast it (its magicka or charge
	// paid, its animation played; it lands for sure under the benchmark: Session::finishCast)
	for (const RouteCast& c : s_routeCasts)
		if (c.t > before && c.t <= s_replayT)
		{
			logf("benchmark: casting %s, as the route did at %.1f s", c.what.c_str(), c.t);
			s.w.stats.selectedSpell = c.what;
			s.castSpell();
		}
	float now[3], ahead[3], yaw, pitch, y2, p2;
	s_leg = routeAt(s_replayT, now, yaw, pitch) + 1;
	routeAt(s_replayT + 0.3f, ahead, y2, p2);
	// Levitating where the player levitated. A cast above gives it; when that didn't (a potion, a scroll read in a menu,
	// a route recorded without its casts), a second after the moment the levitation is given as the player had it, for as
	// long as the route has it, and said in the log once
	{
		const RoutePoint& here = s_route[s_leg - 1];
		World& w = s.w;
		static float without = 0.0f;
		static bool said = false;
		float ours = 0.0f;
		for (ActiveEffect& e : w.effects)
			if (e.effect == 10 && e.source == "benchmark")
				ours += e.magnitude;
		if (here.lev > 0.0f && w.effectTotal(10) - ours <= 0.0f)
		{
			without += dt;
			if (without > 1.0f)
			{
				bool found = false;
				for (ActiveEffect& e : w.effects)
					if (e.effect == 10 && e.source == "benchmark")
						e.remaining = 0.5f, e.magnitude = here.lev, found = true;
				if (!found)
				{
					ActiveEffect a = {};
					a.effect = 10, a.attribute = a.skill = -1;
					a.magnitude = here.lev, a.remaining = 0.5f;
					a.source = "benchmark";
					w.effects.push_back(a);
				}
				if (!said)
					logf("benchmark: the route levitates here (%.0f) and the replay didn't: given it", here.lev);
				said = true;
			}
		}
		else
			without = 0.0f;
	}
	// the view as the player had it, eased toward it (a frame's step at most a quarter of the way, so a teleport's or a
	// load's jump in the view is turned, not snapped)
	const float want = unwrapNear(yaw, p.yaw);
	p.yaw += (want - p.yaw) * fminf(1.0f, dt * 12.0f);
	p.pitch += (pitch - p.pitch) * fminf(1.0f, dt * 12.0f);
	// the stick: toward where the player was 0.3 s from now, at the speed that gets there by then, in the view's own
	// directions (forward and sideways), as long as a full push at most. Within 12 units: standing
	const float vx = (ahead[0] - p.feet[0]) / 0.3f, vy = (ahead[1] - p.feet[1]) / 0.3f;
	const float run = fmaxf(p.runSpeed * fmaxf(p.loadSpeed, 0.1f), 50.0f);
	const float sy = sinf(p.yaw), cy = cosf(p.yaw);
	float fwd = (vx * sy + vy * cy) / run, side = (vx * cy - vy * sy) / run;
	const float len = hypotf(fwd, side);
	if (len > 1.0f)
		fwd /= len, side /= len;
	if (hypotf(ahead[0] - p.feet[0], ahead[1] - p.feet[1]) < 12.0f)
		fwd = side = 0.0f;
	in.moveY = fwd;
	in.moveX = side;
	// levitating: up or down (the jump and sneak buttons, as the player rises and sinks) to be at the height the player was
	if (p.levitate > 0.0f)
	{
		const float dz = ahead[2] - p.feet[2] - (in.moveY * sinf(p.pitch) * p.flySpeed * 0.3f);
		in.up = dz > 40.0f;
		in.down = dz < -40.0f;
	}
	// fallen behind where the player was (the height counts past a flight of stairs: below the player's levitation on
	// the ground is behind), and no headway for 2.5 s: a jump first; still: there (counted as skipped)
	const float rise = fmaxf(0.0f, fabsf(now[2] - p.feet[2]) - 150.0f);
	const float behind = sqrtf((now[0] - p.feet[0]) * (now[0] - p.feet[0]) + (now[1] - p.feet[1]) * (now[1] - p.feet[1]) + rise * rise);
	s_stuckClock += dt;
	if (s_stuckClock >= 2.5f)
	{
		const float mx = p.feet[0] - s_stuckAt[0], my = p.feet[1] - s_stuckAt[1];
		if (behind > 150.0f && mx * mx + my * my < 60.0f * 60.0f)
		{
			if (++s_stuckTries == 1)
			{
				in.jump = true;
				logf("benchmark: held up at %.0f %.0f %.0f, %.0f behind the route: a jump", p.feet[0], p.feet[1], p.feet[2], behind);
				if (!s_passes.empty())
					s_passes.back().heldUp++;
			}
			else
			{
				logf("benchmark: held up at %.0f %.0f %.0f: moved on to where the route is (%.0f away)", p.feet[0], p.feet[1],
					p.feet[2], behind);
				if (!s_passes.empty())
				{
					s_passes.back().skipped++;
					s_passes.back().skippedLength += behind;
				}
				RoutePoint at = s_route[s_leg - 1];
				memcpy(at.pos, now, sizeof(now));
				at.yaw = p.yaw;
				teleportTo(s, at);
				s_stuckTries = 0;
			}
		}
		else
			s_stuckTries = 0;
		s_stuckClock = 0.0f;
		memcpy(s_stuckAt, p.feet, sizeof(s_stuckAt));
	}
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
		logf("benchmark: following, point %d of %d (%.0f s in), at %.0f %.0f %.0f, moved %.0f in 10 s", (int)s_leg,
			(int)s_route.size(), s_replayT, p.feet[0], p.feet[1], p.feet[2], hypotf(p.feet[0] - statusAt[0], p.feet[1] - statusAt[1]));
		statusClock = 0.0f;
		statusAt[0] = p.feet[0], statusAt[1] = p.feet[1];
	}
	if (s_followClock > 890.0f)
	{
		followDone("cut short (15 minutes)");
		return;
	}
	if (s_timed)
	{
		steerTimed(s, in, dt);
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
		// (#38 fix: and at about its height: on the Vivec temple's switchback stairs a point a flight above or below was
		// "passed" by the map's distance alone, and the walk cut toward a later one into the wall, held up 4 times a pass)
		if (dx * dx + dy * dy > 180.0f * 180.0f || fabsf(s_route[s_leg].pos[2] - p.feet[2]) > 120.0f)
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

// (#38) The picture the benchmark plays at, said with its results: runs at other settings aren't compared as equal
static std::string settingsLine()
{
	char t[160];
	snprintf(t, sizeof(t), "view %d%%, detail %d%%, people %d%%, movement %d, far detail %d, full view", g_picture.view,
		g_picture.detail, g_picture.people, g_picture.motion, g_picture.scenery);
	return t;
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
		std::to_string(kVitaWindBuild) + ", switches: " + testSwitchSummary() + ").\nSettings: " + settingsLine() + ".\n";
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
		if (s_passes.empty())
			logf("benchmark: settings: %s", settingsLine().c_str());
		w.setWeatherHere(0);
		g_measureQuiet = p.quiet;
		logf("mark: benchmark pass %s (limit %d%s)%s", p.name.c_str(), p.fps, p.quiet ? ", the always-on checks off" : "",
			p.loadMs >= 0 ? (", its load took " + std::to_string(p.loadMs) + " ms").c_str() : "");
		s_passes.push_back(p);
		// (#38 fix: said on screen, which part this is: the user took the reload's 15 s standing still and the far load's
		// jump into the temple for a fault. A notice, not a box: nothing stops for it)
		const std::string what = p.name == "reload" ? "reload test, standing 15 s"
			: p.name == "load-elsewhere" ? "far-load test, standing 15 s"
			: "your route at " + std::to_string(p.fps) + " fps" + (p.quiet ? ", checks off" : "");
		s.notify("Benchmark " + std::to_string(s_passes.size()) + " of " + std::to_string(std::max(s_partsTotal, (int)s_passes.size()))
			+ ": " + what);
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
