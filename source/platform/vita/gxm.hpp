#pragma once

// The Vita's GPU through GXM, set up once: the context, the display's three buffers and its queue, a depth buffer, the
// shader patcher, the shaders (Cg, source/platform/vita/shaders), per-frame scratch memory and textures. What draws
// with it (the diagnostic screen now, the renderer next) builds on these.
//
// The shaders: the VPK's own compiled copy (app0:shaders/<name>-<hash>.gxp) when it has one, else the copy compiled on
// this console before (ux0:data/vitawind/shaders), else compiled now with the console's own Cg compiler (libshacccg.suprx
// in ur0:data, which players extract with ShaRKBR33D) and kept. <hash> is the source's, so a changed shader compiles
// again. A developer's console fills ux0:data/vitawind/shaders; copied into vita/shaders, the VPK carries them and players
// need no compiler (VITA.md).
#include <psp2/gxm.h>

#include "platform/sys.hpp"

struct Image;

namespace Gxm
{
static const int kScreenW = 960, kScreenH = 544;

// GXM itself, before gpuMemInit takes its pools (which calls this): GXM sets its 16 MB parameter buffer aside in CDRAM,
// and fails (805b0002) when the pools already hold all of it
bool startLibrary();
// The rest, in the pools
bool init();
void shutdown();
bool ready();
// Why init failed, for the screen that says so
const char* failure();
// The display's samples a pixel (Options > Picture > Antialiasing, read by init): what a program drawn on it is made for.
// Pictures drawn to textures have one
SceGxmMultisampleMode multisample();

SceGxmContext* context();
SceGxmShaderPatcher* patcher();
// Programs compiled this session (none read from the VPK or the card)
int compiledCount();
// Capped frame pacing: how many refreshes frame number `frame` stays up at `cap` frames a second (40: 1 and 2 by turns),
// and the game's time step for the frame about to be built, matched to when it will be seen (measured: the wall clock's)
u32 paceHold(u32 frame, int cap);
float paceDt(float measured);

// A shader by its file's name (draw2d_v for shaders/draw2d_v.cg), registered with the patcher. nullptr: it neither
// loaded nor compiled (the log says why)
const SceGxmProgram* program(const char* name, SceGxmShaderPatcherId* id = nullptr);
// The same from a source made here (a variant with defines, a combiner state's): kept under the name, which ends _v or _f
const SceGxmProgram* programFrom(const char* name, const char* source, SceGxmShaderPatcherId* id = nullptr);
// A shader file's text, for a variant of it; nullptr: no such file
const char* shaderSource(const char* name);

// A frame: begin waits for the GPU to finish the last one, then starts a scene on the next display buffer; end queues
// it for the display (shown at the next refresh: the queue paces the game at 60 a second)
void beginFrame();
void endFrame();
bool inFrame();
// The same in its parts, for a frame that also draws to textures: waitFrame (the last frame's vertices read, so they and
// the scratch pool can be written again; the frame before it drawn whole), a scene or two on the display's buffer, present.
// A texture may still be read for two frames after the last that used it. finish: until the GPU has nothing left to do
void waitFrame();
void beginScene();
void endScene();
void present();
// While one of the system's dialogs is open (platform/vita/ime.cpp): it draws itself over each frame as it is presented
void dialogOpen(bool on);
void finish();
// (#38, Note this moment) The last frame shown, at half size (480 x 272), as a 24-bit BMP. Waits for the GPU first; the
// display buffer is read across the bus (about 2 MB of uncached memory touched: tens of milliseconds, once)
bool saveLastFrameHalf(const char* path);
// Memory the GPU reads this frame only (vertices, indices built each frame): from a pool emptied at beginFrame.
// nullptr when the frame's pool is full
void* frameAlloc(size_t size, size_t align = 16);

// A texture from a decoded picture (components/resource/image.hpp). DXT with power-of-two sides keeps its blocks and
// mip levels, swizzled into the GPU's order by its transfer engine; anything else becomes 8-bit RGBA, one level, in
// rows. In CDRAM while there is room, else main memory. Any thread (the transfers are taken one at a time)
struct Texture
{
	SceGxmTexture gxm;
	void* mem = nullptr;
	u32 width = 0, height = 0, levels = 0, bytes = 0;
	bool valid = false;
};
bool textureCreate(Texture& t, Image& img, const char* nameForLog);
// An RGBA8 texture from texels in rows (the font, the white texel)
bool textureCreateRgba(Texture& t, const u8* rgba, u32 width, u32 height);
// Freed once the GPU is done with it (call between frames, or after a beginFrame)
void textureFree(Texture& t);
}
