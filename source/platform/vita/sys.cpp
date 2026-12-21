// platform/sys.hpp on the Vita: the kernel's lightweight mutexes, event flags and threads, the RTC for the wall clock
#include "platform/sys.hpp"

#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/rtc.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <cstdlib>
#include <cstring>
#include <new>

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
};

static int threadEntry(SceSize, void* argp)
{
	SysThread* t = *(SysThread**)argp;
	t->fn(t->arg);
	return 0;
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

void sysThreadFree(SysThread* t)
{
	if (!t)
		return;
	sceKernelDeleteThread(t->id);
	delete t;
}

// ---- files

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
