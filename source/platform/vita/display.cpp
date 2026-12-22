// platform/display.hpp on the Vita. Drawn with GXM (platform/vita/gxm.hpp, draw2d.hpp): the heading, the log, and a
// strip of Morrowind's own textures read from Data Files (components/vfs), one of each kind the GPU takes, so a
// console run shows at a glance that the GPU, its shaders and the textures' layout are right. When GXM or its shaders
// can't start, the CPU draws the text into two buffers of its own instead (the reason on screen)
#include "platform/console.hpp"
#include "platform/display.hpp"
#include "platform/gpumem.hpp"
#include "platform/sys.hpp"
#include "platform/vita/draw2d.hpp"
#include "platform/vita/gxm.hpp"
#include "components/debug/debuglog.hpp"
#include "components/resource/image.hpp"
#include "components/vfs/manager.hpp"
#include "extern/debugfont/debugfont.h"

#include <psp2/display.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <string>
#include <vector>

namespace
{
const int kW = 960, kH = 544, kPitch = 960;
bool s_ready = false, s_gxm = false;
u64 s_fpsSince = 0, s_frameEnd = 0;
int s_frames = 0;
float s_fps = 0.0f, s_workMs = 0.0f, s_workPeak = 0.0f, s_workShown = 0.0f, s_peakShown = 0.0f;

std::string statusLine()
{
	char line[200];
	snprintf(line, sizeof(line), "%.1f fps   frame work %.1f ms (peak %.1f)   heap %d KB   gpu %lu / %lu KB free   cdram %lu KB free",
		s_fps, s_workShown, s_peakShown, mallinfo().uordblks / 1024, gpuMemAvail() / 1024, gpuMemTotal() / 1024,
		cdramAvail() / 1024);
	return line;
}

// ---- the texture test: one or two of each kind GXM takes, from the player's own Data Files

struct Sample
{
	Gxm::Texture tex;
	std::string label;
};
std::vector<Sample> s_samples;
bool s_samplesTried = false;
std::string s_samplesNote;

// One file a frame until it has its seven pictures: reading them all at once held the game up for ten seconds
void loadSamples()
{
	static std::vector<std::string> names;
	static size_t next = 0;
	static int found[4] = {};
	if (!Vfs::ready())
	{
		s_samplesTried = true;
		s_samplesNote = "No Data Files at ux0:data/vitawind/Data Files: copy Morrowind's there to see its textures here";
		return;
	}
	const int kEach = 2;
	if (names.empty())
	{
		// (the rare kinds first: the splash screens are uncompressed, the converter's own pictures with alpha are DXT5)
		names = Vfs::list("splash/", ".tga", 2);
		for (auto& t : Vfs::list("vitawind/", ".dds", 60))
			names.push_back(t);
		for (auto& t : Vfs::list("textures/", ".dds", 200))
			names.push_back(t);
	}
	if (s_samples.size() >= 7 || next >= names.size())
		s_samplesTried = true;
	else
	{
		const std::string& name = names[next++];
		std::vector<u8> file;
		if (!Vfs::read(name, file))
			return;
		Image img;
		std::string err;
		if (!imageDecode(file.data(), file.size(), name, img, &err))
		{
			logf("texture test: %s: %s", name.c_str(), err.c_str());
			return;
		}
		if (found[img.format] >= kEach || img.width < 32 || img.height < 32)
			return;
		const char* kind = img.format == IMAGE_DXT1 ? "DXT1" : img.format == IMAGE_DXT3 ? "DXT3"
			: img.format == IMAGE_DXT5 ? "DXT5" : "RGBA";
		char label[160];
		snprintf(label, sizeof(label), "%s %ux%u %s %u lv", name.c_str() + name.rfind('/') + 1, img.width, img.height,
			kind, img.levels);
		ImageFormat f = img.format;
		Sample s;
		if (!Gxm::textureCreate(s.tex, img, name.c_str()))
			return;
		found[f]++;
		s.label = label;
		logf("texture test: %s", label);
		s_samples.push_back(std::move(s));
	}
	if (s_samplesTried && s_samples.empty())
		s_samplesNote = "Data Files has no texture this test reads";
}

void drawGxm()
{
	Gxm::beginFrame();
	Draw2d::begin();
	const u32 back = Draw2d::rgba(16, 24, 32), text = Draw2d::rgba(220, 208, 192), head = Draw2d::rgba(232, 200, 112),
		dim = Draw2d::rgba(144, 136, 124);
	Draw2d::rect(0, 0, kW, kH, back);
	float y = 12;
	Draw2d::text(16, y, "MW VITA", head, 3.0f);
	y += 34;
	Draw2d::text(16, y, statusLine().c_str(), text);
	y += 12;
	Draw2d::text(16, y, "Drawn with GXM. The game runs; drawing the world is the renderer's work, next. The log:", dim);
	y += 16;
	// The texture strip, on the right: each picture as GXM samples it (a wrong layout shows as scrambled 4 x 4 blocks)
	// (from the 30th frame: the converter's files are laid over Data Files by then)
	static int s_frames = 0;
	if (!s_samplesTried && ++s_frames > 30)
		loadSamples();
	const float tile = 64, stripX = kW - tile - 16;
	float ty = 60;
	for (auto& s : s_samples)
	{
		Draw2d::rect(stripX - 2, ty - 2, tile + 4, tile + 4, dim);
		Draw2d::image(s.tex, stripX, ty, tile, tile);
		ty += tile + 4;
		if (ty + tile > kH)
			break;
	}
	// The log beside it (the latest lines that fit); the strip's labels under the heading
	static char recent[44][kLogRecentLen];
	int n = logRecent(recent, 44);
	float logBottom = kH - 8 - 10 * (float)(s_samples.size() + (s_samplesNote.empty() ? 0 : 1));
	int rows = (int)((logBottom - y) / 10);
	for (int i = n > rows ? n - rows : 0; i < n; i++, y += 10)
	{
		char clipped[(960 - 64 - 16 - 8 - 16) / 8 + 1];       // (up to the strip)
		snprintf(clipped, sizeof(clipped), "%s", recent[i]);
		Draw2d::text(16, y, clipped, text);
	}
	float ly = logBottom;
	if (!s_samplesNote.empty())
	{
		Draw2d::text(16, ly, s_samplesNote.c_str(), head);
		ly += 10;
	}
	for (size_t i = 0; i < s_samples.size(); i++, ly += 10)
	{
		char l[180];
		snprintf(l, sizeof(l), "texture %u: %s", (unsigned)(i + 1), s_samples[i].label.c_str());
		Draw2d::text(16, ly, l, dim);
	}
	Draw2d::flush();
	Gxm::endFrame();
}

// ---- the CPU's own screen (GXM didn't start)

u32* s_fb[2] = {};
int s_shown = 0;
const char* s_cpuWhy = "";
u64 s_lastDraw = 0;

void glyph(u32* fb, int x, int y, char ch, u32 color, int scale)
{
	unsigned char c = (unsigned char)ch;
	if (c < kDebugFontFirst || c > kDebugFontLast)
		c = '?';
	const unsigned char* g = kDebugFont[c - kDebugFontFirst];
	for (int row = 0; row < 8; row++)
		for (int col = 0; col < 8; col++)
			if (g[row] & (0x80 >> col))
				for (int sy = 0; sy < scale; sy++)
				{
					int py = y + row * scale + sy;
					if (py < 0 || py >= kH)
						continue;
					u32* line = fb + py * kPitch;
					for (int sx = 0; sx < scale; sx++)
					{
						int px = x + col * scale + sx;
						if (px >= 0 && px < kW)
							line[px] = color;
					}
				}
}

// One line of text; long lines wrap at the screen's edge. Returns the y below it
int cpuText(u32* fb, int x, int y, const char* s, u32 color, int scale)
{
	int step = 8 * scale, cols = (kW - x) / step;
	int col = 0;
	for (; *s; s++)
	{
		if (col == cols)
		{
			col = 2;
			y += 10 * scale;
		}
		glyph(fb, x + col * step, y, *s, color, scale);
		col++;
	}
	return y + 10 * scale;
}

void cpuRedraw(u32* fb)
{
	const u32 back = 0xff201810, text = 0xffc0d0dc, head = 0xff70c8e8, dim = 0xff7c8890;     // (A8B8G8R8: 0xAABBGGRR)
	for (int i = 0; i < kPitch * kH; i++)
		fb[i] = back;
	int y = 12;
	y = cpuText(fb, 16, y, "MW VITA", head, 3);
	y = cpuText(fb, 16, y + 4, statusLine().c_str(), text, 1);
	char why[200];
	snprintf(why, sizeof(why), "No GPU drawing: %s. The log:", s_cpuWhy);
	y = cpuText(fb, 16, y, why, dim, 1);
	y += 6;
	static char recent[44][kLogRecentLen];
	int n = logRecent(recent, 44);
	int rows = (kH - y - 4) / 10;
	for (int i = n > rows ? n - rows : 0; i < n && y < kH - 10; i++)
		y = cpuText(fb, 16, y, recent[i], text, 1);
}

void cpuShow(u32* fb)
{
	SceDisplayFrameBuf f;
	memset(&f, 0, sizeof(f));
	f.size = sizeof(f);
	f.base = fb;
	f.pitch = kPitch;
	f.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
	f.width = kW;
	f.height = kH;
	sceDisplaySetFrameBuf(&f, SCE_DISPLAY_SETBUF_NEXTFRAME);
}

bool cpuInit()
{
	size_t bytes = (size_t)kPitch * kH * 4;
	for (int i = 0; i < 2; i++)
	{
		s_fb[i] = (u32*)cdramAlloc(bytes, 256 * 1024);
		if (!s_fb[i])
		{
			logf("display: no CDRAM for the diagnostic screen");
			return false;
		}
		for (size_t k = 0; k < bytes / 4; k++)
			s_fb[i][k] = 0xff201810;
	}
	cpuShow(s_fb[0]);
	s_shown = 0;
	return true;
}

void cpuFrame(u64 now)
{
	// (four times a second: clearing 2 MB of uncached memory every frame would take the CPU the game wants)
	if (now - s_lastDraw >= kSysTickHz / 4)
	{
		s_lastDraw = now;
		int back = s_shown ^ 1;
		cpuRedraw(s_fb[back]);
		cpuShow(s_fb[back]);
		s_shown = back;
	}
	sceDisplayWaitVblankStart();
}
}

bool diagInit()
{
	s_gxm = Gxm::init() && Draw2d::init();
	if (!s_gxm)
	{
		// (what GXM did set up goes: the CPU's screen takes the display)
		std::string why = Gxm::failure();
		Draw2d::shutdown();
		Gxm::shutdown();
		static std::string kept;
		kept = why;
		logf("display: GXM didn't start (%s): the CPU draws the diagnostic screen", kept.c_str());
		s_cpuWhy = kept.c_str();
		if (!cpuInit())
			return false;
	}
	s_ready = true;
	s_fpsSince = s_frameEnd = sysTick();
	return true;
}

void diagNoteWork(float)
{
}

void diagFrame()
{
	if (!s_ready)
		return;
	// The frame's work: from the end of the last one (its wait for the display included) to here, this screen's own
	// drawing left out
	u64 now = sysTick();
	s_workMs = sysTicksToMs(now - s_frameEnd);
	if (s_workMs > s_workPeak)
		s_workPeak = s_workMs;
	s_frames++;
	if (now - s_fpsSince >= kSysTickHz)
	{
		s_fps = s_frames * (float)kSysTickHz / (float)(now - s_fpsSince);
		s_frames = 0;
		s_fpsSince = now;
		s_workShown = s_workMs;
		s_peakShown = s_workPeak;
		s_workPeak = 0.0f;
	}
	if (s_gxm)
		drawGxm();
	else
		cpuFrame(now);
	s_frameEnd = sysTick();
}

// ---- the game on screen

static DisplayLayout s_layout = DISPLAY_TITLE;
void displayLayout(DisplayLayout l) { s_layout = l; }
// (320 x 240 of the game's units)
DisplayRect displayPanel()
{
	if (s_layout == DISPLAY_PLAY)
		return { 0.0f, 0.0f, (float)kW, (float)kH };
	if (s_layout == DISPLAY_MENU)
		return { (float)kW - 512.0f - 8.0f, 80.0f, 512.0f, 384.0f };
	return { 200.0f, 116.0f, 560.0f, 420.0f };
}

DisplayRect displayTouchUnits()
{
	if (s_layout == DISPLAY_PLAY)
		return { 0.0f, 0.0f, (float)kW, (float)kH };
	return { 0.0f, 0.0f, 320.0f, 240.0f };
}

// (400 x 240 of them)
DisplayRect displayTop()
{
	if (s_layout == DISPLAY_MENU)
		return { 8.0f, 80.0f, 424.0f, 254.0f };
	return { 0.0f, 0.0f, (float)kW, (float)kH };
}

static u64 s_workSince = 0, s_workSum = 0, s_waitSum = 0, s_workTicks = 0;
static u64 s_stopped = 0;

void diagWorkStart()
{
	s_workSince = sysTick();
	if (s_stopped)
		s_waitSum += s_workSince - s_stopped;
	s_stopped = 0;
}

void diagWorkStop()
{
	u64 now = sysTick();
	if (s_workSince)
		s_workTicks += now - s_workSince;
	s_workSince = 0;
	s_stopped = now;
}

static float s_waitShown = 0.0f;
void diagFrameDone(bool shown)
{
	if (!shown)
		return;
	float ms = sysTicksToMs(s_workTicks);
	s_workPeak = fmaxf(s_workPeak, ms);
	s_workSum += s_workTicks;
	s_workTicks = 0;
	s_frames++;
	u64 now = sysTick();
	if (now - s_fpsSince < kSysTickHz)
		return;
	s_fps = s_frames * (float)kSysTickHz / (float)(now - s_fpsSince);
	s_workShown = sysTicksToMs(s_workSum) / s_frames;
	s_waitShown = sysTicksToMs(s_waitSum) / s_frames;
	s_peakShown = s_workPeak;
	if (g_frameCapFps > 0 && g_frameCapFps < 60)
	{
		// (capped: how evenly the frames went up. At 40 an even pattern is half held 1 refresh, half 2, none late)
		const PaceCounts p = { { g_pace.held[0], g_pace.held[1], g_pace.held[2], g_pace.held[3] }, g_pace.late, g_pace.resynced };
		g_pace = PaceCounts{};
		logf("display: %.1f fps (capped %d), cpu %.2f ms (peak %.1f), waits %.2f ms; held 1 refresh %u, 2 %u, 3 %u, 4+ %u, "
			"late %u, clock reset %u", s_fps, g_frameCapFps, s_workShown, s_peakShown, s_waitShown, p.held[0], p.held[1],
			p.held[2], p.held[3], p.late, p.resynced);
	}
	else
		logf("display: %.1f fps, cpu %.2f ms (peak %.1f), waits %.2f ms", s_fps, s_workShown, s_peakShown, s_waitShown);
	s_frames = 0;
	s_fpsSince = now;
	s_workSum = s_waitSum = 0;
	s_workPeak = 0.0f;
}

void diagOverlay()
{
	if (g_picture.stats < 0)
	{
		// (drawn over the title too, before the game reads its settings. No setting yet: overlay.txt, if it is there)
		FILE* dev = fopen("ux0:data/vitawind/overlay.txt", "r");
		g_picture.stats = dev != nullptr;
		if (dev)
			fclose(dev);
		if (FILE* f = fopen("ux0:data/vitawind/settings.txt", "r"))
		{
			char line[64];
			while (fgets(line, sizeof(line), f))
				if (strncmp(line, "stats=", 6) == 0)
					g_picture.stats = strncmp(line + 6, "on", 2) == 0;
			fclose(f);
		}
	}
	if (!g_picture.stats)
		return;
	char line[160];
	snprintf(line, sizeof(line), "%.0f fps  cpu %.1f (%.1f)  wait %.1f ms  gpu %lu MB  cdram %lu MB free", s_fps, s_workShown,
		s_peakShown, s_waitShown, gpuMemAvail() >> 20, cdramAvail() >> 20);
	Draw2d::begin();
	Draw2d::rect(0, 0, strlen(line) * 8.0f + 8, 12, Draw2d::rgba(0, 0, 0, 150));
	Draw2d::text(4, 2, line, Draw2d::rgba(232, 200, 112));
	Draw2d::flush();
}

void diagExit()
{
	if (!s_ready)
		return;
	s_ready = false;
	if (s_gxm)
	{
		for (auto& s : s_samples)
			Gxm::textureFree(s.tex);
		s_samples.clear();
		Draw2d::shutdown();
		Gxm::shutdown();
	}
	else
		for (u32*& fb : s_fb)
		{
			cdramRelease(fb);
			fb = nullptr;
		}
}

float displayPacedDt(float measured)
{
	return Gxm::paceDt(measured);
}
