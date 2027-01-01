#include "components/debug/measure.hpp"
#include "mwgui/savegamedialog.hpp"
#include "mwstate/omwsave.hpp"
#include "platform/pad.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <cmath>
#include "components/debug/debuglog.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwbase/session.hpp"
#include <array>
#include <map>
#include <functional>
#include <tex3ds.h>
#include <citro2d.h>
#include <cstdlib>
#include <malloc.h>

static std::string formatTime(u64 ms)
{
	if (ms == 0)
		return "";
	// sysTimeMs counts from 1900-01-01; time_t from 1970-01-01
	time_t t = (time_t)(ms / 1000 - 2208988800ULL);
	struct tm* tm = gmtime(&t);
	char buf[32];
	strftime(buf, sizeof(buf), "%d %b %Y %H:%M", tm);
	return buf;
}

s64 g_saveClockShiftMs = 0;
std::string g_lastSavePath;
SaveInfo g_lastSaveInfo;
// One past the highest save count on the card, known once savesList has read the saves (0: not read yet)
static u32 g_nextOrder = 0;
// The saves as savesList last read them, kept as the game writes and deletes them: on the console each save's file
// checked and its .meta opened took a moment on the card, and the Saves screen read them all at every opening. Read
// once (the title screen lists them at boot), then the list here. Files changed on the card behind the game's back
// (over FTP) show at the next start
static std::vector<SaveInfo> s_saveCache;
static std::string s_saveCacheDir;
static bool s_saveCacheOk = false;
int g_saveListReads = 0, g_saveMetaReads = 0;

static bool readInfo(const std::string& path, SaveInfo& out, bool listed = false);
static void parseMeta(char* line, SaveInfo& out);
// The player's saves' details in one file, so listing them reads it and the folder's names instead of opening a .meta
// a save (with hundreds of saves, as many file opens on the card): a line a save written, "<file>\t<its .meta line>",
// and "-\t<file>" a save deleted, the later line winning. A save it doesn't know (an older build's, or one copied
// onto the card) is read from its .meta; then, or once it holds many more lines than saves, it is written again whole.
// The .meta files are still written beside the saves (older builds read them)
static const char* const kSaveIndex = "ux0:data/vitawind/saves/index.txt";

static std::string fileOf(const std::string& path)
{
	return path.substr(path.find_last_of('/') + 1);
}

// (the autosave's writes since the start, and the one that was only a game brought from OpenMW)
static u32 s_autosaveWrites = 0, s_importWrite = 0;

static void appendIndex(const std::string& line)
{
	if (g_benchmarkGuard)                // (#38: the player's list of saves is left as it was)
		return;
	if (FILE* f = fopen(kSaveIndex, "a"))
	{
		fputs(line.c_str(), f);
		fclose(f);
	}
}
static std::vector<std::string> jsonFiles(const std::string& dir);

void writeSaveMeta(const char* savePath, const std::string& name, const std::string& place, int level, u64 timeMs)
{
	timeMs += g_saveClockShiftMs;
	// The save's count, one past the highest of the player's saves: the list is ordered by it, as the console's clock
	// can be reset or set back (a save made then sorted below older ones by its time). Taken from the list already
	// read, as every directory read on the card right after the save's write took seconds on the console; the saves
	// are read once only when nothing has listed them yet (a test's SAVE with the Saves screen never opened)
	u32 order = 0;
	if (strcmp(savePath, kAutosavePath) == 0)
		s_autosaveWrites++;
	else
	{
		g_lastSavePath = savePath;
		if (g_nextOrder == 0)
		{
			for (auto& p : jsonFiles(kSaveDir))
			{
				SaveInfo s;
				if (p != savePath && readInfo(p, s) && s.order > order)
					order = s.order;
			}
			g_nextOrder = order + 1;
		}
		order = g_nextOrder++;
		SaveInfo& s = g_lastSaveInfo;
		s = SaveInfo();
		s.path = savePath;
		s.title = name == place ? name : name + " - " + place;
		s.name = name;
		s.place = place;
		s.level = level;
		s.time = timeMs;
		s.order = order;
		s.detail = "Level " + std::to_string(level) + ", " + formatTime(timeMs);
	}
	char line[320];
	snprintf(line, sizeof(line), "%s\t%s\t%d\t%llu\t%lu\n", name.c_str(), place.c_str(), level, timeMs, (unsigned long)order);
	std::string meta = std::string(savePath) + ".meta";
	if (FILE* f = fopen(meta.c_str(), "w"))
	{
		fputs(line, f);
		fclose(f);
	}
	if (order)
		appendIndex(fileOf(savePath) + "\t" + line);
	// the kept list as a fresh read would now find it: the save at the top of the player's own, the autosave first
	if (!s_saveCacheOk)
		return;
	s_saveCache.erase(std::remove_if(s_saveCache.begin(), s_saveCache.end(),
		[&](const SaveInfo& s) { return s.path == savePath; }), s_saveCache.end());
	if (order)
	{
		addSaveToList(s_saveCache);
		return;
	}
	SaveInfo a;
	a.path = savePath;
	a.autosave = true;
	a.title = name == place ? name : name + " - " + place;
	a.name = name;
	a.place = place;
	a.level = level;
	a.time = timeMs;
	a.detail = "Autosave, Level " + std::to_string(level) + ", " + formatTime(timeMs);
	s_saveCache.insert(s_saveCache.begin(), a);
}

void addSaveToList(std::vector<SaveInfo>& list)
{
	// (a save made over another: its old row goes, the new one goes to the top)
	list.erase(std::remove_if(list.begin(), list.end(), [](const SaveInfo& s) { return s.path == g_lastSaveInfo.path; }), list.end());
	// newest of the player's own saves: right after the autosave row when there is one
	size_t at = 0;
	while (at < list.size() && list[at].autosave)
		at++;
	list.insert(list.begin() + at, g_lastSaveInfo);
}

// listed: the file came from the folder's own listing (no check that it is there: one card access less a save)
static bool readInfo(const std::string& path, SaveInfo& out, bool listed)
{
	saveWriterDrain();                 // an autosave still on its way to the card: whole before its header is read
	struct stat st;
	if (!listed && stat(path.c_str(), &st) != 0)
		return false;
	out.path = path;
	out.title = path.substr(path.find_last_of('/') + 1);
	g_saveMetaReads++;
	FILE* f = fopen((path + ".meta").c_str(), "r");
	if (!f)
		return true;
	char line[256] = {};
	if (fgets(line, sizeof(line), f))
		parseMeta(line, out);
	fclose(f);
	return true;
}

// A .meta line (name, place, level, time, save count, tab-separated) into the save's row
static void parseMeta(char* line, SaveInfo& out)
{
	line[strcspn(line, "\r\n")] = 0;
	char* fields[5] = {};
	int n = 0;
	for (char* p = line; n < 5; n++)
	{
		fields[n] = p;
		char* tab = strchr(p, '\t');
		if (!tab)
		{
			n++;
			break;
		}
		*tab = 0;
		p = tab + 1;
	}
	if (n >= 2)
	{
		out.title = strcmp(fields[0], fields[1]) == 0 ? fields[0] : std::string(fields[0]) + " - " + fields[1];
		out.name = fields[0];
		out.place = fields[1];
	}
	if (n >= 3)
	{
		out.detail = std::string("Level ") + fields[2];
		out.level = atoi(fields[2]);
	}
	if (n >= 4)
		out.time = strtoull(fields[3], nullptr, 10);
	if (n >= 5)
		out.order = strtoul(fields[4], nullptr, 10);
}

static std::vector<std::string> jsonFiles(const std::string& dir)
{
	std::vector<std::string> out;
	DIR* d = opendir(dir.c_str());
	if (!d)
		return out;
	while (struct dirent* e = readdir(d))
	{
		std::string name = e->d_name;
		if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0)
			out.push_back(dir + "/" + name);
	}
	closedir(d);
	return out;
}

std::vector<SaveInfo> savesList(const char* dataDir)
{
	if (s_saveCacheOk && s_saveCacheDir == dataDir)
		return s_saveCache;
	g_saveListReads++;
	std::vector<SaveInfo> out, mine, bundled;
	SaveInfo info;
	if (readInfo(kAutosavePath, info))
	{
		info.autosave = true;
		info.detail = "Autosave" + (info.detail.empty() ? "" : ", " + info.detail);
		out.push_back(info);
	}
	std::map<std::string, std::string> index;
	int indexLines = 0;
	if (FILE* f = fopen(kSaveIndex, "r"))
	{
		char line[400];
		while (fgets(line, sizeof(line), f))
		{
			line[strcspn(line, "\r\n")] = 0;
			char* tab = strchr(line, '\t');
			if (!tab)
				continue;
			*tab = 0;
			indexLines++;
			if (strcmp(line, "-") == 0)
				index.erase(tab + 1);
			else
				index[line] = tab + 1;
		}
		fclose(f);
	}
	size_t known = 0;
	bool learned = false;
	for (auto& p : jsonFiles(kSaveDir))
	{
		SaveInfo s;
		auto it = index.find(fileOf(p));
		if (it != index.end())
		{
			s.path = p;
			s.title = it->first;
			std::string line = it->second;
			parseMeta(&line[0], s);
			mine.push_back(s);
			known++;
		}
		else if (readInfo(p, s, true))
		{
			mine.push_back(s);
			learned = learned || !s.name.empty();
		}
	}
	// (written again whole: saves it lacked, saves gone from the card, or many lines over the saves it lists)
	if (learned || index.size() > known || indexLines > (int)known + 32)
		if (FILE* f = fopen(kSaveIndex, "w"))
		{
			for (const SaveInfo& s : mine)
				if (!s.name.empty())
					fprintf(f, "%s\t%s\t%s\t%d\t%llu\t%lu\n", fileOf(s.path).c_str(), s.name.c_str(), s.place.c_str(),
						s.level, s.time, (unsigned long)s.order);
			fclose(f);
		}
	// Newest first: by the save count, then (older saves without one) by the time they were made
	std::sort(mine.begin(), mine.end(), [](const SaveInfo& a, const SaveInfo& b) {
		return a.order != b.order ? a.order > b.order : a.time > b.time;
	});
	g_nextOrder = (mine.empty() ? 0 : mine[0].order) + 1;
	for (auto& p : jsonFiles(std::string(dataDir) + "/saves"))
	{
		SaveInfo s;
		if (readInfo(p, s, true))
		{
			s.bundled = true;
			s.detail = "Starting point" + (s.detail.empty() ? "" : ", " + s.detail);
			s.time = 0;
			bundled.push_back(s);
		}
	}
	// The OpenMW port's, newest first: each one's head says whose it is. Read once: nobody writes them while this runs, and
	// the heads of 27 took the Vita 0.6 s each time the list was made again, after every save
	static std::vector<SaveInfo> openmw;
	static bool openmwRead = false;
	for (auto& p : openmwRead ? std::vector<std::string>() : omwSaves())
	{
		OmwHead h;
		if (!omwHead(p, h))
			continue;
		SaveInfo s;
		s.path = p;
		s.bundled = s.openmw = true;
		s.name = h.name;
		s.place = h.place;
		s.title = h.place.empty() ? h.name : h.name + " - " + h.place;
		s.level = h.level;
		s.time = h.time;
		s.detail = "OpenMW, Level " + std::to_string(h.level) + ", " + formatTime(h.time);
		openmw.push_back(s);
	}
	openmwRead = true;
	std::sort(openmw.begin(), openmw.end(), [](const SaveInfo& a, const SaveInfo& b) { return a.time > b.time; });
	for (auto& s : mine)
		if (s.time)
			s.detail += ", " + formatTime(s.time);
	if (!out.empty() && out[0].time)
		out[0].detail += ", " + formatTime(out[0].time);
	out.insert(out.end(), mine.begin(), mine.end());
	out.insert(out.end(), openmw.begin(), openmw.end());
	out.insert(out.end(), bundled.begin(), bundled.end());
	s_saveCache = out;
	s_saveCacheDir = dataDir;
	s_saveCacheOk = true;
	return out;
}

void forgetSavesList()
{
	s_saveCacheOk = false;
}

// A save deleted: gone from the kept list as well
static void forgetSave(const std::string& path)
{
	s_saveCache.erase(std::remove_if(s_saveCache.begin(), s_saveCache.end(),
		[&](const SaveInfo& s) { return s.path == path; }), s_saveCache.end());
}

std::string saveNewPath()
{
	mkdir("ux0:data", 0777);
	mkdir("ux0:data/vitawind", 0777);
	mkdir(kSaveDir, 0777);
	// the first number free: past those the kept list holds without asking the card (one check, of that one)
	for (int i = 1; i < 1000; i++)
	{
		char path[96];
		snprintf(path, sizeof(path), "%s/save_%03d.json", kSaveDir, i);
		if (s_saveCacheOk && std::any_of(s_saveCache.begin(), s_saveCache.end(), [&](const SaveInfo& s) { return s.path == path; }))
			continue;
		if (saveWriterHolds(path))
			continue;                      // (a New save still on its way to the card: its number is taken)
		struct stat st;
		if (stat(path, &st) != 0)
			return path;
	}
	return std::string(kSaveDir) + "/save_999.json";
}

void autosaveIsImport()
{
	s_importWrite = s_autosaveWrites + 1;
}

bool keepAutosave(const char* dataDir)
{
	SaveInfo a;
	if (!readInfo(kAutosavePath, a) || (s_importWrite && s_autosaveWrites == s_importWrite))
		return true;                       // (none to keep)
	for (const SaveInfo& s : savesList(dataDir))
		if (!s.autosave && !s.bundled && s.time && s.time == a.time && s.name == a.name)
			return true;
	const std::string to = saveNewPath();
	struct stat st;
	if (stat(to.c_str(), &st) == 0)
		return false;                      // (every number taken: nothing is written over)
	FILE *in = fopen(kAutosavePath, "rb"), *out = in ? fopen(to.c_str(), "wb") : nullptr;
	bool ok = in && out;
	std::vector<char> buf(64 * 1024);
	for (size_t n; ok && (n = fread(buf.data(), 1, buf.size(), in)) > 0;)
		ok = fwrite(buf.data(), 1, n, out) == n;
	ok = ok && !ferror(in);
	if (in)
		fclose(in);
	if (out && fclose(out) != 0)
		ok = false;
	if (!ok)
	{
		if (out)
			remove(to.c_str());
		logf("save: the autosave couldn't be copied to %s", to.c_str());
		return false;
	}
	writeSaveMeta(to.c_str(), a.name, a.place, a.level, a.time - g_saveClockShiftMs);
	logf("save: the autosave (%s) kept as %s", a.title.c_str(), to.c_str());
	return true;
}

void saveRow(const std::vector<SaveInfo>& saves, size_t i, std::string& left, std::string& right)
{
	const SaveInfo& s = saves[i];
	bool names = false;               // (one character's saves: its name on every row says nothing)
	for (const SaveInfo& o : saves)
		names = names || (!o.name.empty() && !s.name.empty() && o.name != s.name);
	left = s.place.empty() ? s.title : names ? s.name + " - " + s.place : s.place;
	if (s.autosave)
		left = "Autosave: " + left;
	else if (s.openmw)
		left = "OpenMW: " + left;
	else if (s.bundled)
		left = "Starting point: " + left;
	right.clear();
	if (s.level > 0)
		right = "Lv " + std::to_string(s.level);
	if (s.time && (!s.bundled || s.openmw))
	{
		time_t t = (time_t)(s.time / 1000 - 2208988800ULL);
		const struct tm* tm = gmtime(&t);
		char buf[32] = {};
		if (tm)              // month / day and the hour: "10/18 13:18"
			snprintf(buf, sizeof(buf), "%d/%d %02d:%02d", tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min);
		right += (right.empty() ? "" : "  ") + std::string(buf);
	}
}

int uiSaveList(UiList& list, const std::vector<SaveInfo>& saves, float x, float y, float w, float h, bool keys)
{
	std::vector<std::string> rows, right;
	for (size_t i = 0; i < saves.size(); i++)
	{
		rows.emplace_back();
		right.emplace_back();
		saveRow(saves, i, rows.back(), right.back());
	}
	return uiList(list, x, y, w, h, rows, 0.45f, keys, &right);
}

std::vector<std::string> saveCharacters(const std::vector<SaveInfo>& saves)
{
	std::vector<std::string> names;
	for (const SaveInfo& s : saves)
		if (!s.name.empty() && std::find(names.begin(), names.end(), s.name) == names.end())
			names.push_back(s.name);
	return names;
}

std::vector<int> saveFiltered(const SaveFilter& f, const std::vector<SaveInfo>& saves)
{
	std::vector<int> at;
	for (size_t i = 0; i < saves.size(); i++)
		if (f.name.empty() || saves[i].name == f.name)
			at.push_back((int)i);
	return at;
}

static std::string savesCount(int n)
{
	return std::to_string(n) + (n == 1 ? " save" : " saves");
}

bool uiSaveFilter(SaveFilter& f, UiList& rows, const std::vector<SaveInfo>& saves, float y, float h, bool keys)
{
	std::vector<std::string> names = saveCharacters(saves);
	if (!f.name.empty() && std::find(names.begin(), names.end(), f.name) == names.end())
		f.name.clear();
	if (!f.picking)
	{
		bool hit = uiButton(4, y, 312, h, "Character: " + (f.name.empty() ? std::string("All") : f.name));
		if (keys && (hit || (uiIn().down & KEY_Y)))
		{
			f.picking = true;
			f.list = UiList();
			auto at = std::find(names.begin(), names.end(), f.name);
			f.list.selected = f.name.empty() || at == names.end() ? 0 : 1 + (int)(at - names.begin());
		}
		return false;
	}
	// All first, then each character, the one saved last first; how many saves each has on the right
	std::vector<std::string> labels = { "All characters" }, right = { savesCount((int)saves.size()) };
	for (const std::string& n : names)
	{
		labels.push_back(n);
		right.push_back(savesCount((int)std::count_if(saves.begin(), saves.end(),
			[&](const SaveInfo& s) { return s.name == n; })));
	}
	uiRect(4, 24, 312, 180, C2D_Color32(0, 0, 0, 255));
	uiPanel(4, 24, 312, 180);
	uiText(10, 28, 0.5f, col::header, "Show the saves of");
	int pick = uiList(f.list, 8, 46, 304, 154, labels, 0.5f, true, &right);
	bool back = uiButton(4, 208, 312, 28, "Back");      // (not lit: A chooses the lit row)
	if (pick >= 0 && pick < (int)labels.size())
	{
		std::string was = f.name;
		f.name = pick == 0 ? "" : names[pick - 1];
		if (f.name != was)
			rows = UiList();
		f.picking = false;
		logf("saves: showing %s", f.name.empty() ? "every character's saves" : ("the saves of " + f.name).c_str());
	}
	else if (back || (uiIn().down & KEY_B))
		f.picking = false;
	return true;
}

// Save a new game or load any save (autosave, your saves, bundled starting points)
bool deleteSaveFiles(const SaveInfo& s)
{
	// (not one that came with the game, nor one the writer still has on its way to the card)
	if (s.bundled || s.path.empty() || saveWriterHolds(s.path))
	{
		logf("saves: not deleted %s (%s)", s.path.c_str(), s.bundled ? "it came with the game" : "it is still being written");
		return false;
	}
	remove(s.path.c_str());
	remove((s.path + ".meta").c_str());
	logf("saves: deleted %s", s.path.c_str());
	forgetSave(s.path);
	appendIndex("-\t" + fileOf(s.path) + "\n");
	return true;
}

void Session::deleteSave(int at)
{
	if (!deleteSaveFiles(saveList[at]))
	{
		notify("That save can't be deleted now.");
		return;
	}
	saveList = savesList(dataDir);        // (the selection is kept within the list next frame)
	notify("Save deleted.");
}

bool Session::makeSave(const std::string& over)
{
	// (over a save: the same path. The writer writes the new one to <path>.tmp and renames it over the old only once it
	// is whole, so a save cut short leaves the old one as it was)
	std::string path = over.empty() ? saveNewPath() : over;
	if (!over.empty())
		logf("saves: saving over %s", path.c_str());
	// (built here, packed and written by the writer thread as the autosaves are: the Saves screen held for 1.7 s in
	// #28's log; it joins the list, and says "Game saved.", once on the card: pollSaveWriter)
	const SaveOutcome out = w.saveGame(path.c_str(), false, true, true);
	if (out == SAVE_QUEUED)
	{
		lastSaveMs = sysTimeMs();
		return true;
	}
	if (out != SAVE_WRITTEN)
		return false;
	lastSaveMs = sysTimeMs();
	notify("Game saved.");
	addSaveToList(saveList);
	// (the list shows the save just made: on another character's saves it goes to this one's)
	if (!saveFilter.name.empty() && saveFilter.name != g_lastSaveInfo.name)
		saveFilter.name = g_lastSaveInfo.name;
	return true;
}

void Session::drawSaves()
{
	if (wideScreen())
	{
		drawWideSaves();
		return;
	}
	header("Saves");
	// (the list of characters, while it is open, takes the screen)
	if (uiSaveFilter(saveFilter, list, saveList, 24, 22, !deletingSave))
		return;
	std::vector<int> shownAt = saveFiltered(saveFilter, saveList);
	std::vector<SaveInfo> shown;
	for (int i : shownAt)
		shown.push_back(saveList[i]);
	if (!shown.empty() && list.selected >= (int)shown.size())
		list.selected = (int)shown.size() - 1;
	int pick = uiSaveList(list, shown, 4, 50, 312, 150, !deletingSave);
	if (saveList.empty())
		uiTextCentered(160, 112, 0.5f, col::textDim, "No saves yet");
	// Saving mid-chargen would lose the menus the scripts queued, so wait until they're done
	bool canSave = pendingMenus.empty() && !wantName && !playerDead;     // (dead: load only)
	bool canLoad = list.selected >= 0 && list.selected < (int)shown.size();
	int at = canLoad ? shownAt[list.selected] : -1;      // the selected save in saveList
	// (the starting points that come with the game stay)
	bool canDelete = canLoad && !saveList[at].bundled;
	if (deletingSave)
	{
		// "Delete <name>?" Yes / No
		if (!canDelete)
			deletingSave = false;
		else
		{
			// (a solid box over the list, and its two buttons inside it, not across the whole screen as a button row)
			uiRect(20, 70, 280, 100, C2D_Color32(0, 0, 0, 255));
			uiPanel(20, 70, 280, 100);
			uiTextBox(scroll, 26, 76, 268, 50, w.game.gmstLabel("sdelete", "Delete") + " " + saveList[at].title + "?", 0.5f, false);
			if (uiIn().down & (KEY_LEFT | KEY_RIGHT))
				focus = 1 - focus;
			int yn = -1;
			const std::string kAnswer[2] = { w.game.gmstLabel("syes", "Yes"), w.game.gmstLabel("sno", "No") };
			for (int i = 0; i < 2; i++)
				if (uiButton(34 + i * 132, 132, 120, 28, kAnswer[i], i == focus))
					yn = i;
			if (yn == 0)
			{
				deleteSave(at);
			}
			if (yn >= 0 || (uiIn().down & KEY_B))
			{
				deletingSave = false;
				focus = 0;
			}
		}
		return;
	}
	// Picking a row lights Load: A then loads it. With New save still lit from the opening of the screen it made a new save and
	// loaded nothing. On opening New save stays lit: A straight away must not throw away what has not been saved
	if (canLoad && ((uiIn().down & (KEY_UP | KEY_DOWN)) || (pick >= 0 && !(uiIn().down & KEY_A))))
		focus = 1;
	int b = buttonRow({ canSave ? "New save" : playerDead ? "(dead)" : "(finish chargen)", "Load", w.game.gmstLabel("sdelete", "Delete"),
		w.game.gmstLabel("sback", "Back") }, focus);
	if (b == 2 && canDelete)
	{
		deletingSave = true;
		focus = 1;               // (No)
	}
	else if (b == 0 && canSave)
	{
		makeSave();
	}
	else if ((b == 1 || (pick >= 0 && (uiIn().down & KEY_A))) && canLoad)
	{
		reloadPath = saveList[at].path;
		wantReload = true;
		closeScreen();
	}
	else if (b == 3 || (uiIn().down & KEY_B))
	{
		if (playerDead)
			openScreen(SCR_DEATH);     // back to the death screen: no way back into the game but a load
		else
			closeScreen();
	}
}
