#include "mwbase/momentnote.hpp"
#include "components/debug/debuglog.hpp"
#include "components/debug/logkeep.hpp"
#include "components/debug/measure.hpp"
#include "components/debug/notestamp.hpp"
#include "components/debug/testswitch.hpp"
#include "mwbase/session.hpp"
#include "mwrender/screenshotmanager.hpp"
#include "platform/sys.hpp"
#include "platform/textinput.hpp"
#include "version.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <vector>

std::string clipDescribe(World& w, int ri);      // (mwworld/scene.cpp)

static const char* const kNotes = "ux0:data/vitawind/notes";
static int s_wanted = 0;

void noteAsk()
{
	s_wanted = 3;          // (frames: the menu gone from the screen before the picture is read)
}

static unsigned long long notesBytes(int* count)
{
	unsigned long long n = 0;
	*count = 0;
	if (DIR* d = opendir(kNotes))
	{
		while (dirent* e = readdir(d))
		{
			struct stat st;
			const std::string p = std::string(kNotes) + "/" + e->d_name;
			if (e->d_name[0] != '.' && stat(p.c_str(), &st) == 0)
			{
				n += (unsigned long long)st.st_size;
				*count += strstr(e->d_name, "_note-") != nullptr && strstr(e->d_name, ".txt") != nullptr;
			}
		}
		closedir(d);
	}
	return n;
}

// The note's file and picture (base: where, without .txt / .bmp). -1: the file couldn't be written; else whether the
// picture was saved. Measured as the note's cost: the time the player then takes to type isn't
static int writeNote(Session& s, char* base, size_t baseSize)
{
	MeasureScope cost(MEASURE_NOTE);
	World& w = s.w;
	mkdir(kNotes, 0777);
	int had = 0;
	const unsigned long long bytes = notesBytes(&had);
	int num = had + 1;
	struct stat st;
	do
		snprintf(base, baseSize, "%s/%s_note-%02d", kNotes, logLaunchName(), num++);
	while (stat((std::string(base) + ".txt").c_str(), &st) == 0 && num < 1000);
	const u64 t0 = sysTimeMs();
	const bool roomForPicture = bytes < 50ull * 1024 * 1024;
	const bool picture = roomForPicture && screenshotSaveLast((std::string(base) + ".bmp").c_str());
	const u64 pictureMs = sysTimeMs() - t0;
	FILE* f = fopen((std::string(base) + ".txt").c_str(), "w");
	if (!f)
	{
		logf("note: FAILED, %s.txt couldn't be written", base);
		s.notify("The note couldn't be written to the memory card.");
		return -1;
	}
	const Player& p = w.player;
	fprintf(f, "Note this moment: build %d, launch %s, switches: %s\n", kVitaWindBuild, logLaunchName(), testSwitchSummary());
	fprintf(f, "picture: %s\n", picture ? (std::string(base) + ".bmp").c_str() : roomForPicture ? "none (couldn't be read)"
		: "none (the notes folder is past 50 MB: Pack logs, then delete old notes)");
	fprintf(f, "where: %s (%s), feet %.0f %.0f %.0f, facing %.0f degrees, %s\n", w.cellName().c_str(),
		w.current >= 0 && w.cells[w.current].interior ? "inside" : "outside", p.feet[0], p.feet[1], p.feet[2],
		p.yaw * 57.2958f, p.swimming ? "swimming" : p.onGround ? "on the ground" : "in the air");
	fprintf(f, "time: day hour %.2f, weather %d, play time %.0f s\n", fmodf(w.gameHour, 24.0f), w.weatherNow, w.time);
	fprintf(f, "picture settings: view %d%%, small things %d%%, people %d%%, movement %d, far detail %d, limit %d, view drawn %.2f of %.2f\n",
		g_picture.view, g_picture.detail, g_picture.people, g_picture.motion, g_picture.scenery, g_picture.fpsCap, s.viewDrawn,
		g_profile.viewScaleMax);
	// the last 10 s of frames: their rate, the slowest, those over 50 ms
	static float frames[640];
	const int nf = measureRecentFrames(frames, 640);
	float sum = 0.0f, worst = 0.0f;
	int slow = 0;
	for (int i = 0; i < nf; i++)
		sum += frames[i], worst = std::max(worst, frames[i]), slow += frames[i] > 50.0f;
	fprintf(f, "frames, last %.1f s: %d frames, %.1f a second, slowest %.0f ms, %d over 50 ms\n", sum / 1000.0f, nf,
		sum > 0.0f ? nf * 1000.0f / sum : 0.0f, worst, slow);
	fprintf(f, "frame times (ms, oldest first):");
	for (int i = 0; i < nf; i++)
		fprintf(f, "%s%.0f", i % 40 ? " " : "\n  ", frames[i]);
	fprintf(f, "\n");
	// who is near: the nearest 24 within 3000 units, how far, their health, and how each stands (the clipping check's look)
	std::vector<std::pair<float, int>> near;
	for (int ri = 0; ri < (int)w.refs.size(); ri++)
	{
		const Ref& r = w.refs[ri];
		if (r.actor < 0 || !r.enabled || !w.active(ri))
			continue;
		const float dx = r.pos[0] - p.feet[0], dy = r.pos[1] - p.feet[1], dz = r.pos[2] - p.feet[2];
		const float d = sqrtf(dx * dx + dy * dy + dz * dz);
		if (d < 3000.0f)
			near.push_back({ d, ri });
	}
	std::sort(near.begin(), near.end());
	fprintf(f, "near you (%d within 3000 units):\n", (int)near.size());
	for (size_t k = 0; k < near.size() && k < 24; k++)
	{
		const Ref& r = w.refs[near[k].second];
		const ActorDef& def = w.game.actors[r.actor];
		const std::string how = r.dead ? "" : clipDescribe(w, near[k].second);
		fprintf(f, "  %s (%s) %.0f away at %.0f %.0f %.0f, health %.0f/%.0f%s%s%s%s\n", r.id.c_str(), def.creature ? "creature" : "person",
			near[k].first, r.pos[0], r.pos[1], r.pos[2], r.health, r.healthMax, r.dead ? ", dead" : "", r.falling ? ", falling" : "",
			how.empty() ? "" : ", looks wrong:", how.c_str());
	}
	// the log's last lines
	static char lines[64][kLogRecentLen];
	const int nl = logRecent(lines, 64);
	fprintf(f, "the log's last %d lines:\n", nl);
	for (int i = 0; i < nl; i++)
		fprintf(f, "  %s\n", lines[i]);
	fclose(f);
	logf("mark: note %s (picture %s, %llu ms; %d near you)", base, picture ? "saved" : "none", (unsigned long long)pictureMs,
		(int)near.size());
	return picture ? 1 : 0;
}

static void takeNote(Session& s)
{
	char base[160];
	const int picture = writeNote(s, base, sizeof(base));
	if (picture < 0)
		return;
	// What was noticed, in the player's words (optional). (#42) Seen first: the file's second line and across the top of
	// the picture. At the end of the file, under the log's 64 lines, it was missed. (The watchdog's lines name the wait)
	MARK("note: the keyboard, waiting for your words");
	char said[256] = "";
	const bool typed = textInput(said, sizeof(said), "What did you notice? (optional)", "", TEXT_INPUT_NORMAL, 200, false) && said[0];
	MARK("note: written");
	noteFileSaid((std::string(base) + ".txt").c_str(), typed ? said : "");
	if (typed)
	{
		if (picture > 0 && !noteStampPicture((std::string(base) + ".bmp").c_str(), said))
			logf("note: your words couldn't be written on the picture");
		logf("mark: note says: %s", said);
	}
	s.notify("Noted. Options > Testing > Pack logs puts it in the file to send.");
}

void noteTick(Session& s)
{
	if (s_wanted <= 0 || s.menuOpen() || !s.messages.empty())
		return;
	if (--s_wanted == 0)
		takeNote(s);
}
