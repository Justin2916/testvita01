// platform/gpumem.hpp on the Vita: two kernel memory blocks (main memory uncached, and CDRAM), each handed out by a
// best-fit allocator whose bookkeeping lives on the ordinary heap (the blocks are uncached: the CPU never reads them)
#include "platform/gpumem.hpp"
#include "platform/sys.hpp"
#include "platform/vita/gxm.hpp"
#include "components/debug/debuglog.hpp"

#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>
#include <map>
#include <unordered_map>

namespace
{
struct Pool
{
	const char* name = "";
	SceUID block = -1;
	uintptr_t base = 0;
	size_t size = 0, avail = 0;
	bool mapped = false;
	SysLock lock = {};
	std::map<uintptr_t, size_t> freeAt;                 // free stretches by where they start
	std::multimap<size_t, uintptr_t> freeBySize;        // ... and by size, for the best fit
	std::unordered_map<uintptr_t, size_t> used;         // what is handed out: where, how much

	void addFree(uintptr_t at, size_t n)
	{
		// (joined to the stretches on either side)
		auto next = freeAt.lower_bound(at);
		if (next != freeAt.end() && at + n == next->first)
		{
			n += next->second;
			dropBySize(next->first, next->second);
			next = freeAt.erase(next);
		}
		if (next != freeAt.begin())
		{
			auto prev = std::prev(next);
			if (prev->first + prev->second == at)
			{
				at = prev->first;
				n += prev->second;
				dropBySize(prev->first, prev->second);
				freeAt.erase(prev);
			}
		}
		freeAt[at] = n;
		freeBySize.emplace(n, at);
	}

	void dropBySize(uintptr_t at, size_t n)
	{
		auto range = freeBySize.equal_range(n);
		for (auto it = range.first; it != range.second; ++it)
			if (it->second == at)
			{
				freeBySize.erase(it);
				return;
			}
	}

	void* alloc(size_t n, size_t align)
	{
		if (!base || n == 0)
			return nullptr;
		n = (n + 15) & ~(size_t)15;
		if (align < 16)
			align = 16;
		SysLockGuard<SysLock> g(&lock);
		for (auto it = freeBySize.lower_bound(n); it != freeBySize.end(); ++it)
		{
			uintptr_t start = it->second, len = it->first;
			uintptr_t at = (start + align - 1) & ~(uintptr_t)(align - 1);
			if (at + n > start + len)
				continue;
			freeBySize.erase(it);
			freeAt.erase(start);
			if (at > start)
			{
				freeAt[start] = at - start;
				freeBySize.emplace(at - start, start);
			}
			if (start + len > at + n)
			{
				freeAt[at + n] = start + len - (at + n);
				freeBySize.emplace(start + len - (at + n), at + n);
			}
			used[at] = n;
			avail -= n;
			return (void*)at;
		}
		return nullptr;
	}

	bool release(void* p)
	{
		uintptr_t at = (uintptr_t)p;
		if (at < base || at >= base + size)
			return false;
		SysLockGuard<SysLock> g(&lock);
		auto it = used.find(at);
		if (it == used.end())
		{
			monitorOnce("gpumem-bad-free", "gpumem: %s pool: a free of %08lx, which it never handed out", name, (unsigned long)at);
			return true;
		}
		avail += it->second;
		addFree(at, it->second);
		used.erase(it);
		return true;
	}

	bool take(const char* poolName, SceKernelMemBlockType type, const size_t* sizes, size_t granule)
	{
		name = poolName;
		for (const size_t* s = sizes; *s; s++)
		{
			size_t want = (*s + granule - 1) & ~(granule - 1);
			SceUID id = sceKernelAllocMemBlock(poolName, type, want, nullptr);
			if (id < 0)
				continue;
			void* p = nullptr;
			if (sceKernelGetMemBlockBase(id, &p) < 0 || !p)
			{
				sceKernelFreeMemBlock(id);
				continue;
			}
			block = id;
			base = (uintptr_t)p;
			size = avail = want;
			freeAt.clear();
			freeBySize.clear();
			used.clear();
			addFree(base, size);
			return true;
		}
		return false;
	}

	void give()
	{
		if (mapped)
			sceGxmUnmapMemory((void*)base);
		if (block >= 0)
			sceKernelFreeMemBlock(block);
		block = -1;
		base = 0;
		size = avail = 0;
		mapped = false;
	}
};

Pool s_main, s_cdram;
}

// The sizes tried, biggest first: the game's heap (platform/vita/main.cpp) is taken before main runs, these from what
// is left. The 3DS had 32 MB of linear heap and 6 MB of VRAM; cells and textures have room to grow here
static const size_t kMainSizes[] = { 128u << 20, 96u << 20, 80u << 20, 64u << 20, 48u << 20, 32u << 20, 0 };
static const size_t kCdramSizes[] = { 112u << 20, 104u << 20, 96u << 20, 92u << 20, 88u << 20, 80u << 20, 64u << 20,
	32u << 20, 16u << 20, 0 };

bool gpuMemInit()
{
	// (#42, measurement: 1.8 s passed between the card's measuring and this line in #41's launches; which part)
	const u64 t0 = sysTimeMs();
	Gxm::startLibrary();       // (first: its own buffer comes from the same CDRAM)
	const u64 t1 = sysTimeMs();
	bool main = s_main.take("mw-gpu-main", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kMainSizes, 4096);
	const u64 t2 = sysTimeMs();
	bool cdram = s_cdram.take("mw-gpu-cdram", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, kCdramSizes, 256 * 1024);
	const u64 t3 = sysTimeMs();
	logf("gpumem: main %s %lu KB, cdram %s %lu KB (GXM started in %llu ms, main memory taken in %llu, cdram in %llu)",
		main ? "got" : "FAILED", (unsigned long)(s_main.size / 1024), cdram ? "got" : "FAILED",
		(unsigned long)(s_cdram.size / 1024), (unsigned long long)(t1 - t0), (unsigned long long)(t2 - t1),
		(unsigned long long)(t3 - t2));
	return main || cdram;
}

bool gpuMemMapForGpu()
{
	bool ok = true;
	for (Pool* p : { &s_main, &s_cdram })
		if (p->base && !p->mapped)
		{
			p->mapped = sceGxmMapMemory((void*)p->base, p->size, SCE_GXM_MEMORY_ATTRIB_RW) >= 0;
			ok = ok && p->mapped;
		}
	return ok;
}

void gpuMemExit()
{
	s_main.give();
	s_cdram.give();
}

void* gpuMemAlloc(size_t size, size_t align)
{
	return s_main.alloc(size, align);
}

void gpuMemRelease(void* p)
{
	if (p && !s_main.release(p))
		s_cdram.release(p);
}

unsigned long gpuMemAvail()
{
	return s_main.avail;
}

unsigned long gpuMemTotal()
{
	return s_main.size;
}

void gpuMemFlush(const void*, size_t)
{
	// (uncached memory: the CPU's writes only need to have left its write buffer)
	__sync_synchronize();
}

void* cdramAlloc(size_t size, size_t align)
{
	return s_cdram.alloc(size, align);
}

void cdramRelease(void* p)
{
	if (p && !s_cdram.release(p))
		s_main.release(p);
}

unsigned long cdramAvail()
{
	return s_cdram.avail;
}

unsigned long cdramTotal()
{
	return s_cdram.size;
}

bool gpuMemOwns(const void* p)
{
	uintptr_t a = (uintptr_t)p;
	return (s_main.base && a >= s_main.base && a < s_main.base + s_main.size) || inCdram(p);
}

bool inCdram(const void* p)
{
	uintptr_t a = (uintptr_t)p;
	return s_cdram.base && a >= s_cdram.base && a < s_cdram.base + s_cdram.size;
}
