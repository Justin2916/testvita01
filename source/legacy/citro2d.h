// The legacy layer (legacy/citro3d.h): citro2d, the 3DS's 2D drawing, as the UI calls it until it is rebuilt on GXM. Drawn
// by the PC test build's software GPU (tools/test/native/native_gpu.cpp, NATIVE_DRAW=1); nothing on the Vita yet
#pragma once
#include "citro3d.h"
#include <sys/types.h>

// libctru's system font, which the UI measures text with before the theme's Morrowind font is loaded
// (mwgui/widgets.cpp): a plain stand-in with the 3DS font's line feed (30), which also sizes the Morrowind font
// (widgets.cpp fontScale); its glyphs average about 13 pixels across
struct CFNT_s { int unused; };
struct FontInfo { int lineFeed; };
struct CharWidthInfo { int charWidth; };
inline void fontEnsureMapped() {}
inline FontInfo* fontGetInfo(void*) { static FontInfo f = { 30 }; return &f; }
inline int fontGlyphIndexFromCodePoint(void*, uint32_t cp) { return (int)cp; }
// (13: the PC build's stand-in; the Vita has a font of its own for it, platform/vita/legacygpu.cpp)
int systemFontWidth(int codePoint);
inline CharWidthInfo* fontGetCharWidthInfo(void*, int cp) { static CharWidthInfo c; c.charWidth = systemFontWidth(cp); return &c; }
// One UTF-8 character: its code point in out, its bytes the return
inline ssize_t decode_utf8(uint32_t* out, const unsigned char* p)
{
	if (p[0] < 0x80) { *out = p[0]; return 1; }
	if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { *out = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F); return 2; }
	if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80)
	{ *out = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); return 3; }
	*out = p[0];
	return 1;
}
struct C2D_TextBuf_s { int unused; };
typedef C2D_TextBuf_s* C2D_TextBuf;
struct C2D_Text { const char* s; };
struct C2D_Tint { u32 color; float blend; };
struct C2D_ImageTint { C2D_Tint corners[4]; };      // top left, top right, bottom left, bottom right
#define C2D_Color32(r, g, b, a) ((u32)(((a) << 24) | ((b) << 16) | ((g) << 8) | (r)))
#define C2D_AlphaBlend 0
#define C2D_WithColor 0
inline bool C2D_Init(size_t) { return true; }
inline void C2D_Fini() {}
void C2D_Prepare();
inline void C2D_Flush() {}
void C2D_SceneBegin(C3D_RenderTarget* t);
void C2D_TargetClear(C3D_RenderTarget* t, u32 color);
C3D_RenderTarget* C2D_CreateScreenTarget(int screen, int side);
// The whole of the Vita's display in its own pixels (960 x 544), over the world: what the screens made for it draw on
C3D_RenderTarget* C2D_Canvas();
// Pieces drawn from here on cut to a rectangle of the target's units (until C2D_ClipOff)
void C2D_Clip(float x, float y, float w, float h);
void C2D_ClipOff();
void C2D_ViewReset();
void C2D_ViewTranslate(float x, float y);
bool C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 clr);
bool C2D_DrawTriangle(float x0, float y0, u32 clr0, float x1, float y1, u32 clr1, float x2, float y2, u32 clr2, float depth);
bool C2D_DrawImageAt(C2D_Image img, float x, float y, float depth, const C2D_ImageTint* tint, float scaleX, float scaleY);
bool C2D_DrawImageAtRotated(C2D_Image img, float x, float y, float depth, float angle, const C2D_ImageTint* tint,
	float scaleX, float scaleY);
inline void C2D_PlainImageTint(C2D_ImageTint* t, u32 color, float blend)
{
	for (auto& c : t->corners)
		c = { color, blend };
}
// (citro2d's: the texture's own colour, its alpha times this one)
inline void C2D_AlphaImageTint(C2D_ImageTint* t, float alpha)
{
	C2D_PlainImageTint(t, C2D_Color32(0, 0, 0, (u32)(alpha * 255.0f + 0.5f)), 0.0f);
}
inline C2D_TextBuf C2D_TextBufNew(size_t) { static C2D_TextBuf_s b; return &b; }
inline void C2D_TextBufDelete(C2D_TextBuf) {}
inline void C2D_TextBufClear(C2D_TextBuf) {}
inline const char* C2D_TextParse(C2D_Text* t, C2D_TextBuf, const char* s) { t->s = s; return s; }
inline void C2D_TextOptimize(const C2D_Text*) {}
// The system font (only before the theme's Morrowind font is loaded): a plain 8 x 8 stand-in
void C2D_DrawText(const C2D_Text* t, u32 flags, float x, float y, float z, float sx, float sy, ...);
