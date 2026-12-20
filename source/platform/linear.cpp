#include "platform/linear.hpp"
#include "components/debug/debuglog.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

static SysRecursiveLock s_lock = {};
static std::vector<void*> s_frees;          // waiting for the GPU (linearRetire)
static std::vector<C3D_Tex> s_texDeletes;
static std::vector<C3D_Tex*> s_toVram;      // texToVramLater

void linearLockInit()
{
}

LinearGuard::LinearGuard()
{
	sysLock(&s_lock);
}

LinearGuard::~LinearGuard()
{
	sysUnlock(&s_lock);
}

bool linearReclaim()
{
	// Memory waiting for the GPU: on the main thread between frames, wait for it (an empty frame:
	// C3D_FrameBegin waits for the GPU, and refuses inside a frame)
	LinearGuard g;
	if (!sysIsMainThread() || (s_frees.empty() && s_texDeletes.empty()) || !C3D_FrameBegin(0))
		return false;
	linearRetire(true);
	gpuMemReclaim();
	C3D_FrameEnd(0);
	return true;
}

void* lockedLinearAlloc(size_t size)
{
	void* p = gpuMemAlloc(size);
	if (!p && linearReclaim())
		p = gpuMemAlloc(size);
	return p;
}

void lockedLinearFree(void* p)
{
	if (!p)
		return;
	LinearGuard g;
	s_frees.push_back(p);
}

void deferredTexDelete(C3D_Tex* tex)
{
	LinearGuard g;
	s_texDeletes.push_back(*tex);
	tex->data = nullptr;
	tex->native = nullptr;
	s_toVram.erase(std::remove(s_toVram.begin(), s_toVram.end(), tex), s_toVram.end());
}

// CDRAM left for what is made there later, whatever the long-kept pictures take: render targets and the display's
// buffers
static const size_t kCdramReserve = 24u << 20;

void texToVramLater(C3D_Tex* tex)
{
	LinearGuard g;
	if (std::find(s_toVram.begin(), s_toVram.end(), tex) == s_toVram.end())
		s_toVram.push_back(tex);
}

void texToVramNow()
{
	std::vector<C3D_Tex*> list;
	{
		LinearGuard g;
		list.swap(s_toVram);
	}
	u32 moved = 0;
	size_t bytes = 0;
	for (C3D_Tex* tex : list)
	{
		if (!tex->data || inVram(tex->data))
			continue;
		size_t size = C3D_TexCalcTotalSize(tex->size, tex->maxLevel);
		if (cdramAvail() < size + kCdramReserve)
			continue;
		void* v = cdramAlloc(size);
		if (!v)
			continue;
		// (the GPU is idle once this returns: the last frame is done)
		memcpy(v, tex->data, size);
		gpuMemFlush(v, size);
		void* old = tex->data;
		tex->data = v;
		gpuMemRelease(old);
		moved++;
		bytes += size;
	}
	if (moved)
		logf("cdram: %lu of %u pictures moved there (%lu KB), %lu KB left", (unsigned long)moved, (unsigned)list.size(),
			(unsigned long)(bytes / 1024), (unsigned long)(cdramAvail() / 1024));
}

// Three cells left behind are some thousands of pieces, a tenth of a second and more of the Vita's: a few of them each
// frame, unless somebody needs the memory now
void linearRetire(bool all)
{
#ifndef __vita__
	all = true;                        // (the PC's is quick, and its tests ask for the number now)
#endif
	LinearGuard g;
	const u64 from = sysTick();
	for (size_t n = 1; !s_frees.empty(); n++)
	{
		gpuMemRelease(s_frees.back());
		s_frees.pop_back();
		if (!all && n % 16 == 0 && sysTick() - from > kSysTickHz / 1000)
			break;
	}
	for (auto& t : s_texDeletes)
		C3D_TexDelete(&t);
	s_texDeletes.clear();
}

bool inVram(const void* p)
{
	return inCdram(p);
}
