// What the console provides and the native test build (tools/test/native) stands in for: the system (platform/sys.hpp:
// one thread, the host's clock), the memory card's folder, the log, the GPU's memory pools, the pad, the sound output
// (a WAV when asked for), and the parts that watch for hangs.
#undef fopen
#undef stat
#undef remove
#undef rename
#undef mkdir
#undef rmdir
#undef opendir
#undef fmemopen
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define sysMkdir(p) ::_mkdir(p)
#define sysRmdir(p) ::_rmdir(p)
#else
#include <unistd.h>
#undef mkdir        // (native_compat.h redirects these two to the functions below)
#undef rmdir
#define sysMkdir(p) ::mkdir(p, 0777)
#define sysRmdir(p) ::rmdir(p)
#endif
#ifdef _WIN32
#include "platform/movieplayer.hpp"
#include "native_crash.inc"        // (Windows only: a crash logger, a profiler and a guard-page allocator)
#endif

#include <thread>
#include <citro3d.h>
#include "mwsound/soundmanagerimp.hpp"
#include "mwsound/mixer.hpp"
#include "platform/audioout.hpp"
#include "platform/display.hpp"
#include "platform/gpumem.hpp"
#include "platform/linear.hpp"
#include "platform/pad.hpp"
#include "platform/sys.hpp"
#include "platform/textinput.hpp"
#include "components/debug/debuglog.hpp"
#include "components/debug/logkeep.hpp"

// ---- the system: one thread, the host's clock

// The game's heap, as the Vita's (platform/vita/boot.cpp: 192 MB). NATIVE_HEAP_KB=n: that much instead (the memory
// checker caps malloc there: native_heap.cpp)
size_t sysHeapBytes()
{
	static size_t bytes = 0;
	if (!bytes)
	{
		const char* k = getenv("NATIVE_HEAP_KB");
		bytes = k ? (size_t)atoi(k) * 1024u : (size_t)192 << 20;
	}
	return bytes;
}
void sysInit() {}
bool sysListDirStat(const char* path, const std::function<void(const SysDirEntry&)>& fn)
{
	std::string dir = nativePath(path);
	DIR* d = ::opendir(dir.c_str());
	if (!d)
		return false;
	while (dirent* e = ::readdir(d))
	{
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		struct stat st;
		std::string full = dir + "/" + e->d_name;
		const bool got = ::stat(full.c_str(), &st) == 0;
		fn(SysDirEntry{ e->d_name, got && S_ISDIR(st.st_mode), got ? (u64)st.st_size : 0, got ? (u64)st.st_mtime : 0 });
	}
	::closedir(d);
	return true;
}
bool sysListDir(const char* path, const std::function<void(const char*, bool)>& fn)
{
	std::string dir = nativePath(path);
	DIR* d = ::opendir(dir.c_str());
	if (!d)
		return false;
	while (dirent* e = ::readdir(d))
	{
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		struct stat st;
		std::string full = dir + "/" + e->d_name;
		fn(e->d_name, ::stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode));
	}
	::closedir(d);
	return true;
}
bool sysIsMainThread() { return true; }
ThreadSlot& sysThreadSlot() { static thread_local ThreadSlot s; return s; }
int sysThreadBusy(SysThreadBusy*, int) { return 0; }
void gpuPrewarmShaders() {}
float displayPacedDt(float measured) { return measured; }
uintptr_t sysThreadSelf() { return 1; }
// (as the Vita counts: microseconds)
u64 sysTick()
{
	return (u64)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void sysStayAwake() {}
// (#38: VITAWIND_UPTIME_MS stands in for the console's time since it was switched on, for the tests)
u64 sysUptimeMs()
{
	if (const char* e = getenv("VITAWIND_UPTIME_MS"))
		return strtoull(e, nullptr, 10);
	return (u64)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// (from 1900 as the console counts: saves turn it into a date)
u64 sysTimeMs()
{
	return 2208988800000ULL + (u64)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
void sysSleepNs(s64 ns)
{
	std::this_thread::sleep_for(std::chrono::nanoseconds(ns));
}
// (one thread: a lock is never waited on)
void sysLockInit(SysLock*) {}
void sysLock(SysLock*) {}
void sysUnlock(SysLock*) {}
bool sysTryLock(SysLock*) { return true; }
void sysLock(SysRecursiveLock*) {}
void sysUnlock(SysRecursiveLock*) {}
void sysEventInit(SysEvent* e) { e->state = 0; }
void sysEventSignal(SysEvent* e) { e->state = 1; }
bool sysEventWait(SysEvent* e, s64) { return e->state == 1; }
void sysEventFree(SysEvent*) {}
// One thread only: a thread can't be made, and the game then does that work on the spot (mwworld/scene.cpp streaming)
SysThread* sysThreadCreate(void (*)(void*), void*, size_t, int, SysCore, const char*) { return nullptr; }
bool sysThreadJoin(SysThread*, s64) { return true; }
bool sysThreadEnded(SysThread*) { return true; }
int sysThreadsMade() { return 0; }
int sysLibcStateRetries() { return 0; }
void sysThreadTableTest(int) {}
void sysThreadFree(SysThread*) {}

// ---- the pad: nothing pressed (the scripted steps press the buttons), the system keyboard answers for the tester

// (#37) The interface preview (tools/test/uipreview.py, UI_QUALITY.md): VITAWIND_PREVIEW_KEYS presses buttons on the
// screens outside the scripted runs (the title, its menus), one step after so many frames: "30 A; 10 DOWN; 5 SHOT:name.bmp;
// 5 QUIT" (A B X Y L R START SELECT UP DOWN LEFT RIGHT; SHOT saves the next frame drawn, to NATIVE_SD's folder; QUIT ends the
// run). The game itself is the Vita's build, as ever
bool screenshotSave(const char* path);
bool screenshotSaveLast(const char* path)
{
	return screenshotSave(path);
}
static u32 s_previewDown = 0;
static void previewStep()
{
	static const char* keys = getenv("VITAWIND_PREVIEW_KEYS");
	static int wait = -1;
	if (!keys)
		return;
	s_previewDown = 0;
	for (;;)
	{
		while (*keys == ' ' || *keys == ';')
			keys++;
		if (!*keys)
			return;
		if (wait < 0)
			wait = atoi(keys);
		if (wait-- > 0)
			return;
		wait = -1;
		while (*keys >= '0' && *keys <= '9')
			keys++;
		while (*keys == ' ')
			keys++;
		std::string step;
		while (*keys && *keys != ';')
			step += *keys++;
		static const std::map<std::string, u32> kKeys = { { "A", KEY_A }, { "B", KEY_B }, { "X", KEY_X }, { "Y", KEY_Y },
			{ "L", KEY_L }, { "R", KEY_R }, { "START", KEY_START }, { "SELECT", KEY_SELECT }, { "UP", KEY_DUP },
			{ "DOWN", KEY_DDOWN }, { "LEFT", KEY_DLEFT }, { "RIGHT", KEY_DRIGHT } };
		if (step.compare(0, 5, "SHOT:") == 0)
		{
			const std::string path = "ux0:data/vitawind/" + step.substr(5);
			logf("preview: shot %s", path.c_str());
			screenshotSave(path.c_str());
		}
		else if (step == "QUIT")
		{
			logf("preview: done");
			logExit();
			exit(0);
		}
		else if (kKeys.count(step))
			s_previewDown |= kKeys.at(step);
		else
			logf("preview: step '%s' not known", step.c_str());
	}
}

void padInit() {}
void padScan() { previewStep(); }
u32 padDown() { return s_previewDown; }
u32 padHeld() { return s_previewDown; }
u32 padUp() { return 0; }
PadStick padLeftStick() { return { 0, 0 }; }
PadStick padRightStick() { return { 0, 0 }; }
PadTouch padTouch() { return { 0, 0 }; }
int padRearTouches(float*, float*, int) { return 0; }
void padMotionStart() {}
void padMotionStop() {}
bool padGyroDps(float out[3]) { out[0] = out[1] = out[2] = 0.0f; return false; }
bool padAccel(float out[3]) { out[0] = out[2] = 0.0f; out[1] = -512.0f; return false; }      // (lying flat)
bool textInput(char* out, size_t outSize, const char*, const char*, TextInputKind, int, bool)
{
	snprintf(out, outSize, "Tester");
	return true;
}

// ---- no system movie player: the scripts go on as if the movie weren't there
bool movieOpen(const char*) { return false; }
bool movieGoes() { return false; }
C3D_Tex* moviePicture() { return nullptr; }
void movieClose() {}

// ---- no diagnostic screen (the software GPU draws the 3DS's two screens for a SHOT: native_gpu.cpp)

bool diagInit() { return true; }
void diagFrame() {}
void diagExit() {}
void displayLayout(DisplayLayout) {}
void displayPanelRecord(bool) {}
bool displayPanelReplay() { return false; }
void gpuMemReclaim() {}
void diagNoteWork(float) {}

// ---- paths
static std::string sdRoot()
{
	const char* e = getenv("NATIVE_SD");
	return e ? e : "build/native/sd";
}

static std::string dataRoot()
{
	const char* e = getenv("VITAWIND_DATA");
	return e ? e : "out/data";
}

static std::string s_mapped;

const char* nativePath(const char* path)
{
	// (the game's folder on the Vita, ux0:data/vitawind, is NATIVE_SD's data/vitawind, where the test tools put their files)
	static const char kUx0[] = "ux0:data";
	static const char kData[] = "ux0:data/vitawind/data";
	static const char kDataFiles[] = "ux0:data/vitawind/Data Files";       // (VITAWIND_DATA_FILES: a Morrowind install's)
	const char* dataFiles = getenv("VITAWIND_DATA_FILES");
	static const char kOmw[] = "ux0:data/openmw/saves";                    // (VITAWIND_OPENMW_SAVES: a folder of OpenMW's saves)
	const char* omw = getenv("VITAWIND_OPENMW_SAVES");
	if (strncmp(path, kData, sizeof(kData) - 1) == 0 && (path[sizeof(kData) - 1] == 0 || path[sizeof(kData) - 1] == '/'))
		s_mapped = dataRoot() + (path + sizeof(kData) - 1);
	else if (omw && strncmp(path, kOmw, sizeof(kOmw) - 1) == 0)
		s_mapped = std::string(omw) + (path + sizeof(kOmw) - 1);
	else if (dataFiles && strncmp(path, kDataFiles, sizeof(kDataFiles) - 1) == 0)
		s_mapped = std::string(dataFiles) + (path + sizeof(kDataFiles) - 1);
	else if (strncmp(path, kUx0, sizeof(kUx0) - 1) == 0)
		s_mapped = sdRoot() + "/data" + (path + sizeof(kUx0) - 1);
	else if (strncmp(path, "app0:", 5) == 0)
		s_mapped = sdRoot() + "/no-app0/" + (path + 5);
	else
		return path;
	return s_mapped.c_str();
}

FILE* native_fopen(const char* path, const char* mode)
{
	return ::fopen(nativePath(path), mode);
}

int native_stat(const char* path, struct stat* st)
{
	std::string p = nativePath(path);
	while (p.size() > 1 && (p.back() == '/' || p.back() == '\\'))
		p.pop_back();       // Windows stat refuses a trailing slash
	return ::stat(p.c_str(), st);
}

int native_remove(const char* path)
{
	return ::remove(nativePath(path));
}

int native_rename(const char* from, const char* to)
{
	std::string a = nativePath(from);
	std::string b = nativePath(to);
	::remove(b.c_str());      // POSIX rename replaces the target
	return ::rename(a.c_str(), b.c_str());
}

int native_mkdir(const char* path, int)
{
	return sysMkdir(nativePath(path));
}

int native_rmdir(const char* path)
{
	return sysRmdir(nativePath(path));
}

DIR* native_opendir(const char* path)
{
	return ::opendir(nativePath(path));
}

FILE* native_fmemopen(void* buf, size_t size, const char* mode)
{
	FILE* f = ::tmpfile();
	if (!f)
		return nullptr;
	fwrite(buf, 1, size, f);
	rewind(f);
	(void)mode;
	return f;
}

// ---- the GPU's pools: plain memory, the main pool counted against the Vita's 128 MB (a test squeezes it with
// MEMHOLD); no CDRAM, so long-kept pictures stay where they are (texToVramLater below)
static const size_t kGpuMainBytes = (size_t)128 << 20;
static size_t s_linearUsed = 0;
static std::map<void*, size_t> s_linearSizes;
bool gpuMemInit() { return true; }
bool gpuMemMapForGpu() { return true; }
void gpuMemExit() {}
unsigned long gpuMemTotal() { return kGpuMainBytes; }
void gpuMemFlush(const void*, size_t) {}
void* cdramAlloc(size_t, size_t) { return nullptr; }
void cdramRelease(void*) {}
unsigned long cdramAvail() { return 0; }
unsigned long cdramTotal() { return 0; }
bool inCdram(const void*) { return false; }
#ifdef NATIVE_MEMCAP
extern "C" void* nativeOutsideAlloc(size_t n);     // (the memory checker: not out of the capped C++ heap)
#endif
void* gpuMemAlloc(size_t size, size_t)
{
#ifdef NATIVE_MEMCAP
	void* p = nativeOutsideAlloc(size);
#else
	void* p = malloc(size ? size : 1);
#endif
	if (p)
	{
		s_linearUsed += size;
		s_linearSizes[p] = size;
	}
	return p;
}
void gpuMemRelease(void* p)
{
	auto it = s_linearSizes.find(p);
	if (it != s_linearSizes.end())
	{
		s_linearUsed -= it->second;
		s_linearSizes.erase(it);
	}
	free(p);
}
unsigned long gpuMemAvail()
{
	return s_linearUsed < kGpuMainBytes ? kGpuMainBytes - s_linearUsed : 0;
}

// ---- log (the same lines and file the 3DS build writes, no network, no watchdog)
static FILE* s_log;
const char* volatile g_mainAt = "start";
const char* volatile g_workerAt = "idle";
volatile unsigned g_mainFrames = 0;
static void (*s_hook)(const char*) = nullptr;

void logInit()
{
	sysMkdir(sdRoot().c_str());
	sysMkdir((sdRoot() + "/data").c_str());
	sysMkdir((sdRoot() + "/data/vitawind").c_str());
	// (#38) the Vita keeps each launch's log in logs/ (logkeep.cpp); here only when asked (VITAWIND_LOGKEEP=1, the
	// logkeep check), so test runs that use one card folder over and over don't gather logs
	const bool keep = getenv("VITAWIND_LOGKEEP") != nullptr;
	if (keep)
		logKeepStart();
	s_log = ::fopen((sdRoot() + "/data/vitawind/log.txt").c_str(), "w");
	if (keep)
	{
		logf("log: this launch is %s (this build's launch %d)", logLaunchName(), logLaunchNumber());
		logKeepReport();
	}
}
void logSetHook(void (*hook)(const char*)) { s_hook = hook; }
void logBuffered(bool) {}          // (native runs are tests: the flush below)
void logf(const char* fmt, ...)
{
	char line[512];
	va_list args;
	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	unsigned long long t = sysTimeMs() % 100000000ULL;
	if (s_log)
	{
		fprintf(s_log, "[%8llu] %s\n", t, line);
		// (a flush is a system write, about a millisecond with a virus scanner watching: a fifth of a run went to them. Now the
		// verdict lines at once, the rest each half second of real time; a crash flushes all in ncFilter, a killed run loses
		// under half a second)
		static std::chrono::steady_clock::time_point last;
		auto now = std::chrono::steady_clock::now();
		if (strncmp(line, "expect:", 7) == 0 || now - last > std::chrono::milliseconds(500))
		{
			fflush(s_log);
			last = now;
		}
	}
}
int logRecent(char (*)[kLogRecentLen], int) { return 0; }
void monitorOnce(const char* key, const char* fmt, ...)
{
	static std::set<std::string> told;
	if (told.size() >= 4000 || !told.insert(key).second)
		return;
	char line[400];
	va_list args;
	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	logf("monitor: %s", line);
}
void logFlush()
{
	if (s_log)
		fflush(s_log);
}
void logExit()
{
	if (s_log)
		::fclose(s_log);
	s_log = nullptr;
}
void watchdogStart() {}
void watchdogStop() {}
#ifdef _WIN32
void crashHandlerInstall(int) { nativeCrashInstall(); }
#else
void crashHandlerInstall(int) {}
#endif

// ---- linear lock: one thread
void linearLockInit() {}
LinearGuard::LinearGuard() {}
LinearGuard::~LinearGuard() {}
void* lockedLinearAlloc(size_t size) { return gpuMemAlloc(size); }
void lockedLinearFree(void* p) { gpuMemRelease(p); }
bool inVram(const void*) { return false; }
void texToVramLater(C3D_Tex*) {}       // (no CDRAM: the pictures stay where they are)
void texToVramNow() {}
void deferredTexDelete(C3D_Tex* tex) { C3D_TexDelete(tex); }      // one thread: the GPU is done with it
void linearRetire(bool) {}
bool linearReclaim() { return false; }

// ---- nothing to update (drawing and screenshots: native_gpu.cpp)

// ---- NATIVE_AUDIO=<wav>: the game's own mixer (mwsound/mixer.cpp) runs once a frame (nativeAudioFrame, called by the
// GPU stand-in's C3D_FrameEnd), 1/30 s of every playing channel into a 16-bit stereo WAV at 32768 Hz, so the sound stays
// in step with the fixed 1/30 s game frames. Off, a buffer is finished the moment it is queued (mixerSetInstant: no
// real-time playback in the tests). NATIVE_NO_DSP=1: no sound output, to see the no-sound screen
namespace
{
const int kDspOutRate = 32768, kDspFrameSamples = kDspOutRate / 30;
FILE* s_wav = nullptr;
bool s_wavTried = false;
u32 s_wavBytes = 0;

bool wavOn()
{
	if (!s_wavTried)
	{
		s_wavTried = true;
		const char* e = getenv("NATIVE_AUDIO");
		if (e && *e)
		{
			s_wav = fopen(e, "wb");
			if (s_wav)
			{
				u8 header[44] = {};
				fwrite(header, sizeof(header), 1, s_wav);
			}
		}
	}
	return s_wav != nullptr;
}
}

bool audioOutStart()
{
	mixerSetInstant(!wavOn());
	return !getenv("NATIVE_NO_DSP");
}

void audioOutStop() {}

void nativeAudioFrame()
{
	if (!wavOn())
		return;
	static s16 out[kDspFrameSamples * 2];
	mixerRender(out, kDspFrameSamples, kDspOutRate);
	fwrite(out, sizeof(out), 1, s_wav);
	s_wavBytes += sizeof(out);
}

void nativeAudioClose()
{
	if (!s_wav)
		return;
	u8 h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0};
	auto put32 = [&](int at, u32 v) { for (int i = 0; i < 4; i++) h[at + i] = (v >> (i * 8)) & 255; };
	put32(4, 36 + s_wavBytes);
	put32(24, kDspOutRate);
	put32(28, kDspOutRate * 4);
	h[32] = 4;
	h[34] = 16;
	memcpy(h + 36, "data", 4);
	put32(40, s_wavBytes);
	fseek(s_wav, 0, SEEK_SET);
	fwrite(h, sizeof(h), 1, s_wav);
	fclose(s_wav);
	s_wav = nullptr;
}
