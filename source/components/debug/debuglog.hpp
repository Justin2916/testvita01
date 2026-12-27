#pragma once

#include "platform/sys.hpp"

// Append-only log at ux0:data/vitawind/log.txt. Flushed every line so the
// file survives crashes and the emulator being killed (test runs); with
// logBuffered every 2 s and at a stall, a crash or the quit (play: each
// write to the card costs about 12 ms on hardware)
void logInit();
void logBuffered(bool on);
// The socket service, started once for the log and the dev updater
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// "monitor: ..." for something an engine-side check found (tests count these lines): each key once per run,
// however often it happens (a missing texture used in a hundred cells is one line). Any thread.
void monitorOnce(const char* key, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void logExit();
// (#38) The lines so far written to the card now (Pack logs takes this launch's log as it is)
void logFlush();
// The log's latest lines (oldest first), up to max of them, each cut to kLogRecentLen: the Vita's diagnostic screen
static const int kLogRecentLen = 120;
int logRecent(char (*lines)[kLogRecentLen], int max);
// Called with each line (after it is written); nullptr to stop. Loading screens use it to show
// progress, so a load that hangs shows where it stopped.
void logSetHook(void (*hook)(const char* line));

// Watchdog: the main thread marks where it is (MARK("name")) and counts frames; a low-priority thread
// logs the last mark when frames stop for a few seconds (a hang on hardware says where it stopped)
extern const char* volatile g_mainAt;
extern volatile unsigned g_mainFrames;
extern const char* volatile g_workerAt;     // the streaming thread's mark
#define MARK(where) (g_mainAt = (where))
void watchdogStart();
void watchdogStop();          // the quit (libctru's userAppExit hook calls it)
// A finer mark for a scope (a file read, a save write) on this thread's watchdog variable, the old
// one back when it ends: a hang inside an SD operation names itself in watchdog.txt. Main or
// streaming thread only (any other thread would write over the streaming thread's mark)
struct MarkScope
{
	const char* volatile* at;
	const char* saved;
	MarkScope(const char* now) : at(!sysIsMainThread() ? &g_workerAt : &g_mainAt), saved(*at) { *at = now; }
	~MarkScope() { *at = saved; }
};
// Crashes (data / prefetch aborts, running out of memory, std::terminate) write crash.txt with where
// the threads were; install on each thread (slot 0 main, 1 streaming)
void crashHandlerInstall(int slot);
