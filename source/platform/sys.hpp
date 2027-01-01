#pragma once

// What the game asks of the system: its integer types, the clock, sleeping, locks and threads. The Vita build implements
// these in platform/vita/sys.cpp; the PC test build in tools/test/native/native_stubs.cpp (one thread there: a thread
// can't be made, and the game does that work on the spot).
#include <cstddef>
#include <cstdint>
#include <functional>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef volatile u8 vu8;
typedef volatile u32 vu32;

// ---- the clock

// A monotonic counter for timing frames and work: kSysTickHz counts a second (microseconds)
u64 sysTick();
static const u64 kSysTickHz = 1000000ULL;
inline float sysTicksToMs(u64 ticks) { return (float)ticks * 1000.0f / (float)kSysTickHz; }
// The Vita's frame rate limit, frames a second (60: none past the screen's): the display queue's callback keeps each
// frame up for the refreshes its share comes to (platform/vita/gxm.cpp; set by C3D_FrameRate)
inline volatile int g_frameCapFps = 60;
// How capped frames went up (gxm.cpp's display callback, read by the display's line a second): the refreshes each stayed
// up (1, 2, 3, 4 and more), those that missed their refresh, and the times the game's clock was set back to the wall's
struct PaceCounts { volatile u32 held[4]; volatile u32 late; volatile u32 resynced; };
inline PaceCounts g_pace = {};
// The game's time step (engine.cpp): capped, matched to the refreshes the frame will be up for; else as measured
float displayPacedDt(float measured);

// Where a cell's load went, on the thread loading it (readLevelCell logs it): its pictures read from the data
// files, decoded, made into textures for the GPU, how many and their bytes
struct LoadSplit
{
	u64 texRead = 0, texDecode = 0, texMake = 0;
	int textures = 0;
	u64 texBytes = 0;
	// (what its card reads cost, every file it read: components/vfs/iostats.hpp)
	u64 ioWait = 0, ioSeek = 0, ioRead = 0, ioOpen = 0, ioBytes = 0;
	int ioReads = 0, ioOverlapped = 0;
};
// What each thread keeps for itself: its cell's load split, its name, its row of card reads (iostats.cpp). Not
// thread_local: the Vita's threads made by sceKernelCreateThread share one copy of a thread_local (#29's logs: every
// card read filed under main, a distant build's card time counting the stream thread's reads), so a small table by
// thread id instead (platform/vita/sys.cpp). A thread past the table gets a shared spare (its figures mixed, no harm)
struct ThreadSlot
{
	LoadSplit split;
	const char* name = nullptr;      // as sysThreadCreate was given it (null on the main thread and in the PC build)
	void* ioRow = nullptr;           // (iostats.cpp's)
	u64 ioTicks = 0;                 // all its card reads' time (ioThreadTicks)
};
ThreadSlot& sysThreadSlot();
inline LoadSplit& loadSplit() { return sysThreadSlot().split; }

// The wall clock, local time, in milliseconds since 1 January 1900 (a save's date is made from it). Also used for
// durations a millisecond is fine enough for
u64 sysTimeMs();
// (#38) How long the console has been switched on, in milliseconds (the Vita's system time; the PC's steady clock). The
// log says it at the start, so a launch straight after a restart (the system's file cache empty) tells itself apart
u64 sysUptimeMs();
// (#38) Tells the console someone is there: its sleep timer and its screen's dimming and switching off start over (each
// call holds them off for their whole wait). Called each second only while the benchmark runs, which presses no button
void sysStayAwake();

void sysSleepNs(s64 ns);

// ---- locks

// A lock that needs no setting up: zeroed (a static, or sysLockInit) it is ready and unlocked. Not recursive: the
// thread that holds it must not take it again (SysRecursiveLock for that)
struct SysLock
{
	volatile int state;                 // (0: not made yet, 1: being made, 2: ready)
	alignas(8) unsigned char work[32];  // (the Vita's lightweight mutex)
};
void sysLockInit(SysLock* l);
void sysLock(SysLock* l);
void sysUnlock(SysLock* l);
bool sysTryLock(SysLock* l);            // true: taken

// The same, but the thread holding it may take it again (each take let go of in turn)
struct SysRecursiveLock
{
	volatile int state;
	alignas(8) unsigned char work[32];
};
void sysLock(SysRecursiveLock* l);
void sysUnlock(SysRecursiveLock* l);

// A scope that holds a lock
template <class L> struct SysLockGuard
{
	L* l;
	explicit SysLockGuard(L* lock) : l(lock) { sysLock(l); }
	~SysLockGuard() { sysUnlock(l); }
	SysLockGuard(const SysLockGuard&) = delete;
	SysLockGuard& operator=(const SysLockGuard&) = delete;
};

// A one-shot signal one thread waits on and another raises: sticky (once signalled it stays so)
struct SysEvent
{
	volatile int state;
	int id;
};
void sysEventInit(SysEvent* e);
void sysEventSignal(SysEvent* e);
bool sysEventWait(SysEvent* e, s64 timeoutNs);    // true: signalled; false: the time ran out
void sysEventFree(SysEvent* e);

// ---- threads

// Which core a thread runs on. The Vita gives a game three: the main thread has the first, cells stream in on the
// second, the sound is mixed on the third
enum SysCore
{
	CORE_ANY,
	CORE_MAIN,
	CORE_STREAM,
	CORE_AUDIO,
};

struct SysThread;
// A thread running fn(arg), at the calling thread's priority plus priorityBelow (more: runs less often, as the 3DS's
// numbers). nullptr: it couldn't be made (the PC test build always: the caller does the work itself)
SysThread* sysThreadCreate(void (*fn)(void*), void* arg, size_t stackBytes, int priorityBelow, SysCore core,
	const char* name);
// Waits for it to end, at most timeoutNs (negative: for ever). True: it has ended (then sysThreadFree it)
bool sysThreadJoin(SysThread* t, s64 timeoutNs);
// Whether it has ended, without waiting: then sysThreadJoin returns at once. (#34: a thread that has said it is done still
// has to end, and on a core busy with higher threads that can wait: the world map's 0.65 s behind the cells', the game
// waiting in the join.) True as well when it can't tell: the join decides, as before
bool sysThreadEnded(SysThread* t);
// Threads made this session, and the times one was given no C library state and had to ask again (platform/vita/sys.cpp;
// 0 on the PC). sysThreadTableTest: the hardware check, count threads one after another, each opening a file
int sysThreadsMade();
int sysLibcStateRetries();
void sysThreadTableTest(int count);
void sysThreadFree(SysThread* t);
// The game's main thread (the one appMain runs on) is the caller
bool sysIsMainThread();
// Run time so far of the main thread and of every name sysThreadCreate was given (a name's threads summed, those
// that ended too), in microseconds as the kernel counts it: how busy each core's work is (iostats' 10 s lines)
struct SysThreadBusy
{
	const char* name;
	u64 us;
};
int sysThreadBusy(SysThreadBusy* out, int max);
// The calling thread, as a number no other running thread has
uintptr_t sysThreadSelf();
// The game's heap (malloc / new): its whole size, set before main runs (the Vita: platform/vita/boot.cpp)
size_t sysHeapBytes();
// Called once on the main thread, first thing (it notes which thread that is)
void sysInit();

// ---- files

// Each entry of a folder (not . and ..), with whether it is a folder itself. False: no such folder. (The Vita reads a
// folder's entries with their kind in one call: no stat for each, which a Data Files of thousands took seconds over)
bool sysListDir(const char* path, const std::function<void(const char* name, bool isDir)>& fn);
// The same with each entry's size and last change (the card's own date, packed to compare: not a time to read). The
// Data Files list's key (components/vfs/manager.cpp)
struct SysDirEntry
{
	const char* name;
	bool isDir;
	u64 size, mtime;
};
bool sysListDirStat(const char* path, const std::function<void(const SysDirEntry&)>& fn);
