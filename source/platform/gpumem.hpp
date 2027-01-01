#pragma once

// Memory the GPU reads: vertex and index buffers, textures, render targets. Two pools on the Vita, each one block taken
// from the kernel at start and handed out here:
// - main: the console's main memory, uncached (the CPU's writes reach it without a cache flush, which a Vita game can't
//   ask for; reading it back on the CPU is slow, so nothing should). The 3DS's linear heap was its counterpart
// - cdram: the Vita's own video memory (128 MB), faster for the GPU: render targets, the display's buffers, and
//   textures kept for long (the 3DS's VRAM)
// The PC test build has plain memory for both (tools/test/native/native_stubs.cpp).
#include <cstddef>
#include <cstdlib>

// Takes the two blocks (sizes chosen from what the system will give; logged). False: none could be had
bool gpuMemInit();
// The blocks handed to GXM to read (and write: render targets): once sceGxmInitialize has run
bool gpuMemMapForGpu();
void gpuMemExit();

// From the main pool; nullptr when it is full (a texture or a cell left out, as on the 3DS). Any thread
void* gpuMemAlloc(size_t size, size_t align = 128);
void gpuMemRelease(void* p);
unsigned long gpuMemAvail();             // bytes free in the main pool (unsigned long: the log formats are the 3DS's %lu)
unsigned long gpuMemTotal();
// CPU writes to GPU memory are visible to the GPU from here on (a barrier: the memory is uncached)
void gpuMemFlush(const void* p, size_t n);

// A buffer on its way to GPU memory, in the CPU's own cached memory: read and decoded here, then copied over once. The
// Vita's GPU memory is uncached for the CPU (main memory USER_RW_UNCACHE, CDRAM): every read of it is a trip to RAM, and
// a cell's batches decoded in place there (planes, three delta passes, indices) took ~540 ms a cell of the ~730 its read
// took. malloc, not new: outside any cell's arena. get() is nullptr when there's no room (then in place, as before)
struct GpuStage
{
	unsigned char* p = nullptr;
	size_t cap = 0;
	unsigned char* get(size_t n)
	{
		if (n > cap)
		{
			std::free(p);
			p = (unsigned char*)std::malloc(n);
			cap = p ? n : 0;
		}
		return p;
	}
	GpuStage() = default;
	GpuStage(const GpuStage&) = delete;
	GpuStage& operator=(const GpuStage&) = delete;
	~GpuStage() { std::free(p); }
};

// From the CDRAM pool
void* cdramAlloc(size_t size, size_t align = 256);
void cdramRelease(void* p);
unsigned long cdramAvail();
unsigned long cdramTotal();
// Textures let go stay until the GPU has drawn the frames that used them: this waits for that and gives them back now (the
// main thread, between frames)
void gpuMemReclaim();
// In either pool (what the GPU can read)
bool gpuMemOwns(const void* p);
bool inCdram(const void* p);

// The combiner states this console has met before made ready, their programs read or compiled, while the start shows
// (platform/vita/legacygpu.cpp): not when play first meets them
void gpuPrewarmShaders();
