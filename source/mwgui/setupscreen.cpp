// See setupscreen.hpp
#include "mwgui/setupscreen.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <vector>

#include "components/debug/debuglog.hpp"
#include "mwgui/brand.hpp"
#include "mwgui/widgets.hpp"
#include "mwrender/screenshotmanager.hpp"
#include "mwrender/renderingmanager.hpp"
#include "platform/display.hpp"
#include "platform/linear.hpp"
#include "platform/pad.hpp"
#include "platform/sys.hpp"

namespace
{
const char* const kFilesAt = "ux0:data/vitawind/Data Files";
const char* const kDataAt = "ux0:data/vitawind/data";
const char* const kCheckedAt = "ux0:data/vitawind/checked.txt";

// One line of what to do; a path stands out
struct Line { std::string text; bool path = false; };
struct Problem
{
	std::string title;              // empty: nothing wrong
	std::vector<Line> lines;
	bool canPlay = false;           // worth saying, but the game runs
};

bool there(const std::string& path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0;
}

// The converter's converted.txt: "format <n>", "addons <names>", then "<files>\t<folder>" for each folder of the data
struct Manifest
{
	bool found = false;
	int format = 0;
	std::string addons, text;
	std::vector<std::pair<std::string, int>> folders;
};

Manifest readManifest(const std::string& dataDir)
{
	Manifest m;
	FILE* f = fopen((dataDir + "/converted.txt").c_str(), "r");
	if (!f)
		return m;
	m.found = true;
	char line[300];
	while (fgets(line, sizeof(line), f))
	{
		m.text += line;
		line[strcspn(line, "\r\n")] = 0;
		if (strncmp(line, "format ", 7) == 0)
			m.format = atoi(line + 7);
		else if (strncmp(line, "addons", 6) == 0)
			m.addons = line + 6;
		else if (const char* tab = strchr(line, '\t'))
			m.folders.push_back({ tab + 1, atoi(line) });
	}
	fclose(f);
	return m;
}

std::string readWhole(const char* path)
{
	std::string s;
	if (FILE* f = fopen(path, "r"))
	{
		char buf[512];
		for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;)
			s.append(buf, n);
		fclose(f);
	}
	return s;
}

Problem find(const std::string& dataDir, const std::string& dataFilesDir)
{
	Problem p;
	const bool files = there(dataFilesDir), archive = there(dataFilesDir + "/Morrowind.bsa"), converted = there(dataDir + "/game.json");
	const std::vector<Line> convert = { { "Run Vita-Wind Converter on your computer, then copy the vitawind folder it makes into:" }, { "ux0:data", true } };
	// ---- Morrowind's own files
	if (!files)
	{
		// (the converter's folder holds both: Morrowind's own in Data Files, what it made in data)
		p.title = converted ? "The Data Files folder is missing" : "Morrowind isn't here yet";
		if (converted)
			p.lines = { { "It is in the vitawind folder the converter made, beside the one called data. Copy it to:" }, { kFilesAt, true } };
		else
		{
			p.lines = { { "Vita-Wind plays your own copy of Morrowind." } };
			p.lines.insert(p.lines.end(), convert.begin(), convert.end());
		}
		return p;
	}
	if (!archive && there(dataFilesDir + "/Data Files/Morrowind.bsa"))
	{
		p.title = "Data Files is one folder too deep";
		p.lines = { { "Morrowind's files are in:" }, { dataFilesDir + "/Data Files", true }, { "Move everything in there up one folder, to:" }, { dataFilesDir, true } };
		return p;
	}
	if (!archive)
	{
		p.title = "Morrowind.bsa is missing";
		p.lines = { { "This folder is there, but Morrowind's main archive isn't in it:" }, { dataFilesDir, true },
			{ "Copy the Data Files folder again, from the vitawind folder the converter made." } };
		return p;
	}
	// ---- what the converter makes
	if (!converted)
	{
		for (const char* wrong : { "ux0:data/vitawind/data/data", "ux0:data/vitawind/data/vitawind/data", "ux0:data/vitawind/vitawind/data", "ux0:data/vitawind", "ux0:data/data" })
			if (there(std::string(wrong) + "/game.json"))
			{
				p.title = "The converted files are in the wrong folder";
				p.lines = { { "They were found in:" }, { wrong, true }, { "Move them to:" }, { kDataAt, true } };
				return p;
			}
		p.title = "Morrowind isn't converted yet";
		p.lines = { { "Morrowind's own files are here, but not what the converter makes of them." } };
		p.lines.insert(p.lines.end(), convert.begin(), convert.end());
		return p;
	}
	const Manifest m = readManifest(dataDir);
	if (!m.found)
	{
		// (made before the converter wrote one, or its copy never finished)
		logf("setup: no converted.txt in %s: whether the copy is whole isn't known", dataDir.c_str());
		p.title = "The converted files may be incomplete";
		p.lines = { { "converted.txt is missing from the folder below, so the copy may have been cut short. If the game stops or things are missing, copy the whole folder again." },
			{ dataDir, true } };
		p.canPlay = true;
		return p;
	}
	if (m.format != kDataFormat)
	{
		const bool older = m.format < kDataFormat;
		p.title = older ? "The converted files are from an older version" : "The converted files are for a newer version";
		if (older)
			p.lines = { { "This version of Vita-Wind needs Morrowind converted again. Your saves are kept." }, convert[0], convert[1] };
		else
			p.lines = { { "Install the newest Vita-Wind, or convert Morrowind with the converter that came with this one." } };
		return p;
	}
	// All of it there: every folder counted once, the first time this data is seen
	if (readWhole(kCheckedAt) != m.text)
	{
		const u64 began = sysTimeMs();
		int want = 0, missing = 0;
		std::string first;
		for (auto& f : m.folders)
		{
			int have = 0;
			sysListDir((f.first == "." ? dataDir : dataDir + "/" + f.first).c_str(), [&](const char*, bool isDir) { have += !isDir; });
			want += f.second;
			// (files an older conversion left there: harmless, but every file opened in a crowded folder costs more on the
			// card; fp had 3,537 in one folder before it was split, which a copy over the old data leaves behind)
			if (have > f.second + 100)
				logf("setup: %s/%s holds %d files more than this conversion made (left from an older one?): its files open "
					"slower until they're deleted", dataDir.c_str(), f.first.c_str(), have - f.second);
			if (have < f.second)
			{
				missing += f.second - have;
				if (first.empty())
					first = f.first == "." ? dataDir : dataDir + "/" + f.first;
			}
		}
		logf("setup: %d converted files counted in %llu ms, %d missing%s%s", want, sysTimeMs() - began, missing, missing ? ", the first in " : "", first.c_str());
		if (missing)
		{
			p.title = "Some converted files are missing";
			p.lines = { { std::to_string(missing) + " of " + std::to_string(want) + " files aren't here, the first of them in:" }, { first, true },
				{ "The copy was probably cut short. Copy the converter's folder again; files that are already there can be skipped." } };
			return p;
		}
		if (FILE* f = fopen(kCheckedAt, "w"))
		{
			fputs(m.text.c_str(), f);
			fclose(f);
		}
	}
	for (const char* addon : { "Tribunal", "Bloodmoon" })
		if (strstr(m.addons.c_str(), addon) && !there(dataFilesDir + "/" + addon + ".bsa"))
		{
			p.title = std::string(addon) + ".bsa is missing";
			p.lines = { { std::string("Morrowind was converted with ") + addon + ", but its archive isn't in the folder below. You can play, but many of its things will have no pictures." },
				{ dataFilesDir, true } };
			p.canPlay = true;
			return p;
		}
	return p;
}

// The words broken into lines no wider than w
std::vector<std::string> wrapped(const std::string& s, float scale, float w)
{
	std::vector<std::string> out(1);
	for (size_t at = 0; at < s.size();)
	{
		size_t end = s.find(' ', at);
		end = end == std::string::npos ? s.size() : end;
		const std::string word = s.substr(at, end - at), with = out.back().empty() ? word : out.back() + " " + word;
		if (!out.back().empty() && uiTextWidth(with, scale) > w)
			out.push_back(word);
		else
			out.back() = with;
		at = end + 1;
	}
	return out;
}

void draw(const Problem& p)
{
	using namespace Brand;
	const float x = 90.0f, w = kW - 2 * x;
	uiRect(0, 0, kW, kH, kNight);             // (plain: there to be read)
	Brand::text(x, 54, 0.6f, kAsh, kName);
	Brand::text(x, 84, 1.0f, kGold, p.title);
	uiRect(x, 126, w, 2, fade(kBronze, 0.7f));
	float y = 150.0f;
	for (const Line& l : p.lines)
	{
		if (l.path)
		{
			uiRect(x, y, w, 40, fade(kBronze, 0.22f));
			uiRect(x, y, 4, 40, kGold);
			Brand::text(x + 18, y + 8, 0.66f, kBone, l.text);
			y += 58.0f;
			continue;
		}
		for (const std::string& s : wrapped(l.text, 0.66f, w))
		{
			Brand::text(x, y, 0.66f, kBone, s);
			y += 28.0f;
		}
		y += 8.0f;
	}
	if (p.canPlay)
		hints({ { CROSS, "Play anyway" }, { CIRCLE, "Close" } });
	else
		hints({ { CROSS, "Close Vita-Wind" } });
}
}

bool setupReady(const char* dataDir, const char* dataFilesDir)
{
	const Problem p = find(dataDir, dataFilesDir);
	if (p.title.empty())
		return true;
	logf("setup: %s", p.title.c_str());
	for (auto& l : p.lines)
		logf("setup:   %s", l.text.c_str());
	struct stat st;
	const bool scripted = stat("ux0:data/vitawind/autoinput.txt", &st) == 0;
	if (scripted && p.canPlay && !getenv("VITAWIND_SETUP_SHOT"))
		return true;                       // (a test run goes on)
	for (int frame = 1;; frame++)
	{
		padScan();
		const u32 down = padDown();
		if (p.canPlay && (down & KEY_A))
			return true;
		if (down & (KEY_A | KEY_B | KEY_START))
			return false;
		UiInput none = {};
		uiBeginFrame(none);
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		linearRetire();
		displayLayout(DISPLAY_PLAY);
		const bool shot = scripted && frame == 30;
		if (shot)
			logf("setup shot: %s", screenshotSave("ux0:data/vitawind/shot_setup.bmp") ? "saved" : "FAILED");
		C3D_RenderTargetClear(C2D_Canvas(), C3D_CLEAR_ALL, 0x000000FF, 0);
		C2D_SceneBegin(C2D_Canvas());
		draw(p);
		C3D_FrameEnd(0);
		if (shot)
			return false;
	}
}
