#include "platform/vita/draw2d.hpp"

#include <cstring>
#include <vector>

#include "components/debug/debuglog.hpp"
#include "extern/debugfont/debugfont.h"
#include "platform/gpumem.hpp"

namespace
{
struct Vertex
{
	float x, y, u, v;
	u32 color;
};

const int kMaxQuads = 8192;               // (u16 indices: 4 vertices a quad, 65536 at most)
const int kFontCols = 16, kFontRows = 6;  // the font's 95 glyphs in a 128 x 48 sheet

bool s_ready = false;
SceGxmVertexProgram* s_vp = nullptr;
SceGxmFragmentProgram* s_fp = nullptr;
const SceGxmProgramParameter* s_uScreen = nullptr;
u16* s_indices = nullptr;
Gxm::Texture s_white, s_font;
std::vector<Vertex> s_batch;
const Gxm::Texture* s_batchTex = nullptr;

void quad(const Gxm::Texture& t, float x, float y, float w, float h, float u0, float v0, float u1, float v1, u32 c)
{
	if (s_batchTex != &t || (int)s_batch.size() >= kMaxQuads * 4)
	{
		Draw2d::flush();
		s_batchTex = &t;
	}
	s_batch.push_back({ x, y, u0, v0, c });
	s_batch.push_back({ x + w, y, u1, v0, c });
	s_batch.push_back({ x, y + h, u0, v1, c });
	s_batch.push_back({ x + w, y + h, u1, v1, c });
}
}

namespace Draw2d
{
bool init()
{
	if (s_ready)
		return true;
	SceGxmShaderPatcherId vid = nullptr, fid = nullptr;
	const SceGxmProgram* vprog = Gxm::program("draw2d_v", &vid);
	const SceGxmProgram* fprog = Gxm::program("draw2d_f", &fid);
	if (!vprog || !fprog)
		return false;
	const SceGxmProgramParameter* aPosition = sceGxmProgramFindParameterByName(vprog, "aPosition");
	const SceGxmProgramParameter* aTexcoord = sceGxmProgramFindParameterByName(vprog, "aTexcoord");
	const SceGxmProgramParameter* aColor = sceGxmProgramFindParameterByName(vprog, "aColor");
	s_uScreen = sceGxmProgramFindParameterByName(vprog, "uScreen");
	if (!aPosition || !aTexcoord || !aColor || !s_uScreen)
	{
		logf("draw2d: the vertex shader lacks a parameter");
		return false;
	}
	SceGxmVertexAttribute attrs[3];
	attrs[0] = { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (uint16_t)sceGxmProgramParameterGetResourceIndex(aPosition) };
	attrs[1] = { 0, 8, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (uint16_t)sceGxmProgramParameterGetResourceIndex(aTexcoord) };
	attrs[2] = { 0, 16, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (uint16_t)sceGxmProgramParameterGetResourceIndex(aColor) };
	SceGxmVertexStream stream = { sizeof(Vertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
	int r = sceGxmShaderPatcherCreateVertexProgram(Gxm::patcher(), vid, attrs, 3, &stream, 1, &s_vp);
	if (r < 0)
	{
		logf("draw2d: the vertex program wasn't made (%08x)", (unsigned)r);
		return false;
	}
	// Alpha blending: the source by its alpha over what is there
	SceGxmBlendInfo blend;
	memset(&blend, 0, sizeof(blend));
	blend.colorMask = SCE_GXM_COLOR_MASK_ALL;
	blend.colorFunc = SCE_GXM_BLEND_FUNC_ADD;
	blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
	blend.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
	blend.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
	blend.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
	r = sceGxmShaderPatcherCreateFragmentProgram(Gxm::patcher(), fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
		Gxm::multisample(), &blend, vprog, &s_fp);
	if (r < 0)
	{
		logf("draw2d: the fragment program wasn't made (%08x)", (unsigned)r);
		return false;
	}
	// The quads' indices, once: 0 1 2, 2 1 3 for each
	s_indices = (u16*)gpuMemAlloc(kMaxQuads * 6 * sizeof(u16), 16);
	if (!s_indices)
		return false;
	for (int q = 0; q < kMaxQuads; q++)
	{
		u16 b = (u16)(q * 4);
		u16* p = s_indices + q * 6;
		p[0] = b, p[1] = (u16)(b + 1), p[2] = (u16)(b + 2), p[3] = (u16)(b + 2), p[4] = (u16)(b + 1), p[5] = (u16)(b + 3);
	}
	gpuMemFlush(s_indices, kMaxQuads * 6 * sizeof(u16));
	// A white texel (plain colour), and the font's sheet: white where a glyph has a pixel, clear elsewhere
	std::vector<u8> white(8 * 8 * 4, 255);
	Gxm::textureCreateRgba(s_white, white.data(), 8, 8);
	std::vector<u8> sheet((size_t)kFontCols * 8 * kFontRows * 8 * 4, 0);
	for (int c = kDebugFontFirst; c <= kDebugFontLast; c++)
	{
		int g = c - kDebugFontFirst, gx = g % kFontCols * 8, gy = g / kFontCols * 8;
		for (int row = 0; row < 8; row++)
			for (int col = 0; col < 8; col++)
				if (kDebugFont[g][row] & (0x80 >> col))
				{
					u8* p = &sheet[(((size_t)gy + row) * kFontCols * 8 + gx + col) * 4];
					p[0] = p[1] = p[2] = p[3] = 255;
				}
	}
	Gxm::textureCreateRgba(s_font, sheet.data(), kFontCols * 8, kFontRows * 8);
	if (!s_white.valid || !s_font.valid)
		return false;
	s_batch.reserve(kMaxQuads * 4);
	s_ready = true;
	return true;
}

void shutdown()
{
	if (!s_ready)
		return;
	Gxm::textureFree(s_white);
	Gxm::textureFree(s_font);
	gpuMemRelease(s_indices);
	sceGxmShaderPatcherReleaseVertexProgram(Gxm::patcher(), s_vp);
	sceGxmShaderPatcherReleaseFragmentProgram(Gxm::patcher(), s_fp);
	s_ready = false;
}

void begin()
{
	if (!s_ready)
		return;
	SceGxmContext* ctx = Gxm::context();
	sceGxmSetVertexProgram(ctx, s_vp);
	sceGxmSetFragmentProgram(ctx, s_fp);
	sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
	sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
	sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
	s_batch.clear();
	s_batchTex = nullptr;
}

void rect(float x, float y, float w, float h, u32 color)
{
	if (s_ready)
		quad(s_white, x, y, w, h, 0.5f / 8, 0.5f / 8, 0.5f / 8, 0.5f / 8, color);
}

void image(const Gxm::Texture& t, float x, float y, float w, float h, u32 tint)
{
	if (s_ready && t.valid)
		quad(t, x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, tint);
}

float text(float x, float y, const char* s, u32 color, float scale)
{
	float step = 8.0f * scale, x0 = x;
	if (!s_ready)
		return 0.0f;
	const float cw = 1.0f / kFontCols, ch = 1.0f / kFontRows;
	for (; *s; s++, x += step)
	{
		unsigned char c = (unsigned char)*s;
		if (c == ' ')
			continue;
		if (c < kDebugFontFirst || c > kDebugFontLast)
			c = '?';
		int g = c - kDebugFontFirst;
		float u = (g % kFontCols) * cw, v = (g / kFontCols) * ch;
		quad(s_font, x, y, step, step, u, v, u + cw, v + ch, color);
	}
	return x - x0;
}

const Gxm::Texture* font()
{
	return s_ready ? &s_font : nullptr;
}

bool glyph(char ch, float uv[4])
{
	unsigned char c = (unsigned char)ch;
	if (c == ' ')
		return false;
	if (c < kDebugFontFirst || c > kDebugFontLast)
		c = '?';
	const int g = c - kDebugFontFirst;
	uv[0] = (g % kFontCols) / (float)kFontCols;
	uv[1] = (g / kFontCols) / (float)kFontRows;
	uv[2] = uv[0] + 1.0f / kFontCols;
	uv[3] = uv[1] + 1.0f / kFontRows;
	return true;
}

void flush()
{
	if (!s_ready || s_batch.empty() || !s_batchTex)
		return;
	SceGxmContext* ctx = Gxm::context();
	size_t bytes = s_batch.size() * sizeof(Vertex);
	void* v = Gxm::frameAlloc(bytes, 16);
	if (!v)
	{
		monitorOnce("draw2d-pool", "draw2d: the frame's scratch pool is full: 2D drawing cut short");
		s_batch.clear();
		return;
	}
	memcpy(v, s_batch.data(), bytes);
	void* uniforms = nullptr;
	sceGxmReserveVertexDefaultUniformBuffer(ctx, &uniforms);
	const float screen[4] = { 2.0f / Gxm::kScreenW, 2.0f / Gxm::kScreenH, 0.0f, 0.0f };
	sceGxmSetUniformDataF(uniforms, s_uScreen, 0, 4, screen);
	sceGxmSetFragmentTexture(ctx, 0, &s_batchTex->gxm);
	sceGxmSetVertexStream(ctx, 0, v);
	sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, s_indices, (unsigned)(s_batch.size() / 4 * 6));
	s_batch.clear();
}
}
