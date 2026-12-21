// platform/movieplayer.hpp on the Vita: SceAvPlayer, which decodes in hardware on threads of its own. Its pictures are YUV, read
// by the GPU as they lie (a texture format with the conversion in it); its sound goes out on the background music's port
#include "platform/movieplayer.hpp"

#include <psp2/audioout.h>
#include <psp2/avplayer.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/sysmodule.h>
#include <malloc.h>
#include <cstring>

#include "components/debug/debuglog.hpp"
#include "platform/sys.hpp"
#include "platform/vita/gxm.hpp"

namespace
{
SceAvPlayerHandle s_player = 0;
bool s_open = false;
u64 s_began = 0;
SysThread* s_sound = nullptr;
volatile bool s_run = false;
C3D_Tex s_tex;
Gxm::Texture s_picture;
int s_frames = 0;

void* allocate(void*, uint32_t align, uint32_t size)
{
	void* p = memalign(align, size);
	if (!p)
		logf("movie: no memory for the player (%u KB, aligned to %u)", (unsigned)(size / 1024), (unsigned)align);
	return p;
}
// What the player says of itself: its state (1 stopped, 2 ready, 3 playing, 4 paused, 5 buffering), or 0x20 and an error
void happened(void*, int32_t id, int32_t source, void* data)
{
	if (id == 0x20)
		logf("movie: the player warns, stream %d, %08x", (int)source, data ? *(unsigned*)data : 0u);
}
void release(void*, void* p) { free(p); }
// The decoder writes them itself, so the memory lies in one piece in the console too, on the boundary it asks for (1 MB): a
// part of the game's own CDRAM isn't sure to, and the player stopped at once with it (2026-12-16). The system keeps 26 MB of
// such memory apart, which nothing else here uses. Each its own block, mapped for the GPU to draw from
struct Block { void* at; SceUID id; };
Block s_blocks[16];

void* allocatePicture(void*, uint32_t align, uint32_t size)
{
	const u32 mb = 1u << 20;
	size = (size + mb - 1) & ~(mb - 1);
	SceKernelAllocMemBlockOpt opt;
	memset(&opt, 0, sizeof(opt));
	opt.size = sizeof(opt);
	opt.attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT;
	opt.alignment = align > mb ? align : mb;
	// (this kind lies on 1 MB of itself, and refuses to be told so: 80020005)
	const SceUID id = sceKernelAllocMemBlock("mw-movie", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, size, align > mb ? &opt : nullptr);
	void* p = nullptr;
	if (id >= 0 && sceKernelGetMemBlockBase(id, &p) >= 0 && p && sceGxmMapMemory(p, size, SCE_GXM_MEMORY_ATTRIB_RW) >= 0)
		for (Block& b : s_blocks)
			if (!b.at)
			{
				b = { p, id };
				return p;
			}
	logf("movie: no memory for pictures (%u KB, aligned to %u KB: %08x)", (unsigned)(size / 1024), (unsigned)(opt.alignment / 1024), (unsigned)id);
	if (id >= 0)
		sceKernelFreeMemBlock(id);
	return nullptr;
}
void releasePicture(void*, void* p)
{
	for (Block& b : s_blocks)
		if (b.at && b.at == p)
		{
			sceGxmUnmapMemory(p);
			sceKernelFreeMemBlock(b.id);
			b = { nullptr, -1 };
		}
}

void soundThread(void*)
{
	int port = -1, rate = 0, channels = 0, grain = 0;
	while (s_run)
	{
		SceAvPlayerFrameInfo f;
		memset(&f, 0, sizeof(f));
		if (!sceAvPlayerIsActive(s_player) || !sceAvPlayerGetAudioData(s_player, &f))
		{
			sysSleepNs(5000000);
			continue;
		}
		const int c = f.details.audio.channelCount, r = f.details.audio.sampleRate, n = c > 0 ? (int)(f.details.audio.size / (c * 2)) : 0;
		if (n <= 0)
			continue;
		if (port < 0 || r != rate || c != channels || n != grain)
		{
			if (port >= 0)
				sceAudioOutReleasePort(port);
			port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, n, r, c == 1 ? SCE_AUDIO_OUT_MODE_MONO : SCE_AUDIO_OUT_MODE_STEREO);
			rate = r, channels = c, grain = n;
			if (port < 0)
				logf("movie: no sound port for %d Hz, %d channels, %d samples (%08x)", r, c, n, (unsigned)port);
		}
		if (port >= 0)
			sceAudioOutOutput(port, f.pData);         // (until the port takes it: that paces the thread)
		else
			sysSleepNs(5000000);
	}
	if (port >= 0)
		sceAudioOutReleasePort(port);
}
}

bool movieOpen(const char* path)
{
	movieClose();
	if (!Gxm::ready())
		return false;
	static bool loaded = false;
	if (!loaded)
	{
		const int r = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
		if (r < 0)
		{
			logf("movie: the system's player didn't load (%08x)", (unsigned)r);
			return false;
		}
		loaded = true;
	}
	SceAvPlayerInitData d;
	memset(&d, 0, sizeof(d));
	d.memoryReplacement.allocate = allocate;
	d.memoryReplacement.deallocate = release;
	d.memoryReplacement.allocateTexture = allocatePicture;
	d.memoryReplacement.deallocateTexture = releasePicture;
	d.eventReplacement.eventCallback = happened;
	d.basePriority = 0xA0;
	d.numOutputVideoFrameBuffers = 4;           // (one on the display, one being drawn, the rest being filled)
	d.autoStart = SCE_TRUE;
	d.defaultLanguage = "eng";
	s_player = sceAvPlayerInit(&d);
	// (a handle is an address, which as an int is negative too)
	if (s_player == 0 || ((u32)s_player & 0xFFFF0000u) == 0x806A0000u)
	{
		logf("movie: the system's player didn't start (%08x)", (unsigned)s_player);
		return false;
	}
	const int r = sceAvPlayerAddSource(s_player, path);
	if (r < 0)
	{
		logf("movie: %s didn't open (%08x)", path, (unsigned)r);
		sceAvPlayerClose(s_player);
		return false;
	}
	s_open = true;
	s_began = sysTimeMs();
	s_frames = 0;
	s_picture = Gxm::Texture();
	s_run = true;
	SceKernelFreeMemorySizeInfo left;
	memset(&left, 0, sizeof(left));
	left.size = sizeof(left);
	sceKernelGetFreeMemorySize(&left);
	logf("movie: opened; the system has %d KB main, %d KB cdram, %d KB phycont left", left.size_user / 1024, left.size_cdram / 1024, left.size_phycont / 1024);
	s_sound = sysThreadCreate(soundThread, nullptr, 32 * 1024, -4, CORE_AUDIO, "mw-movie");
	return true;
}

bool movieGoes()
{
	if (!s_open)
		return false;
	// (it reads the file's head first: not going yet for a moment)
	return sceAvPlayerIsActive(s_player) || (s_frames == 0 && sysTimeMs() - s_began < 4000);
}

C3D_Tex* moviePicture()
{
	if (!s_open)
		return nullptr;
	SceAvPlayerFrameInfo f;
	memset(&f, 0, sizeof(f));
	if (sceAvPlayerIsActive(s_player) && sceAvPlayerGetVideoData(s_player, &f) && f.pData)
	{
		const u32 w = f.details.video.width, h = f.details.video.height;
		const int r = sceGxmTextureInitLinear(&s_picture.gxm, f.pData, SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC1, w, h, 0);
		if (r < 0)
			monitorOnce("movie-picture", "movie: a %ux%u picture can't be drawn (%08x)", (unsigned)w, (unsigned)h, (unsigned)r);
		s_picture.width = w, s_picture.height = h, s_picture.levels = 1;
		s_picture.valid = r >= 0;
		s_tex = C3D_Tex();
		s_tex.width = (u16)w, s_tex.height = (u16)h;
		s_tex.filter = GPU_LINEAR;
		s_tex.wrapS = s_tex.wrapT = GPU_CLAMP_TO_EDGE;
		s_tex.native = &s_picture;
		if (s_frames++ == 0)
			logf("movie: first picture after %llu ms, %ux%u", sysTimeMs() - s_began, (unsigned)w, (unsigned)h);
	}
	return s_picture.valid ? &s_tex : nullptr;
}

void movieClose()
{
	if (!s_open)
		return;
	s_open = false;
	s_run = false;
	sceAvPlayerStop(s_player);
	if (s_sound)
	{
		sysThreadJoin(s_sound, -1);
		sysThreadFree(s_sound);
		s_sound = nullptr;
	}
	Gxm::finish();                              // (the last pictures are still being drawn from)
	s_picture = Gxm::Texture();
	sceAvPlayerClose(s_player);
	logf("movie: closed after %llu ms, %d pictures shown", sysTimeMs() - s_began, s_frames);
}
