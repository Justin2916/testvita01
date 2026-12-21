#pragma once

// 2D drawing on GXM (platform/vita/gxm.hpp): rectangles, pictures and text in screen pixels (960 x 544, top left 0, 0),
// batched by texture into as few draws as the order allows. The diagnostic screen draws with it now; the game's UI will.
#include "platform/vita/gxm.hpp"

namespace Draw2d
{
// Its shaders, its white texel and the debug font (extern/debugfont). False: a shader didn't load or compile
bool init();
void shutdown();

// Colours as bytes r, g, b, a
inline u32 rgba(u32 r, u32 g, u32 b, u32 a = 255)
{
	return r | (g << 8) | (b << 16) | (a << 24);
}

// Within a frame (Gxm::beginFrame / endFrame): begin sets the 2D state, flush draws what is batched (before anything
// else draws, and before the frame ends)
void begin();
void rect(float x, float y, float w, float h, u32 color);
void image(const Gxm::Texture& t, float x, float y, float w, float h, u32 tint = 0xFFFFFFFFu);
// The debug font's 8 x 8 cells times scale; the text's width back
float text(float x, float y, const char* s, u32 color, float scale = 1.0f);
void flush();
// The font's sheet, and where a character lies on it (u0, v0, u1, v1; false: a space)
const Gxm::Texture* font();
bool glyph(char c, float uv[4]);
}
