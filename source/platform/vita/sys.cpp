// platform/sys.hpp on the Vita: the kernel's lightweight mutexes, event flags and threads, the RTC for the wall clock
#include "platform/sys.hpp"

#include "components/debug/debuglog.hpp"

#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/rtc.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <vitasdk/utils.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

// (newlib's: the calling thread's C library state, null when its table refused one; sys/reent.h)
extern "C" struct _reent* __getreent(void);

static_assert(sizeof(SceKernelLwMutexWork) == sizeof(SysLock::work), "SysLock's room for the mutex");

static int s_mainThread = -1;

void sysInit()
{
	s_mainThread = sceKernelGetThreadId();
}

bool sysIsMainThread()
{
	return sceKernelGetThreadId() == s_mainThread;
}

uintptr_t sysThreadSelf()
{
	return (uintptr_t)sceKernelGetThreadId();
}

extern "C" int _newlib_heap_size_user;     // (platform/vita/boot.cpp)

size_t sysHeapBytes()
{
	return (size_t)_newlib_heap_size_user;
}

u64 sysTick()
{
	return sceKernelGetProcessTimeWide();
}

// SceRtcTick counts microseconds from 1 January of year 1; 1 January 1900 is 693595 days on
static const u64 kRtc1900Us = 693595ULL * 86400ULL * 1000000ULL;

u64 sysUptimeMs()
{
	const SceInt64 us = sceKernelGetSystemTimeWide();
	return us > 0 ? (u64)us / 1000ULL : 0;
}

void sysStayAwake()
{
	sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
	sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
	sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_DIMMING);
}

u64 sysTimeMs()
{
	SceRtcTick utc, local;
	if (sceRtcGetCurrentTick(&utc) < 0)
		return 0;
	if (sceRtcConvertUtcToLocalTime(&utc, &local) < 0)
		local = utc;
	return local.tick > kRtc1900Us ? (local.tick - kRtc1900Us) / 1000ULL : 0;
}

void sysSleepNs(s64 ns)
{
	sceKernelDelayThread(ns > 0 ? (SceUInt)(ns / 1000) : 0);
}

// ---- locks: made on first use, so a zeroed one is ready (a static needs no constructor, as the 3DS's LightLock)

static void lockMake(volatile int* state, unsigned char* work, unsigned attr)
{
	int expected = 0;
	if (__atomic_compare_exchange_n(state, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
	{
		sceKernelCreateLwMutex((SceKernelLwMutexWork*)work, "mwlock", attr, 0, nullptr);
		__atomic_store_n(state, 2, __ATOMIC_RELEASE);
		return;
	}
	while (__atomic_load_n(state, __ATOMIC_ACQUIRE) != 2)
		sceKernelDelayThread(10);
}

static inline void lockReady(volatile int* state, unsigned char* work, unsigned attr)
{
	if (__atomic_load_n(state, __ATOMIC_ACQUIRE) != 2)
		lockMake(state, work, attr);
}

void sysLockInit(SysLock* l)
{
	// (a lock set up again while nobody holds it: made already, it stays)
	if (__atomic_load_n(&l->state, __ATOMIC_ACQUIRE) != 2)
		memset(l, 0, sizeof(*l));
}

void sysLock(SysLock* l)
{
	lockReady(&l->state, l->work, 0);
	sceKernelLockLwMutex((SceKernelLwMutexWork*)l->work, 1, nullptr);
}

void sysUnlock(SysLock* l)
{
	sceKernelUnlockLwMutex((SceKernelLwMutexWork*)l->work, 1);
}

bool sysTryLock(SysLock* l)
{
	lockReady(&l->state, l->work, 0);
	return sceKernelTryLockLwMutex((SceKernelLwMutexWork*)l->work, 1) == 0;
}

void sysLock(SysRecursiveLock* l)
{
	lockReady(&l->state, l->work, SCE_KERNEL_MUTEX_ATTR_RECURSIVE);
	sceKernelLockLwMutex((SceKernelLwMutexWork*)l->work, 1, nullptr);
}

void sysUnlock(SysRecursiveLock* l)
{
	sceKernelUnlockLwMutex((SceKernelLwMutexWork*)l->work, 1);
}

// ---- events: an event flag, bit 0

void sysEventInit(SysEvent* e)
{
	e->id = sceKernelCreateEventFlag("mwevent", 0, 0, nullptr);
	e->state = e->id >= 0 ? 2 : 0;
}

void sysEventSignal(SysEvent* e)
{
	if (e->state == 2)
		sceKernelSetEventFlag(e->id, 1);
}

bool sysEventWait(SysEvent* e, s64 timeoutNs)
{
	if (e->state != 2)
		return false;
	SceUInt timeout = timeoutNs > 0 ? (SceUInt)(timeoutNs / 1000) : 0;
	unsigned int bits = 0;
	return sceKernelWaitEventFlag(e->id, 1, SCE_EVENT_WAITOR, &bits, timeoutNs < 0 ? nullptr : &timeout) == 0;
}

void sysEventFree(SysEvent* e)
{
	if (e->state == 2)
		sceKernelDeleteEventFlag(e->id);
	e->state = 0;
}

// ---- threads

struct SysThread
{
	SceUID id;
	void (*fn)(void*);
	void* arg;
	const char* name;
};

// Busy time by thread name (sysThreadBusy): a thread that ended adds its run time to its name's total, a running one is
// asked for its own; the stream jobs, the people and dress workers come and go, each name one total
namespace
{
struct BusyRow
{
	const char* name;
	u64 ended;                 // run time of the threads of this name that have ended (the kernel's runClocks, microseconds)
	SceUID live[4];            // running ones
};
BusyRow s_busy[16];
int s_busyCount = 0;
SysLock s_busyLock = {};

BusyRow* busyRow(const char* name)
{
	for (int i = 0; i < s_busyCount; i++)
		if (strcmp(s_busy[i].name, name) == 0)
			return &s_busy[i];
	if (s_busyCount >= 16)
		return nullptr;
	BusyRow& r = s_busy[s_busyCount++];
	r.name = name;
	r.ended = 0;
	for (auto& id : r.live)
		id = -1;
	return &r;
}

u64 runTime(SceUID id)
{
	SceKernelThreadInfo info;
	memset(&info, 0, sizeof(info));
	info.size = sizeof(info);
	return sceKernelGetThreadInfo(id, &info) >= 0 ? (u64)info.runClocks : 0;
}
}

// The threads' own slots (sys.hpp's ThreadSlot): claimed by a thread's id the first time it asks, given back when a
// sysThreadCreate thread ends. Looked up without a lock: an id is written once by the thread that claims the slot
namespace
{
const int kSlots = 32;
std::atomic<int> s_slotId[kSlots];
ThreadSlot s_slot[kSlots + 1];      // (the last: the spare for any past the table)

int claimSlot(SceUID me)
{
	for (int i = 0; i < kSlots; i++)
		if (s_slotId[i].load(std::memory_order_acquire) == me)
			return i;
	for (int i = 0; i < kSlots; i++)
	{
		int free = 0;
		if (s_slotId[i].compare_exchange_strong(free, me, std::memory_order_acq_rel))
		{
			s_slot[i] = ThreadSlot();      // (only its owner touches a slot: cleared once it's ours)
			return i;
		}
	}
	return kSlots;
}
}

ThreadSlot& sysThreadSlot()
{
	return s_slot[claimSlot(sceKernelGetThreadId())];
}

// The C library's state for each thread (errno, its stdio state: newlib's reent) comes from a table of 256 in VitaSDK's
// newlib (sys/vita/threading.c), and a thread that just returns never gives its entry back. Once the table filled, the
// call that swept the ended threads' entries out returned no state at all (a bug there: the entry it found is never set
// up), and the next C library call on that thread to touch errno wrote through a null pointer. #30's two town crashes
// (mw-people, in fopen's _open_r, a long session that had made over 600 threads). So each thread's entry is handed back
// as its very last step, and one that is given no state asks again (the sweep has made room by then)
static std::atomic<int> s_threadsMade{ 0 }, s_libcRetries{ 0 };

int sysThreadsMade() { return s_threadsMade.load(); }
int sysLibcStateRetries() { return s_libcRetries.load(); }

static void libcStateEnsure(const char* name)
{
	if (__getreent())
		return;
	const int n = ++s_libcRetries;
	if (__getreent())
		logf("threads: the C library had no state for %s, given it on asking again (%d this session)", name, n);
}

static int threadEntry(SceSize, void* argp)
{
	SysThread* t = *(SysThread**)argp;
	const SceUID me = sceKernelGetThreadId();
	s_threadsMade++;
	libcStateEnsure(t->name ? t->name : "mwthread");
	const int slot = claimSlot(me);
	s_slot[slot].name = t->name;
	const char* name = t->name ? t->name : "mwthread";
	{
		SysLockGuard<SysLock> g(&s_busyLock);
		if (BusyRow* r = busyRow(name))
			for (auto& id : r->live)
				if (id < 0)
				{
					id = me;
					break;
				}
	}
	t->fn(t->arg);
	{
		SysLockGuard<SysLock> g(&s_busyLock);
		if (BusyRow* r = busyRow(name))
			for (auto& id : r->live)
				if (id == me)
				{
					r->ended += runTime(me);
					id = -1;
				}
	}
	if (slot < kSlots)
		s_slotId[slot].store(0, std::memory_order_release);
	// (last: no C library call may follow it on this thread, or a fresh entry is taken again)
	vitasdk_delete_thread_reent(0);
	return 0;
}

// The hardware check of the above (ux0:data/vitawind/threadtest present: engine.cpp): more threads than the table holds,
// one after another, each opening a file as the creature loader did. With the entries handed back none is refused
static void testThread(void* arg)
{
	FILE* f = fopen("app0:sce_sys/param.sfo", "rb");
	if (f)
	{
		((std::atomic<int>*)arg)->fetch_add(1);
		fclose(f);
	}
}

void sysThreadTableTest(int count)
{
	std::atomic<int> opened{ 0 };
	const int retriesBefore = s_libcRetries.load(), madeBefore = s_threadsMade.load();
	const u64 from = sysTimeMs();
	int made = 0;
	for (int i = 0; i < count; i++)
	{
		SysThread* t = sysThreadCreate(testThread, &opened, 16 * 1024, 1, CORE_STREAM, "mw-threadtest");
		if (!t)
			continue;
		made++;
		sysThreadJoin(t, -1);
		sysThreadFree(t);
	}
	logf("threads: test: %d of %d threads made, %d opened a file, %d refused the C library's state (%d made before it), %llu ms",
		made, count, opened.load(), s_libcRetries.load() - retriesBefore, madeBefore, (unsigned long long)(sysTimeMs() - from));
}

int sysThreadBusy(SysThreadBusy* out, int max)
{
	SysLockGuard<SysLock> g(&s_busyLock);
	int n = 0;
	if (n < max)
		out[n++] = SysThreadBusy{ "main", runTime(s_mainThread) };
	for (int i = 0; i < s_busyCount && n < max; i++)
	{
		u64 us = s_busy[i].ended;
		for (SceUID id : s_busy[i].live)
			if (id >= 0)
				us += runTime(id);
		out[n++] = SysThreadBusy{ s_busy[i].name, us };
	}
	return n;
}

static int coreMask(SysCore core)
{
	switch (core)
	{
	case CORE_MAIN: return SCE_KERNEL_CPU_MASK_USER_0;
	case CORE_STREAM: return SCE_KERNEL_CPU_MASK_USER_1;
	case CORE_AUDIO: return SCE_KERNEL_CPU_MASK_USER_2;
	default: return SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT;
	}
}

SysThread* sysThreadCreate(void (*fn)(void*), void* arg, size_t stackBytes, int priorityBelow, SysCore core,
	const char* name)
{
	SysThread* t = new (std::nothrow) SysThread();
	if (!t)
		return nullptr;
	t->fn = fn;
	t->arg = arg;
	t->name = name;               // (the callers' names are literals)
	// (the kernel's numbers run 64, the highest a game may have, to 191: more is lower, as on the 3DS)
	int prio = sceKernelGetThreadCurrentPriority() + priorityBelow;
	prio = prio < 64 ? 64 : prio > 191 ? 191 : prio;
	// (stacks a whole number of 4 KB pages, 16 KB at least)
	size_t stack = stackBytes < 16 * 1024 ? 16 * 1024 : (stackBytes + 4095) & ~(size_t)4095;
	t->id = sceKernelCreateThread(name ? name : "mwthread", threadEntry, prio, stack, 0, coreMask(core), nullptr);
	if (t->id < 0)
	{
		delete t;
		return nullptr;
	}
	if (sceKernelStartThread(t->id, sizeof(t), &t) < 0)
	{
		sceKernelDeleteThread(t->id);
		delete t;
		return nullptr;
	}
	return t;
}

bool sysThreadJoin(SysThread* t, s64 timeoutNs)
{
	if (!t)
		return true;
	SceUInt timeout = timeoutNs > 0 ? (SceUInt)(timeoutNs / 1000) : 0;
	int status = 0;
	return sceKernelWaitThreadEnd(t->id, &status, timeoutNs < 0 ? nullptr : &timeout) >= 0;
}

bool sysThreadEnded(SysThread* t)
{
	if (!t)
		return true;
	SceKernelThreadInfo info;
	memset(&info, 0, sizeof(info));
	info.size = sizeof(info);
	if (sceKernelGetThreadInfo(t->id, &info) < 0)
		return true;
	// (dormant: its function returned and it ended; deleted or dead: it won't run again either way)
	return (info.status & (SCE_THREAD_DORMANT | SCE_THREAD_DELETED | SCE_THREAD_DEAD)) != 0;
}

void sysThreadFree(SysThread* t)
{
	if (!t)
		return;
	sceKernelDeleteThread(t->id);
	delete t;
}

// ---- files

bool sysListDirStat(const char* path, const std::function<void(const SysDirEntry&)>& fn)
{
	SceUID d = sceIoDopen(path);
	if (d < 0)
		return false;
	SceIoDirent e;
	memset(&e, 0, sizeof(e));
	while (sceIoDread(d, &e) > 0)
	{
		if (strcmp(e.d_name, ".") != 0 && strcmp(e.d_name, "..") != 0)
		{
			const SceDateTime& t = e.d_stat.st_mtime;
			const u64 when = ((((((u64)t.year * 13 + t.month) * 32 + t.day) * 24 + t.hour) * 60 + t.minute) * 60 + t.second)
				* 1000000ULL + t.microsecond;
			fn(SysDirEntry{ e.d_name, SCE_S_ISDIR(e.d_stat.st_mode), (u64)e.d_stat.st_size, when });
		}
		memset(&e, 0, sizeof(e));
	}
	sceIoDclose(d);
	return true;
}

bool sysListDir(const char* path, const std::function<void(const char* name, bool isDir)>& fn)
{
	SceUID d = sceIoDopen(path);
	if (d < 0)
		return false;
	SceIoDirent e;
	memset(&e, 0, sizeof(e));
	while (sceIoDread(d, &e) > 0)
	{
		if (strcmp(e.d_name, ".") != 0 && strcmp(e.d_name, "..") != 0)
			fn(e.d_name, SCE_S_ISDIR(e.d_stat.st_mode));
		memset(&e, 0, sizeof(e));
	}
	sceIoDclose(d);
	return true;
}
