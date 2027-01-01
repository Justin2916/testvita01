#include "components/debug/debuglog.hpp"
#include "components/debug/logkeep.hpp"
#include "platform/gpumem.hpp"
#include "platform/memstat.hpp"

#include "platform/sys.hpp"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <malloc.h>
#include <new>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

static FILE* s_log;
// (#36) Each line's stamp: milliseconds since the log was opened. It was the console's own clock (time since it was
// switched on) wrapped at 100,000,000 ms, which a Vita left on for 28 hours passed mid-session: the stamps fell from
// 98,032,845 to 1,425,537 and seemed to restart
static u64 s_logStart = 0;
static unsigned long long logStamp()
{
	return sysTimeMs() - s_logStart;
}
// A write to the card costs 12 to 25 ms on hardware, more than a frame: in play the lines gather in memory (s_pending) and
// a thread of its own writes them twice a second
// (logBuffered); a stall the watchdog sees, a crash and the quit write them at once
static char s_logBuf[16 * 1024];
static bool s_buffered = false;
static const size_t kPending = 48 * 1024;
static char s_pending[2][kPending];              // the lines since the last write: one filled while the other is written
static size_t s_pendingSize = 0;
static int s_pendingAt = 0;
static SysLock s_pendingLock = {}, s_writeLock = {};
static SysThread* s_writer = nullptr;
static SysEvent s_writerStop;

// The gathered lines to the card, in order (any thread; the one that writes holds no lock a logf waits for)
static void writePending()
{
	SysLockGuard<SysLock> w(&s_writeLock);
	sysLock(&s_pendingLock);
	const char* from = s_pending[s_pendingAt];
	size_t n = s_pendingSize;
	s_pendingAt ^= 1;
	s_pendingSize = 0;
	sysUnlock(&s_pendingLock);
	if (n && s_log)
	{
		fwrite(from, 1, n, s_log);
		fflush(s_log);
	}
}

static void writerThread(void*)
{
	while (!sysEventWait(&s_writerStop, 500000000LL))
		writePending();
}

static void gather(const char* line)
{
	const size_t n = strlen(line);
	sysLock(&s_pendingLock);
	const bool full = s_pendingSize + n > kPending;
	sysUnlock(&s_pendingLock);
	if (full)
		writePending();          // (a burst faster than the card: this thread pays for it)
	sysLock(&s_pendingLock);
	if (s_pendingSize + n <= kPending)
	{
		memcpy(s_pending[s_pendingAt] + s_pendingSize, line, n);
		s_pendingSize += n;
	}
	sysUnlock(&s_pendingLock);
}
// (#36) A line made in a `new` (the memory notes below), with the others: it was written straight to the file, from any
// thread, while the log's own thread wrote the gathered lines to it too, and the two cut into each other (a line's start
// lost, or one twice, the first cut short). Gathering takes no memory (the two buffers are the log's own)
static void logLine(const char* stamped)
{
	if (!s_log)
		return;
	gather(stamped);
	if (!s_buffered || !s_writer)
		writePending();
}

static volatile size_t s_failedSize = 0;        // the last `new` that found no room (operator new below)
static void* volatile s_failedSite = nullptr;

const char* volatile g_mainAt = "start";
const char* volatile g_workerAt = "idle";
volatile unsigned g_mainFrames = 0;

static void watchdogNote(const char* fmt, ...)
{
	// Its own file first: the stuck thread may hold the log file (a flush that never returns), and
	// then this thread stops in logf after this line
	char line[256];
	va_list args;
	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	if (FILE* f = fopen("ux0:data/vitawind/watchdog.txt", "a"))
	{
		fprintf(f, "[%8llu] %s\n", logStamp(), line);
		fclose(f);
	}
	logf("watchdog: %s", line);
	writePending();
}

static SysThread* s_watchdog = nullptr;
static SysEvent s_watchdogStop;

static void watchdogThread(void*)
{
	unsigned last = 0;
	int still = 0;
	for (;;)
	{
		if (sysEventWait(&s_watchdogStop, 1000000000LL))
			return;                       // watchdogStop
		unsigned f = g_mainFrames;
		if (f != last)
		{
			// Recovery lands in watchdog.txt too: a stall that ran again and a freeze that needed
			// the power button now read apart
			if (still >= 4)
				watchdogNote("ran again after %d s", still);
			last = f;
			still = 0;
			continue;
		}
		// Keeps writing while the game is down (every 30 s): the last line's count says how long it
		// hung, and a mark that changes between lines says it is stuck in a loop, not one wait
		if (++still == 4 || (still > 4 && still % 30 == 0))
			watchdogNote("no frame for %d s, main at %s, streaming at %s, linear free %lu KB",
				still, g_mainAt, g_workerAt, (unsigned long)(gpuMemAvail() / 1024));
	}
}

static void crashNote(const char* what, u32 pc, u32 lr, u32 far)
{
	char line[256];
	snprintf(line, sizeof(line), "%s: pc %08lx lr %08lx address %08lx, main at %s, streaming at %s, %s thread", what,
		(unsigned long)pc, (unsigned long)lr, (unsigned long)far, g_mainAt, g_workerAt, !sysIsMainThread() ? "streaming" : "main");
	if (FILE* f = fopen("ux0:data/vitawind/crash.txt", "a"))
	{
		fprintf(f, "[%8llu] %s\n", logStamp(), line);
		fclose(f);
	}
	// ... and in the log, already open: with the heap gone, fopen (which allocates) can't open crash.txt, and an
	// Old 3DS run that froze out of memory left no word of it anywhere
	writePending();
	if (s_log)
	{
		fprintf(s_log, "[%8llu] crash: %s\n", logStamp(), line);
		fflush(s_log);
	}
}

static void outOfMemory()
{
	// The reserve first: `new` tries again with it free, and the main loop gives memory back (g_memoryLow)
	if (memoryReserveSpend())
	{
		char line[200];
		snprintf(line, sizeof(line), "[%8llu] memory: out of heap, the reserve spent: a new of %u bytes from %08lx (%s thread, main at %s)\n",
			logStamp(), (unsigned)s_failedSize, (unsigned long)s_failedSite, !sysIsMainThread() ? "streaming" : "main", g_mainAt);
		logLine(line);
		writePending();
		return;
	}
	// The streaming thread: wait a little for the main thread to give memory back (g_memoryLow), then try again
	if (!sysIsMainThread())
	{
		// A long wait is logged so a route that stalls here names itself (the main thread may have
		// nothing left to give back: Session::relieveMemory escalates while this one waits)
		static int streak = 0;
		if (!g_memoryLow)
			streak = 0;              // the main thread gave some back since the last failure
		if (++streak % 250 == 0)
			logf("memory: streaming thread still waiting for heap (%d tries, %d KB used, wants %u KB from %08lx)", streak,
				mallinfo().uordblks / 1024, (unsigned)(s_failedSize / 1024), (unsigned long)s_failedSite);
		g_memoryLow = true;
		sysSleepNs(20000000LL);
		return;
	}
	// (lr: where the `new` was; address: how many bytes it wanted)
	crashNote("out of memory (new)", 0, (u32)s_failedSite, (u32)s_failedSize);
	g_mainAt = "out of memory";        // (the watchdog's lines say so from here on)
	for (;;)
		sysSleepNs(1000000000LL);
}

// Every `new` of 128 KB or more, by call site (logged when a site is new or asks for a quarter more than before), and
// the size and site of the one that ran out: an Old 3DS's heap ends up with megabytes free in holes of a few hundred KB,
// and these are the requests that can't find room (tools\build\addr2line.ps1 names the site)
static const size_t kBigNew = 128 * 1024;

static void noteBigNew(size_t n, void* site)
{
	static struct { void* site; size_t most; } s_sites[64];
	static SysLock lock = {};
	static bool inside = false;
	sysLock(&lock);
	if (!inside)
	{
		inside = true;
		int k = 0;
		while (k < 64 && s_sites[k].site && s_sites[k].site != site)
			k++;
		if (k < 64 && (!s_sites[k].site || n > s_sites[k].most + s_sites[k].most / 4))
		{
			s_sites[k].site = site;
			s_sites[k].most = n;
			char line[200];
			snprintf(line, sizeof(line), "[%8llu] memory: new of %u KB from %08lx (%s thread, main at %s, %u KB used)\n",
				logStamp(), (unsigned)(n / 1024), (unsigned long)site, !sysIsMainThread() ? "streaming" : "main", g_mainAt,
				(unsigned)(mallinfo().uordblks / 1024));
			logLine(line);
		}
		inside = false;
	}
	sysUnlock(&lock);
}

void* operator new(size_t n)
{
	if (n == 0)
		n = 1;
	// (a cell's read: from the cells' arena while it has room, platform/cellarena.hpp CellScope)
	if (void* p = cellScopeAlloc(n))
		return p;
	for (;;)
	{
		if (void* p = malloc(n))
		{
			if (n >= kBigNew)
				noteBigNew(n, __builtin_return_address(0));
			return p;
		}
		// The heap full: the arenas' spare room before the reserve (set aside at start-up, it is heap all the same)
		if (void* p = arenaOverflowAlloc(n))
			return p;
		s_failedSize = n;
		s_failedSite = __builtin_return_address(0);
		outOfMemory();
	}
}

void* operator new[](size_t n)
{
	return operator new(n);
}

// A block goes back to the arena it came from, else to the heap
void operator delete(void* p) noexcept
{
	if (p && !arenaRelease(p))
		free(p);
}

void operator delete[](void* p) noexcept
{
	operator delete(p);
}

void operator delete(void* p, size_t) noexcept
{
	operator delete(p);
}

void operator delete[](void* p, size_t) noexcept
{
	operator delete(p);
}

static void terminated()
{
	crashNote("std::terminate", 0, (u32)__builtin_return_address(0), 0);
	for (;;)
		sysSleepNs(1000000000LL);
}

// A Vita game gets no handler for its own faults (data aborts and the like end in the system's crash report, a .psp2dmp
// under ux0:data): running out of memory and std::terminate are what is caught here, on the main thread's call
void crashHandlerInstall(int slot)
{
	if (slot == 0)
	{
		std::set_new_handler(outOfMemory);
		std::set_terminate(terminated);
	}
}

void watchdogStart()
{
	sysEventInit(&s_watchdogStop);
	// (the lowest priority there is: it only watches)
	s_watchdog = sysThreadCreate(watchdogThread, nullptr, 16 * 1024, 127, CORE_ANY, "mw-watchdog");
}

// The quit: the watchdog's thread ends before the process does. Joined with a limit: a watchdog stuck in a write to the
// card doesn't hold the quit. The engine's last exit step: the watchdog covers the quit up to there
void watchdogStop()
{
	if (!s_watchdog)
		return;
	sysEventSignal(&s_watchdogStop);
	if (sysThreadJoin(s_watchdog, 2000000000LL))
		sysThreadFree(s_watchdog);
	s_watchdog = nullptr;
	sysEventFree(&s_watchdogStop);
}

void logInit()
{
	mkdir("ux0:data", 0777);
	mkdir("ux0:data/vitawind", 0777);
	s_logStart = sysTimeMs();
	logKeepStart();                      // (#38: the last launch's log into logs/ first, under its name)
	s_log = fopen("ux0:data/vitawind/log.txt", "w");
	if (s_log)
		setvbuf(s_log, s_logBuf, _IOFBF, sizeof(s_logBuf));
	// (#38) the first line names this launch: the next start keeps the file as logs/<name>.txt (logkeep.cpp reads it)
	logf("log: this launch is %s (this build's launch %d)", logLaunchName(), logLaunchNumber());
	logKeepReport();
}

void logBuffered(bool on)
{
	s_buffered = on;
	if (on && !s_writer)
	{
		sysEventInit(&s_writerStop);
		s_writer = sysThreadCreate(writerThread, nullptr, 16 * 1024, 100, CORE_ANY, "mw-log");
	}
	if (!on)
		writePending();
}

// The latest lines, for the diagnostic screen (platform/display.hpp): a ring, any thread
static const int kRecent = 64;
static char s_recent[kRecent][kLogRecentLen];
static int s_recentNext = 0, s_recentCount = 0;
static SysLock s_recentLock = {};

static void keepRecent(unsigned long long t, const char* line)
{
	sysLock(&s_recentLock);
	snprintf(s_recent[s_recentNext], kLogRecentLen, "%llu.%03llu %s", t / 1000 % 100000, t % 1000, line);
	s_recentNext = (s_recentNext + 1) % kRecent;
	if (s_recentCount < kRecent)
		s_recentCount++;
	sysUnlock(&s_recentLock);
}

int logRecent(char (*lines)[kLogRecentLen], int max)
{
	sysLock(&s_recentLock);
	int n = s_recentCount < max ? s_recentCount : max;
	for (int i = 0; i < n; i++)
	{
		int k = (s_recentNext - n + i + kRecent) % kRecent;
		memcpy(lines[i], s_recent[k], kLogRecentLen);
	}
	sysUnlock(&s_recentLock);
	return n;
}

static void (*s_hook)(const char* line) = nullptr;
static bool s_inHook = false;

void logSetHook(void (*hook)(const char* line))
{
	s_hook = hook;
}

void monitorOnce(const char* key, const char* fmt, ...)
{
	static SysLock lock = {};
	static std::set<std::string> told;
	static bool init = false;
	if (!init)
	{
		sysLockInit(&lock);
		init = true;
	}
	sysLock(&lock);
	bool first = told.size() < 4000 && told.insert(key).second;
	sysUnlock(&lock);
	if (!first)
		return;
	char line[400];
	va_list args;
	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	logf("monitor: %s", line);
}

void logf(const char* fmt, ...)
{
	char line[512];
	va_list args;
	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	unsigned long long t = logStamp();
	keepRecent(t, line);
	if (s_log)
	{
		// The write to the SD card is marked, so a write that never returns (a wedged card) names itself in
		// watchdog.txt instead of the mark of whatever logged. Buffered (play): the log's own thread writes
		const char* savedAt = g_mainAt;
		bool main = sysIsMainThread();
		if (main)
			g_mainAt = "log write";
		char stamped[540];
		snprintf(stamped, sizeof(stamped), "[%8llu] %s\n", t, line);
		gather(stamped);
		if (!s_buffered || !s_writer)
			writePending();
		if (main)
			g_mainAt = savedAt;
	}
	// Only on the main thread: the hook draws (a loading screen), and a line from the streaming
	// thread drawing at the same time as the main thread hung the game
	if (s_hook && !s_inHook && sysIsMainThread())
	{
		s_inHook = true;
		s_hook(line);
		s_inHook = false;
	}
}

void logFlush()
{
	writePending();
}

void logExit()
{
	if (s_writer)
	{
		sysEventSignal(&s_writerStop);
		if (sysThreadJoin(s_writer, 2000000000LL))
			sysThreadFree(s_writer);
		s_writer = nullptr;
		sysEventFree(&s_writerStop);
	}
	writePending();
	if (s_log)
		fclose(s_log);
	s_log = nullptr;
}
