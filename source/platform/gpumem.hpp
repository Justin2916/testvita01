#pragma once

// Memory the GPU reads: vertex and index buffers, textures, render targets. Two pools on the Vita, each one block taken
// from the kernel at start and handed out here:
// - main: the console's main memory, uncached (the CPU's writes reach it without a cache flush, which a Vita game can't
//   ask for; reading it back on the CPU is slow, so nothing should). The 3DS's linear heap was its counterpart
// - cdram: the Vita's own video memory (128 MB), faster for the GPU: render targets, the display's buffers, and
//   textures kept for long (the 3DS's VRAM)
// The PC test build has plain memory for both (tools/test/native/native_stubs.cpp).
#include <cstddef>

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
