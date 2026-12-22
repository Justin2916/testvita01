// The renderer's and the UI's drawing calls (legacy/citro3d.h, legacy/citro2d.h: the 3DS's graphics library as they still
// speak it) drawn with GXM. Not an emulation of the 3DS's GPU: the state those calls set picks a Vita shader, a blend and
// a depth mode, and the vertex buffers, already in the GPU's memory, are drawn as they lie.
//
// - Vertices: shaders/world_v.cg, in a variant for skinned meshes and one for the gamma curve.
// - Pixels: each combiner state the game sets (texture x light, fog, a torch, a shimmer, the water's) becomes a small Cg
//   shader of its own, written out by fragmentSource, compiled the first time it is met and kept (platform/vita/gxm.hpp).
//   Their constants stay uniforms, so a colour that changes every frame is no new shader.
// - The two screens of the 3DS on the Vita's one: the top screen's picture fills it (400 x 240 of its units); the bottom
//   screen's is a panel over it, small while one plays and large in menus (platform/display.hpp displayPanel).
// - 2D: every piece clipped to its place by the CPU and drawn in runs of one texture.
//
// Parts of the game rebuilt on GXM directly take their calls away from here; when none are left, this file goes with
// legacy/.
#include <citro2d.h>
#include <citro3d.h>
#include <tex3ds.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <sys/stat.h>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#include "components/debug/debuglog.hpp"
#include "components/resource/image.hpp"
#include "components/vfs/manager.hpp"
#include "extern/mysticcards/mysticcards.hpp"
#include "platform/combinershader.hpp"
#include "platform/display.hpp"
#include "platform/gpumem.hpp"
#include "platform/vita/draw2d.hpp"
#include "platform/vita/gxm.hpp"

struct C3D_RenderTarget
{
	enum Kind { TOP, BOTTOM, CANVAS, TEXTURE } kind = TOP;
	int width = 0, height = 0;               // in the game's units
	C3D_Tex* tex = nullptr;
	// (a texture's)
	SceGxmRenderTarget* rt = nullptr;
	SceGxmColorSurface color;
	SceGxmDepthStencilSurface depth;
	void* depthMem = nullptr;
};

namespace
{
// ---- the state as the game sets it

C3D_TexEnv s_env[6];
bool s_envDirty = true;
float s_unif[128][4];
bool s_unifDirty = true;
C3D_FVec s_staged[96];                       // C3D_FVUnifWritePtr's rows until the next draw takes them
int s_stagedFrom = 0, s_stagedTo = 0;
bool s_lightOn = false, s_gammaOn = false;
int s_boneRows = 0;
C3D_AttrInfo s_attr;
C3D_BufInfo s_buf;
C3D_Tex* s_units[3];
bool s_depthOn = false, s_depthWrite = true, s_alphaTestOn = false, s_scissorOn = false;
int s_depthFunc = GPU_GREATER, s_cull = GPU_CULL_NONE, s_alphaFunc = GPU_ALWAYS, s_alphaRef = 0;
float s_zScale = -1.0f, s_zOffset = 0.0f;
int s_blend[4] = { GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA };

C3D_RenderTarget s_screens[2], s_canvas;
float s_clip[4];                             // C2D_Clip's rectangle: left, top, right, bottom
C3D_RenderTarget* s_target = nullptr;        // what the game draws on ...
C3D_RenderTarget* s_scene = nullptr;         // ... and what GXM's open scene does (either screen: the display's)
bool s_inFrame = false, s_shown = false;     // between FrameBegin and FrameEnd; the display's scene was opened in it

bool onScreen(const C3D_RenderTarget* t) { return t->kind != C3D_RenderTarget::TEXTURE; }

// ---- what GXM has bound (so a draw like the last one sets nothing)

struct Bound
{
	const SceGxmVertexProgram* vp = nullptr;
	const SceGxmFragmentProgram* fp = nullptr;
	int depthFunc = -1, depthWrite = -1, cull = -1;
	float zScale = 1e30f, zOffset = 1e30f;
	SceGxmTexture tex[2];
	bool texValid[2] = { false, false };
} s_bound;

void unbind()
{
	s_bound = Bound();
	s_envDirty = s_unifDirty = true;
}

int texBits(int fmt)
{
	switch (fmt)
	{
	case GPU_RGBA8: return 32;
	case GPU_RGB8: return 24;
	case GPU_RGBA5551: case GPU_RGB565: case GPU_RGBA4: case GPU_LA8: case GPU_HILO8: return 16;
	case GPU_L8: case GPU_A8: case GPU_LA4: case GPU_ETC1A4: return 8;
	default: return 4;      // L4, A4, ETC1
	}
}

// ---- vertex programs: a shader variant with a vertex layout

struct VertexProgram
{
	const SceGxmProgram* shader = nullptr;
	SceGxmVertexProgram* program = nullptr;
	int rows = 0;                            // the uniform array's, 4 floats each
	u32 key = 0;
};
std::unordered_map<u32, VertexProgram> s_vertexPrograms;

const SceGxmProgram* worldVertex(bool skin, bool gamma, SceGxmShaderPatcherId* id)
{
	static std::string sources[4];
	const int which = (skin ? 1 : 0) | (gamma ? 2 : 0);
	static const char* const kNames[4] = { "world_v", "world_skin_v", "world_gamma_v", "world_skin_gamma_v" };
	if (sources[which].empty())
	{
		const char* base = Gxm::shaderSource("world_v");
		if (!base)
			return nullptr;
		sources[which] = std::string(skin ? "#define SKIN 1\n" : "") + (gamma ? "#define GAMMA 1\n" : "") + base;
	}
	return Gxm::programFrom(kNames[which], sources[which].c_str(), id);
}

int attrSize(int fmt) { return fmt == GPU_FLOAT ? 4 : fmt == GPU_SHORT ? 2 : 1; }

const VertexProgram* vertexProgram()
{
	const bool skin = s_attr.count >= 5;
	u32 key = (skin ? 1 : 0) | (s_gammaOn ? 2 : 0) | (s_buf.data2 ? 4 : 0) | (u32)s_buf.stride << 8 | (u32)s_buf.stride2 << 16
		| (s_attr.format[0] == GPU_FLOAT ? 8 : 0);
	// (the last draw's, most of the time: no lookup. The map's entries stay where they are)
	static u32 lastKey = ~0u;
	static const VertexProgram* last = nullptr;
	if (last && key == lastKey)
		return last;
	auto it = s_vertexPrograms.find(key);
	if (it != s_vertexPrograms.end())
	{
		lastKey = key;
		last = it->second.program ? &it->second : nullptr;
		return last;
	}
	VertexProgram v;
	v.key = key;
	SceGxmShaderPatcherId id = nullptr;
	v.shader = worldVertex(skin, s_gammaOn, &id);
	if (v.shader)
	{
		static const char* const kAttr[5] = { "aPosition", "aTexcoord", "aColor", "aBones", "aWeights" };
		SceGxmVertexAttribute attrs[5];
		SceGxmVertexStream streams[2];
		int n = 0, offset = 0, stream = 0;
		for (int i = 0; i < s_attr.count && i < 5; i++)
		{
			if (s_buf.data2 && i == s_buf.split)
				stream = 1, offset = 0;
			const SceGxmProgramParameter* p = sceGxmProgramFindParameterByName(v.shader, kAttr[i]);
			const int f = s_attr.format[i];
			if (p)
			{
				attrs[n].streamIndex = (uint16_t)stream;
				attrs[n].offset = (uint16_t)offset;
				// (bytes as 0 to 1 but for the bone numbers, shorts as the numbers they are)
				attrs[n].format = f == GPU_FLOAT ? SCE_GXM_ATTRIBUTE_FORMAT_F32 : f == GPU_SHORT ? SCE_GXM_ATTRIBUTE_FORMAT_S16
					: i == 3 ? SCE_GXM_ATTRIBUTE_FORMAT_U8 : SCE_GXM_ATTRIBUTE_FORMAT_U8N;
				attrs[n].componentCount = (uint8_t)s_attr.elements[i];
				attrs[n].regIndex = (uint16_t)sceGxmProgramParameterGetResourceIndex(p);
				n++;
			}
			offset += attrSize(f) * s_attr.elements[i];
		}
		streams[0] = { (uint16_t)s_buf.stride, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
		streams[1] = { (uint16_t)s_buf.stride2, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
		int r = sceGxmShaderPatcherCreateVertexProgram(Gxm::patcher(), id, attrs, n, streams, s_buf.data2 ? 2 : 1, &v.program);
		const SceGxmProgramParameter* u = sceGxmProgramFindParameterByName(v.shader, "u");
		v.rows = u ? (int)sceGxmProgramParameterGetArraySize(u) : 0;
		logf("gpu: vertex layout %08x: %s, %d attributes, %d uniform rows of %u bytes", (unsigned)key,
			r < 0 ? "FAILED" : "made", n, v.rows, sceGxmProgramGetDefaultUniformBufferSize(v.shader));
		if (r < 0)
			v.program = nullptr;
	}
	VertexProgram& kept = s_vertexPrograms[key] = v;
	return kept.program ? &kept : nullptr;
}

// ---- fragment programs: the combiners written out as Cg

struct FragmentShader
{
	const SceGxmProgram* shader = nullptr;
	SceGxmShaderPatcherId id = nullptr;
	bool tex[2] = { false, false };
	int constants = 0;                       // rows of k the shader reads (0: no uniforms)
};
std::unordered_map<u32, FragmentShader> s_fragmentShaders;
struct FragmentProgram { SceGxmFragmentProgram* program; const FragmentShader* shader; };
std::unordered_map<u64, FragmentProgram> s_fragmentPrograms;

using Combiner::argsOf;
using Combiner::hashByte;
using Combiner::passes;

u32 envKey(bool rampFog)
{
	u32 h = 2166136261u;
	h = hashByte(h, s_alphaTestOn ? 1 + (s_alphaFunc == GPU_GEQUAL) : 0);
	h = hashByte(h, rampFog);
	for (int i = 0; i < 6; i++)
	{
		const C3D_TexEnv& e = s_env[i];
		if (i > 0 && passes(e))
			continue;
		h = hashByte(h, 0x80 + i);
		h = hashByte(h, e.funcRgb);
		for (int a = 0; a < argsOf(e.funcRgb); a++)
			h = hashByte(hashByte(h, e.srcRgb[a]), e.opRgb[a]);
		h = hashByte(h, e.funcAlpha);
		for (int a = 0; a < argsOf(e.funcAlpha); a++)
			h = hashByte(h, e.srcAlpha[a]);
		h = hashByte(hashByte(h, (int)e.scaleRgb), (int)e.scaleAlpha);
	}
	return h;
}

// The combiner states met so far on this console, kept on the card (ux0:data/vitawind/shaders/states.bin) and made ready
// at startup (gpuPrewarmShaders): a state first met in play cost a card read of its program and, after a build that
// changed the shaders' text, a compile (~300 ms each in #28's log: frames of 1-2 s on arriving somewhere). One record a
// state: the alpha test, the fog ramp, and the six stages less their colours
const char* const kStatesPath = "ux0:data/vitawind/shaders/states.bin";
struct StateRecord
{
	u8 test, ramp, pad[2];
	u8 env[6][offsetof(C3D_TexEnv, color)];
};
bool s_prewarming = false;
int s_playMade = 0;                      // states first met in play this session (the log's count)

void rememberState(bool rampFog)
{
	StateRecord r = {};
	r.test = s_alphaTestOn ? 1 + (s_alphaFunc == GPU_GEQUAL) : 0;
	r.ramp = rampFog;
	for (int i = 0; i < 6; i++)
		memcpy(r.env[i], &s_env[i], sizeof(r.env[i]));
	mkdir("ux0:data/vitawind/shaders", 0777);
	if (FILE* f = fopen(kStatesPath, "ab"))
	{
		fwrite(&r, sizeof(r), 1, f);
		fclose(f);
	}
}

const FragmentShader* fragmentShader()
{
	const bool rampFog = s_units[1] && s_units[1]->alphaIsU;
	// The state the last draw had, but for its colours (most changes are only those): the same shader
	static C3D_TexEnv keyed[6];
	static int keyedTest = -1;
	static bool keyedRamp = false;
	static const FragmentShader* last = nullptr;
	const int test = s_alphaTestOn ? 1 + (s_alphaFunc == GPU_GEQUAL) : 0;
	bool same = last && keyedTest == test && keyedRamp == rampFog;
	for (int i = 0; i < 6 && same; i++)
		same = memcmp(&keyed[i], &s_env[i], offsetof(C3D_TexEnv, color)) == 0;
	if (same)
		return last;
	memcpy(keyed, s_env, sizeof(keyed));
	keyedTest = test;
	keyedRamp = rampFog;
	last = nullptr;
	const u32 key = envKey(rampFog);
	auto it = s_fragmentShaders.find(key);
	if (it == s_fragmentShaders.end())
	{
		const u64 madeFrom = sysTick();
		FragmentShader f;
		auto make = [&](const C3D_TexEnv env[6], bool alphaTest, bool ramp) {
			Combiner::CombinerUse use;
			const std::string source = Combiner::combinerSource(env, alphaTest, ramp, use);
			f.tex[0] = use.tex[0], f.tex[1] = use.tex[1];
			f.constants = use.constants;
			f.shader = Gxm::programFrom(Combiner::combinerName(source).c_str(), source.c_str(), &f.id);
			if (!f.shader)
				logf("gpu: no shader for a combiner state:\n%s", source.c_str());
		};
		make(s_env, s_alphaTestOn, rampFog);
		if (!f.shader)
		{
			// (one the package hasn't, on a console without the compiler: the picture in its light, which it has, rather
			// than nothing there at all)
			C3D_TexEnv plain[6];
			for (auto& e : plain)
				C3D_TexEnvInit(&e);
			const bool pictured = s_units[0] != nullptr;
			C3D_TexEnvSrc(&plain[0], C3D_Both, pictured ? GPU_TEXTURE0 : GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
			C3D_TexEnvFunc(&plain[0], C3D_Both, pictured ? GPU_MODULATE : GPU_REPLACE);
			make(plain, s_alphaTestOn && pictured, false);
		}
		it = s_fragmentShaders.emplace(key, f).first;
		if (!s_prewarming)
		{
			// (not made ready at startup: this console hadn't met it, or its record is from a build whose stages hashed
			// otherwise. Kept for the next start, and said: how long a state met in play holds the frame up)
			rememberState(rampFog);
			s_playMade++;
			logf("gxm: a combiner state first met in play (%d this session), ready in %.0f ms", s_playMade,
				sysTicksToMs(sysTick() - madeFrom));
		}
	}
	last = it->second.shader ? &it->second : nullptr;
	return last;
}

// Every state in states.bin made ready (its program read from the card, or compiled), while the start's screens show
int prewarmStates(int& compiled, int& kept)
{
	FILE* f = fopen(kStatesPath, "rb");
	if (!f)
		return 0;
	std::vector<StateRecord> all;
	StateRecord r;
	while (fread(&r, sizeof(r), 1, f) == 1 && all.size() < 4096)
		all.push_back(r);
	fclose(f);
	C3D_TexEnv was[6];
	memcpy(was, s_env, sizeof(was));
	const bool wasTest = s_alphaTestOn;
	const int wasFunc = s_alphaFunc;
	s_prewarming = true;
	int made = 0;
	std::vector<StateRecord> unique;
	for (const StateRecord& rec : all)
	{
		for (int i = 0; i < 6; i++)
			memcpy(&s_env[i], rec.env[i], sizeof(rec.env[i]));
		s_alphaTestOn = rec.test != 0;
		s_alphaFunc = rec.test == 2 ? GPU_GEQUAL : GPU_GREATER;
		const u32 key = envKey(rec.ramp != 0);
		if (s_fragmentShaders.count(key))
			continue;
		unique.push_back(rec);
		const int before = Gxm::compiledCount();
		Combiner::CombinerUse use;
		const std::string source = Combiner::combinerSource(s_env, s_alphaTestOn, rec.ramp != 0, use);
		FragmentShader fs;
		fs.tex[0] = use.tex[0], fs.tex[1] = use.tex[1];
		fs.constants = use.constants;
		fs.shader = Gxm::programFrom(Combiner::combinerName(source).c_str(), source.c_str(), &fs.id);
		if (!fs.shader)
			continue;                     // (left to the frame that meets it: its fallback needs that frame's pictures)
		s_fragmentShaders.emplace(key, fs);
		made++;
		compiled += Gxm::compiledCount() - before;
	}
	memcpy(s_env, was, sizeof(was));
	s_alphaTestOn = wasTest;
	s_alphaFunc = wasFunc;
	s_prewarming = false;
	kept = (int)unique.size();
	// (the file kept to the states it holds once each: it is only ever added to)
	if (unique.size() < all.size())
		if (FILE* o = fopen(kStatesPath, "wb"))
		{
			fwrite(unique.data(), sizeof(StateRecord), unique.size(), o);
			fclose(o);
		}
	return made;
}

SceGxmBlendFactor factor(int f)
{
	switch (f)
	{
	case GPU_ZERO: return SCE_GXM_BLEND_FACTOR_ZERO;
	case GPU_SRC_ALPHA: return SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
	case GPU_ONE_MINUS_SRC_ALPHA: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	default: return SCE_GXM_BLEND_FACTOR_ONE;
	}
}

const FragmentProgram* fragmentProgram(const VertexProgram& v)
{
	const FragmentShader* f = fragmentShader();
	if (!f)
		return nullptr;
	u32 blend = 0;
	for (int i = 0; i < 4; i++)
		blend = blend << 4 | (u32)factor(s_blend[i]);
	// (linked to the vertex shader's outputs, which all its variants share but in their registers: one for each)
	// (and for the samples of what it is drawn on: the display's, or a texture's one)
	const bool display = onScreen(s_scene);
	u64 key = (u64)(uintptr_t)f << 32 | (u64)blend << 4 | (display ? 4 : 0) | (v.key & 3);
	auto it = s_fragmentPrograms.find(key);
	if (it == s_fragmentPrograms.end())
	{
		SceGxmBlendInfo info;
		memset(&info, 0, sizeof(info));
		info.colorMask = SCE_GXM_COLOR_MASK_ALL;
		info.colorFunc = info.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
		info.colorSrc = factor(s_blend[0]);
		info.colorDst = factor(s_blend[1]);
		info.alphaSrc = factor(s_blend[2]);
		info.alphaDst = factor(s_blend[3]);
		const bool opaque = s_blend[0] == GPU_ONE && s_blend[1] == GPU_ZERO && s_blend[2] == GPU_ONE && s_blend[3] == GPU_ZERO;
		FragmentProgram p = { nullptr, f };
		int r = sceGxmShaderPatcherCreateFragmentProgram(Gxm::patcher(), f->id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
			display ? Gxm::multisample() : SCE_GXM_MULTISAMPLE_NONE, opaque ? nullptr : &info, v.shader, &p.program);
		if (r < 0)
		{
			logf("gpu: a fragment program wasn't made (%08x)", (unsigned)r);
			p.program = nullptr;
		}
		it = s_fragmentPrograms.emplace(key, p).first;
	}
	return it->second.program ? &it->second : nullptr;
}

// ---- scenes

void flush2d();

void endScene()
{
	if (!s_scene)
		return;
	flush2d();
	if (onScreen(s_scene))
		Gxm::endScene();
	else
		sceGxmEndScene(Gxm::context(), nullptr, nullptr);
	s_scene = nullptr;
}

// GXM's scene for what the game draws on now; false: it can't be drawn on
bool openScene()
{
	if (!s_inFrame || !s_target)
		return false;
	if (s_scene && (s_scene == s_target || (onScreen(s_scene) && onScreen(s_target))))
		return true;
	endScene();
	SceGxmContext* ctx = Gxm::context();
	if (onScreen(s_target))
	{
		if (s_shown)
			monitorOnce("gpu-scene", "gpu: the display's scene opened twice in a frame (its depth starts again)");
		Gxm::beginScene();
		if (!Gxm::inFrame())
			return false;
		sceGxmSetDefaultRegionClipAndViewport(ctx, Gxm::kScreenW - 1, Gxm::kScreenH - 1);
		s_shown = true;
	}
	else
	{
		C3D_RenderTarget* t = s_target;
		if (!t->rt || sceGxmBeginScene(ctx, 0, t->rt, nullptr, nullptr, nullptr, &t->color, &t->depth) < 0)
			return false;
		sceGxmSetDefaultRegionClipAndViewport(ctx, t->width - 1, t->height - 1);
	}
	s_scene = s_target;
	unbind();
	return true;
}

// The scene's size in pixels
void sceneSize(float& w, float& h)
{
	w = onScreen(s_scene) ? Gxm::kScreenW : s_scene->width;
	h = onScreen(s_scene) ? Gxm::kScreenH : s_scene->height;
}

void setDepth(int func, bool write)
{
	SceGxmContext* ctx = Gxm::context();
	if (s_bound.depthFunc != func)
		sceGxmSetFrontDepthFunc(ctx, (SceGxmDepthFunc)func);
	if (s_bound.depthWrite != (int)write)
		sceGxmSetFrontDepthWriteEnable(ctx, write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
	s_bound.depthFunc = func;
	s_bound.depthWrite = write;
}

void setCull(int mode)
{
	if (s_bound.cull != mode)
		sceGxmSetCullMode(Gxm::context(), (SceGxmCullMode)mode);
	s_bound.cull = mode;
}

void setDepthRange(float scale, float offset)
{
	if (s_bound.zScale == scale && s_bound.zOffset == offset)
		return;
	float w, h;
	sceneSize(w, h);
	sceGxmSetViewport(Gxm::context(), w * 0.5f, w * 0.5f, h * 0.5f, -h * 0.5f, offset, scale);
	s_bound.zScale = scale;
	s_bound.zOffset = offset;
}

void setTexture(int unit, const SceGxmTexture& t)
{
	if (s_bound.texValid[unit] && memcmp(&s_bound.tex[unit], &t, sizeof(t)) == 0)
		return;
	sceGxmSetFragmentTexture(Gxm::context(), unit, &t);
	s_bound.tex[unit] = t;
	s_bound.texValid[unit] = true;
}

struct Vertex2d
{
	float x, y, u, v, blend;
	u32 color;
};

// ---- textures

Gxm::Texture* nativeOf(C3D_Tex* t) { return t ? (Gxm::Texture*)t->native : nullptr; }

// A texture as the game set it up to be read: its wrapping and filter
SceGxmTexture sampled(C3D_Tex* t, bool ui)
{
	SceGxmTexture g = nativeOf(t)->gxm;
	auto mode = [](int wrap) { return wrap == GPU_REPEAT ? SCE_GXM_TEXTURE_ADDR_REPEAT : SCE_GXM_TEXTURE_ADDR_CLAMP; };
	sceGxmTextureSetUAddrMode(&g, mode(t->wrapS));
	sceGxmTextureSetVAddrMode(&g, mode(t->wrapT));
	// (the UI is drawn at more than twice the 3DS's size: smoothed, whatever the filter, or its texels would show uneven)
	SceGxmTextureFilter f = ui || t->filter == GPU_LINEAR ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
	sceGxmTextureSetMinFilter(&g, f);
	sceGxmTextureSetMagFilter(&g, f);
	return g;
}

Gxm::Texture s_white;

const SceGxmTexture& whiteTexture()
{
	if (!s_white.valid)
	{
		std::vector<u8> texels(8 * 8 * 4, 255);
		Gxm::textureCreateRgba(s_white, texels.data(), 8, 8);
	}
	return s_white.gxm;
}

// What was let go, until the GPU has drawn the frames that read it
struct Dead { Gxm::Texture* texture; void* data; u32 frame; };
std::vector<Dead> s_dead;
SysLock s_deadLock = {};
u32 s_frameNo = 0;

void releaseData(void* p)
{
	if (inCdram(p))
		cdramRelease(p);
	else
		gpuMemRelease(p);
}

void bury(bool all)
{
	std::vector<Dead> gone;
	{
		SysLockGuard<SysLock> g(&s_deadLock);
		for (size_t i = 0; i < s_dead.size();)
			if (all || s_frameNo - s_dead[i].frame > 2)
			{
				gone.push_back(s_dead[i]);
				s_dead[i] = s_dead.back();
				s_dead.pop_back();
			}
			else
				i++;
	}
	for (Dead& d : gone)
	{
		if (d.texture)
			Gxm::textureFree(*d.texture);
		delete d.texture;
		if (d.data)
			releaseData(d.data);
	}
}

// The HUD panel's runs as last drawn (displayPanelReplay)
struct Run { C3D_Tex* tex; std::vector<struct Vertex2d> verts; std::vector<u16> indices; };
std::vector<Run> s_panelRuns;
bool s_panelRecording = false, s_panelKept = false;

// ---- 2D

struct Ui
{
	bool tried = false;
	SceGxmVertexProgram* vp = nullptr;
	SceGxmFragmentProgram* blended = nullptr, *onTexture = nullptr;      // (for the display's samples a pixel, and a texture's one)
	const SceGxmProgramParameter* screen = nullptr;
} s_ui;
std::vector<Vertex2d> s_verts;
std::vector<u16> s_indices;
C3D_Tex* s_run = nullptr;                    // the texture of the pieces waiting (nullptr: plain ones only, so far)
const Gxm::Texture* s_runNative = nullptr;
float s_view2d[2];

bool uiReady()
{
	if (s_ui.tried)
		return s_ui.vp && s_ui.blended;
	s_ui.tried = true;
	SceGxmShaderPatcherId vid = nullptr, fid = nullptr;
	const SceGxmProgram* v = Gxm::program("ui_v", &vid);
	const SceGxmProgram* f = Gxm::program("ui_f", &fid);
	if (!v || !f)
		return false;
	auto reg = [&](const char* n) {
		const SceGxmProgramParameter* p = sceGxmProgramFindParameterByName(v, n);
		return (uint16_t)(p ? sceGxmProgramParameterGetResourceIndex(p) : 0);
	};
	SceGxmVertexAttribute attrs[4] = {
		{ 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, reg("aPosition") },
		{ 0, 8, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, reg("aTexcoord") },
		{ 0, 16, SCE_GXM_ATTRIBUTE_FORMAT_F32, 1, reg("aBlend") },
		{ 0, 20, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, reg("aColor") },
	};
	SceGxmVertexStream stream = { sizeof(Vertex2d), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
	if (sceGxmShaderPatcherCreateVertexProgram(Gxm::patcher(), vid, attrs, 4, &stream, 1, &s_ui.vp) < 0)
		s_ui.vp = nullptr;
	SceGxmBlendInfo info;
	memset(&info, 0, sizeof(info));
	info.colorMask = SCE_GXM_COLOR_MASK_ALL;
	info.colorFunc = info.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
	info.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
	info.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	info.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
	info.alphaDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	if (sceGxmShaderPatcherCreateFragmentProgram(Gxm::patcher(), fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
		Gxm::multisample(), &info, v, &s_ui.blended) < 0)
		s_ui.blended = nullptr;
	if (sceGxmShaderPatcherCreateFragmentProgram(Gxm::patcher(), fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
		SCE_GXM_MULTISAMPLE_NONE, &info, v, &s_ui.onTexture) < 0)
		s_ui.onTexture = nullptr;
	s_ui.screen = sceGxmProgramFindParameterByName(v, "uScreen");
	if (!s_ui.vp || !s_ui.blended || !s_ui.screen)
		logf("gpu: the UI's programs weren't made");
	return s_ui.vp && s_ui.blended && s_ui.screen;
}

// The pieces in s_verts / s_indices, in screen pixels. clearDepth: the depth buffer emptied under them (a clear)
void send2d(const SceGxmTexture& tex, bool clearDepth)
{
	if (s_indices.empty() || !s_scene || !uiReady())
	{
		s_verts.clear();
		s_indices.clear();
		return;
	}
	SceGxmContext* ctx = Gxm::context();
	void* v = Gxm::frameAlloc(s_verts.size() * sizeof(Vertex2d), 16);
	void* ix = v ? Gxm::frameAlloc(s_indices.size() * sizeof(u16), 16) : nullptr;
	void* uniforms = nullptr;
	if (!ix)
		monitorOnce("ui-pool", "gpu: the frame's scratch pool is full: 2D drawing cut short");
	else
	{
		memcpy(v, s_verts.data(), s_verts.size() * sizeof(Vertex2d));
		memcpy(ix, s_indices.data(), s_indices.size() * sizeof(u16));
		sceGxmSetVertexProgram(ctx, s_ui.vp);
		SceGxmFragmentProgram* fp = onScreen(s_scene) || !s_ui.onTexture ? s_ui.blended : s_ui.onTexture;
		sceGxmSetFragmentProgram(ctx, fp);
		s_bound.vp = s_ui.vp;
		s_bound.fp = fp;
		s_unifDirty = s_envDirty = true;
		setDepth(SCE_GXM_DEPTH_FUNC_ALWAYS, clearDepth);
		setCull(SCE_GXM_CULL_NONE);
		setDepthRange(1.0f, 0.0f);
		setTexture(0, tex);
		if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &uniforms) >= 0)
		{
			float w, h;
			sceneSize(w, h);
			const float screen[4] = { 2.0f / w, 2.0f / h, 0.0f, 0.0f };
			sceGxmSetUniformDataF(uniforms, s_ui.screen, 0, 4, screen);
			sceGxmSetVertexStream(ctx, 0, v);
			sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ix, (unsigned)s_indices.size());
		}
	}
	s_verts.clear();
	s_indices.clear();
}

void flush2d()
{
	if (!s_indices.empty())
	{
		if (s_panelRecording && s_target && s_target->kind == C3D_RenderTarget::BOTTOM)
			s_panelRuns.push_back({ s_run, s_verts, s_indices });
		send2d(s_run ? sampled(s_run, true) : whiteTexture(), false);
	}
	s_run = nullptr;
	s_runNative = nullptr;
}

// Where the target's units lie on the scene: pixels = at + units x scale
void placeOf(const C3D_RenderTarget* t, float at[2], float scale[2])
{
	at[0] = at[1] = 0.0f;
	scale[0] = scale[1] = 1.0f;
	if (onScreen(t) && t->kind != C3D_RenderTarget::CANVAS)
	{
		DisplayRect r = t->kind == C3D_RenderTarget::TOP ? displayTop() : displayPanel();
		at[0] = r.x, at[1] = r.y;
		scale[0] = r.w / t->width, scale[1] = r.h / t->height;
	}
}

// A convex piece, its corners in order around it, in the target's units: cut to the scissor and the target's own edges
void piece(const Vertex2d* in, int n, C3D_Tex* tex)
{
	if (!openScene())
		return;
	if (tex && !nativeOf(tex))
		return;
	if (s_verts.size() > 60000 || (tex && s_run && (tex != s_run || nativeOf(tex) != s_runNative)))
		flush2d();
	if (tex)
	{
		s_run = tex;
		s_runNative = nativeOf(tex);
	}
	const C3D_RenderTarget* t = s_target;
	float lo[2] = { 0.0f, 0.0f }, hi[2] = { (float)t->width, (float)t->height };
	if (s_scissorOn)
	{
		for (int k = 0; k < 2; k++)
			lo[k] = std::max(lo[k], s_clip[k]), hi[k] = std::min(hi[k], s_clip[k + 2]);
	}
	Vertex2d a[12], b[12];
	for (int i = 0; i < n; i++)
	{
		a[i] = in[i];
		a[i].x += s_view2d[0];
		a[i].y += s_view2d[1];
	}
	for (int edge = 0; edge < 4 && n > 0; edge++)
	{
		const int axis = edge >> 1;
		const bool low = !(edge & 1);
		const float at = low ? lo[axis] : hi[axis];
		auto inside = [&](const Vertex2d& v) { float d = (axis ? v.y : v.x) - at; return low ? d : -d; };
		bool all = true;
		for (int i = 0; i < n; i++)
			all = all && inside(a[i]) >= 0.0f;
		if (all)
			continue;
		int m = 0;
		for (int i = 0; i < n; i++)
		{
			const Vertex2d &p = a[i], &q = a[(i + 1) % n];
			float dp = inside(p), dq = inside(q);
			if (dp >= 0.0f)
				b[m++] = p;
			if ((dp >= 0.0f) != (dq >= 0.0f))
			{
				float k = dp / (dp - dq);
				Vertex2d c = p;
				c.x += (q.x - p.x) * k, c.y += (q.y - p.y) * k;
				c.u += (q.u - p.u) * k, c.v += (q.v - p.v) * k;
				c.blend += (q.blend - p.blend) * k;
				if (p.color != q.color)
				{
					u32 mixed = 0;
					for (int s = 0; s < 32; s += 8)
					{
						float x = (float)(p.color >> s & 255), y = (float)(q.color >> s & 255);
						mixed |= (u32)(x + (y - x) * k + 0.5f) << s;
					}
					c.color = mixed;
				}
				b[m++] = c;
			}
		}
		n = m;
		memcpy(a, b, n * sizeof(Vertex2d));
	}
	if (n < 3)
		return;
	float at[2], scale[2];
	placeOf(t, at, scale);
	u16 base = (u16)s_verts.size();
	for (int i = 0; i < n; i++)
	{
		a[i].x = at[0] + a[i].x * scale[0];
		a[i].y = at[1] + a[i].y * scale[1];
		s_verts.push_back(a[i]);
	}
	for (int i = 1; i + 1 < n; i++)
	{
		s_indices.push_back(base);
		s_indices.push_back((u16)(base + i));
		s_indices.push_back((u16)(base + i + 1));
	}
}

// The whole of the scene (or the panel) in one colour, 0xAABBGGRR, its depth emptied
void clear(C3D_RenderTarget* t, u32 color)
{
	C3D_RenderTarget* was = s_target;
	if (was != t)
		flush2d();
	s_target = t;
	if (t->kind == C3D_RenderTarget::BOTTOM)
	{
		bool scissor = s_scissorOn;
		float view[2] = { s_view2d[0], s_view2d[1] };
		s_scissorOn = false;
		s_view2d[0] = s_view2d[1] = 0.0f;
		flush2d();
		C2D_DrawRectSolid(0, 0, 0, (float)t->width, (float)t->height, color);
		flush2d();                   // (while the panel is the target: displayPanelRecord keeps its pieces by that)
		s_scissorOn = scissor;
		s_view2d[0] = view[0], s_view2d[1] = view[1];
	}
	else if (openScene())
	{
		flush2d();
		float w, h;
		sceneSize(w, h);
		const u32 c = color | 0xFF000000;
		s_verts = { { 0, 0, 0, 0, 2, c }, { w, 0, 0, 0, 2, c }, { w, h, 0, 0, 2, c }, { 0, h, 0, 0, 2, c } };
		s_indices = { 0, 1, 2, 0, 2, 3 };
		send2d(whiteTexture(), true);
	}
	s_target = was;
}
}

// ---- frames

bool C3D_Init(size_t)
{
	s_screens[0].kind = C3D_RenderTarget::TOP;
	s_screens[0].width = 400, s_screens[0].height = 240;
	s_screens[1].kind = C3D_RenderTarget::BOTTOM;
	s_screens[1].width = 320, s_screens[1].height = 240;
	s_canvas.kind = C3D_RenderTarget::CANVAS;
	s_canvas.width = Gxm::kScreenW, s_canvas.height = Gxm::kScreenH;
	for (auto& e : s_env)
		C3D_TexEnvInit(&e);
	return true;
}
void C3D_Fini() {}

void gpuPrewarmShaders()
{
	if (!Gxm::ready())
		return;
	const u64 t0 = sysTick();
	int compiled = 0, kept = 0;
	const int made = prewarmStates(compiled, kept);
	if (kept)
		logf("gxm: %d of %d known combiner states made ready at the start in %.0f ms (%d compiled, the rest read from the card)",
			made, kept, sysTicksToMs(sysTick() - t0), compiled);
	else
		logf("gxm: no combiner states known yet (they are kept from this session on)");
}

bool C3D_FrameBegin(u8)
{
	if (!Gxm::ready())
		return true;
	if (s_inFrame)
		return false;
	diagWorkStop();
	Gxm::waitFrame();
	s_frameNo++;
	bury(false);
	diagWorkStart();
	s_inFrame = true;
	s_shown = false;
	s_scene = nullptr;
	s_target = nullptr;
	return true;
}

void C3D_FrameEnd(u8)
{
	if (!Gxm::ready())
	{
		diagFrame();
		return;
	}
	if (!s_inFrame)
		return;
	if (s_scene && onScreen(s_scene))
	{
		flush2d();
		diagOverlay();
		unbind();
	}
	endScene();
	diagWorkStop();
	if (s_shown)
		Gxm::present();
	s_inFrame = false;
	diagFrameDone(s_shown);
	diagWorkStart();
}

void C3D_FrameDrawOn(C3D_RenderTarget* t)
{
	if (t != s_target)
		flush2d();
	s_target = t;
}
float C3D_GetDrawingTime() { return 0.0f; }

// ---- render targets

C3D_RenderTarget* C3D_RenderTargetCreate(int, int, int, int)
{
	return &s_screens[0];            // (every one the game makes by size is the top screen's, in some depth format)
}

C3D_RenderTarget* C3D_RenderTargetCreateFromTex(C3D_Tex* tex, int, int, int)
{
	auto* t = new (std::nothrow) C3D_RenderTarget();
	if (!t)
		return nullptr;
	t->kind = C3D_RenderTarget::TEXTURE;
	t->width = tex->width;
	t->height = tex->height;
	t->tex = tex;
	if (!Gxm::ready())
		return t;
	const u32 w = tex->width, h = tex->height;
	const u32 depthW = (w + SCE_GXM_TILE_SIZEX - 1) & ~(SCE_GXM_TILE_SIZEX - 1);
	const u32 depthH = (h + SCE_GXM_TILE_SIZEY - 1) & ~(SCE_GXM_TILE_SIZEY - 1);
	SceGxmRenderTargetParams rp;
	memset(&rp, 0, sizeof(rp));
	rp.width = (uint16_t)w;
	rp.height = (uint16_t)h;
	rp.scenesPerFrame = 1;
	rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
	rp.driverMemBlock = -1;
	t->depthMem = cdramAlloc(depthW * depthH * 4, SCE_GXM_DEPTHSTENCIL_SURFACE_ALIGNMENT);
	if (!t->depthMem)
		t->depthMem = gpuMemAlloc(depthW * depthH * 4, SCE_GXM_DEPTHSTENCIL_SURFACE_ALIGNMENT);
	bool ok = t->depthMem && tex->data && sceGxmCreateRenderTarget(&rp, &t->rt) >= 0
		&& sceGxmColorSurfaceInit(&t->color, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
			SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, w, h, w, tex->data) >= 0
		&& sceGxmDepthStencilSurfaceInit(&t->depth, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,
			depthW, t->depthMem, nullptr) >= 0;
	if (ok)
	{
		// (the map is drawn over several frames, a share in each: its depth kept from one to the next)
		sceGxmDepthStencilSurfaceSetForceLoadMode(&t->depth, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED);
		sceGxmDepthStencilSurfaceSetForceStoreMode(&t->depth, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
		auto* g = new Gxm::Texture();
		ok = sceGxmTextureInitLinear(&g->gxm, tex->data, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, 0) >= 0;
		g->width = w, g->height = h, g->levels = 1;
		g->valid = ok;
		tex->native = g;             // (its memory is the texture's data: freed with that)
	}
	if (!ok)
	{
		logf("gpu: a %ux%u picture can't be drawn on", (unsigned)w, (unsigned)h);
		C3D_RenderTargetDelete(t);
		return nullptr;
	}
	return t;
}

void C3D_RenderTargetSetOutput(C3D_RenderTarget*, int, int, u32) {}

void C3D_RenderTargetClear(C3D_RenderTarget* t, int, u32 c, u32)
{
	if (t && s_inFrame)
		clear(t, c >> 24 | (c >> 8 & 0xFF00) | (c << 8 & 0xFF0000) | 0xFF000000);       // (0xRRGGBBAA)
}

void C3D_RenderTargetDelete(C3D_RenderTarget* t)
{
	if (!t || onScreen(t))
		return;
	if (s_scene == t)
		endScene();
	if (s_target == t)
		s_target = nullptr;
	if (t->rt)
		sceGxmDestroyRenderTarget(t->rt);
	if (inCdram(t->depthMem))
		cdramRelease(t->depthMem);
	else
		gpuMemRelease(t->depthMem);
	delete t;
}

C3D_RenderTarget* C2D_Canvas() { return &s_canvas; }
C3D_RenderTarget* C2D_CreateScreenTarget(int screen, int)
{
	return &s_screens[screen == GFX_TOP ? 0 : 1];
}

// ---- state

void C3D_DepthTest(bool enable, int function, int writemask)
{
	s_depthOn = enable;
	s_depthFunc = function;
	s_depthWrite = writemask == GPU_WRITE_ALL;
}
void C3D_DepthMap(bool, float zScale, float zOffset) { s_zScale = zScale; s_zOffset = zOffset; }
void C3D_CullFace(int mode) { s_cull = mode; }
void C3D_AlphaTest(bool enable, int function, int ref)
{
	s_envDirty = s_envDirty || enable != s_alphaTestOn || function != s_alphaFunc || ref != s_alphaRef;
	s_alphaTestOn = enable;
	s_alphaFunc = function;
	s_alphaRef = ref;
}
void C3D_AlphaBlend(int, int, int srcClr, int dstClr, int srcAlpha, int dstAlpha)
{
	const int b[4] = { srcClr, dstClr, srcAlpha, dstAlpha };
	s_envDirty = s_envDirty || memcmp(b, s_blend, sizeof(b)) != 0;
	memcpy(s_blend, b, sizeof(b));
}
void C2D_Clip(float x, float y, float w, float h)
{
	s_scissorOn = true;
	s_clip[0] = x, s_clip[1] = y, s_clip[2] = x + w, s_clip[3] = y + h;
}
void C2D_ClipOff() { s_scissorOn = false; }

// ---- textures

bool C3D_TexInit(C3D_Tex* t, u16 w, u16 h, int fmt)
{
	t->width = w;
	t->height = h;
	t->fmt = fmt;
	t->size = (u32)w * h * texBits(fmt) / 8;
	t->maxLevel = 0;
	t->wrapS = t->wrapT = GPU_CLAMP_TO_EDGE;
	t->filter = GPU_NEAREST;
	t->native = nullptr;
	t->data = gpuMemAlloc(t->size ? t->size : 16, 256);
	if (t->data)
		memset(t->data, 0, t->size);
	return t->data != nullptr;
}
bool C3D_TexInitVRAM(C3D_Tex* t, u16 w, u16 h, int fmt) { return C3D_TexInit(t, w, h, fmt); }

void C3D_TexDelete(C3D_Tex* t)
{
	if (sysIsMainThread())
	{
		// (pieces waiting to be drawn with it go out first)
		if (s_run == t)
			flush2d();
		for (C3D_Tex*& u : s_units)
			if (u == t)
				u = nullptr;
		for (const Run& r : s_panelRuns)
			if (r.tex == t)
				s_panelKept = false;
	}
	if (t->native || t->data)
	{
		SysLockGuard<SysLock> g(&s_deadLock);
		s_dead.push_back({ nativeOf(t), t->data, s_frameNo });
	}
	t->native = nullptr;
	t->data = nullptr;
}

// A picture the game wrote itself (the fog's ramp, the map's fog): its texels lie in the 3DS's order (8 x 8 tiles, Morton
// order inside one, alpha in the low byte), put in rows here
void C3D_TexFlush(C3D_Tex* t)
{
	if (!Gxm::ready() || !t->data || t->fmt != GPU_RGBA8)
		return;
	const u32 w = t->width, h = t->height;
	std::vector<u8> rows((size_t)w * h * 4);
	const u8* d = (const u8*)t->data;
	for (u32 y = 0; y < h; y++)
		for (u32 x = 0; x < w; x++)
		{
			u32 m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
			const u8* s = d + ((size_t)((y >> 3) * (w >> 3) + (x >> 3)) * 64 + m) * 4;
			u8* o = &rows[((size_t)y * w + x) * 4];
			o[0] = s[3], o[1] = s[2], o[2] = s[1], o[3] = s[0];
		}
	auto* g = nativeOf(t);
	if (!g)
	{
		g = new Gxm::Texture();
		if (!Gxm::textureCreateRgba(*g, rows.data(), w, h))
		{
			delete g;
			return;
		}
		t->native = g;
		return;
	}
	// (its rows are whole multiples of 8 texels, as every one of these is wide)
	memcpy(g->mem, rows.data(), rows.size());
	gpuMemFlush(g->mem, rows.size());
}
void C3D_TexSetFilter(C3D_Tex* t, int mag, int) { t->filter = mag; }
void C3D_TexSetWrap(C3D_Tex* t, int s, int tt) { t->wrapS = s; t->wrapT = tt; }
void C3D_TexBind(int unit, C3D_Tex* t)
{
	if (unit < 0 || unit >= 3)
		return;
	if (unit == 1 && (!!t != !!s_units[1] || (t && t->alphaIsU != s_units[1]->alphaIsU)))
		s_envDirty = true;
	s_units[unit] = t;
}

bool C3D_TexFromPicture(C3D_Tex* tex, const char* key)
{
	if (!Gxm::ready())
	{
		// (no GPU: the game runs on under the diagnostic screen)
		*tex = C3D_Tex();
		tex->width = tex->height = 8;
		return Vfs::exists(key);
	}
	std::vector<u8> file;
	Image img;
	std::string error;
	LoadSplit& split = loadSplit();
	const u64 at0 = sysTick();
	if (!Vfs::read(key, file))
		return false;
	const u64 at1 = sysTick();
	split.texRead += at1 - at0;
	split.texBytes += file.size();
	split.textures++;
	if (!imageDecode(file.data(), file.size(), key, img, &error))
	{
		logf("gpu: %s: %s", key, error.c_str());
		return false;
	}
	std::vector<u8>().swap(file);
	const u64 at2 = sysTick();
	split.texDecode += at2 - at1;
	auto* g = new (std::nothrow) Gxm::Texture();
	const bool made = g && Gxm::textureCreate(*g, img, key);
	split.texMake += sysTick() - at2;
	if (!made)
	{
		delete g;
		return false;
	}
	*tex = C3D_Tex();
	tex->width = (u16)g->width;
	tex->height = (u16)g->height;
	tex->size = g->bytes;
	tex->filter = GPU_LINEAR;
	tex->native = g;
	return true;
}

// The 3DS's own texture files aren't read here: a picture comes from Data Files or the converter's folder over it
Tex3DS_Texture Tex3DS_TextureImport(const void*, size_t, C3D_Tex*, void*, bool) { return nullptr; }
Tex3DS_Texture Tex3DS_TextureImportStdio(FILE*, C3D_Tex*, void*, bool) { return nullptr; }
void Tex3DS_TextureFree(Tex3DS_Texture) {}

// ---- the texture combiners

C3D_TexEnv* C3D_GetTexEnv(int id) { return &s_env[std::clamp(id, 0, 5)]; }
void C3D_TexEnvInit(C3D_TexEnv* env)
{
	for (int i = 0; i < 3; i++)
	{
		env->srcRgb[i] = env->srcAlpha[i] = i == 0 ? GPU_PREVIOUS : GPU_PRIMARY_COLOR;
		env->opRgb[i] = GPU_TEVOP_RGB_SRC_COLOR;
		env->opAlpha[i] = GPU_TEVOP_A_SRC_ALPHA;
	}
	env->funcRgb = env->funcAlpha = GPU_REPLACE;
	env->scaleRgb = env->scaleAlpha = 1.0f;
	env->color = 0xFFFFFFFF;
	s_envDirty = true;
}
void C3D_TexEnvSrc(C3D_TexEnv* env, int mode, int s1, int s2, int s3)
{
	if (mode & C3D_RGB)
		env->srcRgb[0] = s1, env->srcRgb[1] = s2, env->srcRgb[2] = s3;
	if (mode & C3D_Alpha)
		env->srcAlpha[0] = s1, env->srcAlpha[1] = s2, env->srcAlpha[2] = s3;
	s_envDirty = true;
}
void C3D_TexEnvOpRgb(C3D_TexEnv* env, int o1, int o2, int o3)
{
	env->opRgb[0] = o1, env->opRgb[1] = o2, env->opRgb[2] = o3;
	s_envDirty = true;
}
void C3D_TexEnvFunc(C3D_TexEnv* env, int mode, int func)
{
	if (mode & C3D_RGB)
		env->funcRgb = func;
	if (mode & C3D_Alpha)
		env->funcAlpha = func;
	s_envDirty = true;
}
void C3D_TexEnvColor(C3D_TexEnv* env, u32 color)
{
	env->color = color;
	s_envDirty = true;
}
void C3D_TexEnvScale(C3D_TexEnv* env, int mode, int scale)
{
	float f = scale == GPU_TEVSCALE_4 ? 4.0f : scale == GPU_TEVSCALE_2 ? 2.0f : 1.0f;
	if (mode & C3D_RGB)
		env->scaleRgb = f;
	if (mode & C3D_Alpha)
		env->scaleAlpha = f;
	s_envDirty = true;
}

// ---- shaders and their uniforms

DVLB_s* DVLB_ParseFile(u32*, u32) { return new DVLB_s(); }
void DVLB_Free(DVLB_s* d) { delete d; }
int shaderProgramInit(shaderProgram_s* p)
{
	static shaderInstance_s si;
	p->vertexShader = &si;
	return 0;
}
int shaderProgramFree(shaderProgram_s*) { return 0; }
int shaderProgramSetVsh(shaderProgram_s*, DVLE_s*) { return 0; }
// (the rows of world_v.cg's array)
s8 shaderInstanceGetUniformLocation(shaderInstance_s*, const char* name)
{
	static const struct { const char* name; int slot; } kSlots[] = { { "projection", 0 }, { "modelView", 4 },
		{ "uvOffset", 8 }, { "fogVec", 9 }, { "posOffset", 10 }, { "posScale", 11 }, { "uvScale", 12 }, { "tint", 13 },
		{ "lightPos", 14 }, { "lightColor", 15 }, { "ambientAdd", 16 }, { "torchVec", 17 }, { "stereoCurve", 18 },
		{ "bones", 19 }, { "lamp", 19 }, { "sideLight", 20 }, { "gammaOn", 0 }, { "lightOn", 1 }, { "stereoOn", 2 } };
	for (auto& s : kSlots)
		if (strcmp(s.name, name) == 0)
			return (s8)s.slot;
	return -1;
}
void C3D_BindProgram(shaderProgram_s*) {}

static void takeStaged()
{
	for (int i = s_stagedFrom; i < s_stagedTo; i++)
	{
		s_unif[i][0] = s_staged[i].x, s_unif[i][1] = s_staged[i].y;
		s_unif[i][2] = s_staged[i].z, s_unif[i][3] = s_staged[i].w;
	}
	s_stagedFrom = s_stagedTo = 0;
}
C3D_FVec* C3D_FVUnifWritePtr(int, int id, int size)
{
	static C3D_FVec spare[96];
	if (id < 0 || size < 0 || id + size > 96)
		return spare;
	takeStaged();
	s_stagedFrom = id;
	s_stagedTo = id + size;
	s_boneRows = id + size;
	s_unifDirty = true;
	return &s_staged[id];
}
void C3D_FVUnifSet(int, int id, float x, float y, float z, float w)
{
	if (id < 0 || id >= 96)
		return;
	if (s_stagedTo)
		takeStaged();
	float* u = s_unif[id];
	if (u[0] == x && u[1] == y && u[2] == z && u[3] == w)
		return;
	u[0] = x, u[1] = y, u[2] = z, u[3] = w;
	s_unifDirty = true;
}
void C3D_BoolUnifSet(int, int id, bool value)
{
	bool& b = id == 0 ? s_gammaOn : s_lightOn;
	if (id > 1 || b == value)
		return;
	b = value;
	s_unifDirty = true;
}
void C3D_FVUnifMtx4x4(int, int id, const C3D_Mtx* m)
{
	for (int r = 0; r < 4; r++)
		C3D_FVUnifSet(GPU_VERTEX_SHADER, id + r, m->r[r].x, m->r[r].y, m->r[r].z, m->r[r].w);
}

// ---- vertex layouts and the draws

C3D_AttrInfo* C3D_GetAttrInfo() { return &s_attr; }
void AttrInfo_Init(C3D_AttrInfo* info) { info->count = 0; }
int AttrInfo_AddLoader(C3D_AttrInfo* info, int, int format, int count)
{
	if (info->count >= 8)
		return -1;
	info->format[info->count] = format;
	info->elements[info->count] = count;
	return info->count++;
}
C3D_BufInfo* C3D_GetBufInfo() { return &s_buf; }
void BufInfo_Init(C3D_BufInfo* info)
{
	info->data = nullptr;
	info->stride = 0;
	info->data2 = nullptr;
	info->stride2 = 0;
	info->split = 8;
}
int BufInfo_Add(C3D_BufInfo* info, const void* data, ptrdiff_t stride, int attribCount, u64)
{
	if (info->data)
	{
		info->data2 = data;
		info->stride2 = (int)stride;
		return 1;
	}
	info->data = data;
	info->stride = (int)stride;
	info->split = attribCount;
	return 0;
}

static SceGxmDepthFunc depthFunc(int f)
{
	switch (f)
	{
	case GPU_NEVER: return SCE_GXM_DEPTH_FUNC_NEVER;
	case GPU_LESS: return SCE_GXM_DEPTH_FUNC_LESS;
	case GPU_LEQUAL: return SCE_GXM_DEPTH_FUNC_LESS_EQUAL;
	case GPU_EQUAL: return SCE_GXM_DEPTH_FUNC_EQUAL;
	case GPU_NOTEQUAL: return SCE_GXM_DEPTH_FUNC_NOT_EQUAL;
	case GPU_GREATER: return SCE_GXM_DEPTH_FUNC_GREATER;
	case GPU_GEQUAL: return SCE_GXM_DEPTH_FUNC_GREATER_EQUAL;
	default: return SCE_GXM_DEPTH_FUNC_ALWAYS;
	}
}

void C3D_DrawElements(int, int count, int, const void* indices)
{
	if (count < 3 || !s_buf.data || !openScene())
		return;
	// (memory the GPU can't read would stop it for good)
	if (!gpuMemOwns(s_buf.data) || !gpuMemOwns(indices) || (s_buf.data2 && !gpuMemOwns(s_buf.data2)))
	{
		monitorOnce("gpu-memory", "gpu: a draw from memory outside the GPU's (vertices %p, indices %p), left out", s_buf.data,
			indices);
		return;
	}
	flush2d();
	if (s_stagedTo)
		takeStaged();
	if (s_envDirty)
	{
		// Each batch sets its combiners from the start (C3D_TexEnvInit, then its own): the same state as the last draw's,
		// most of the time, and then the fragment program and its colours sent are as they were
		static C3D_TexEnv sentEnv[6];
		static int sent[10];
		static bool sentValid = false;
		const int now[10] = { s_alphaTestOn, s_alphaFunc, s_alphaRef, s_blend[0], s_blend[1], s_blend[2], s_blend[3],
			s_units[1] != nullptr, s_units[1] && s_units[1]->alphaIsU, (int)(intptr_t)s_scene };
		if (sentValid && memcmp(now, sent, sizeof(now)) == 0 && memcmp(sentEnv, s_env, sizeof(sentEnv)) == 0)
			s_envDirty = false;
		else
		{
			memcpy(sent, now, sizeof(sent));
			memcpy(sentEnv, s_env, sizeof(sentEnv));
			sentValid = true;
		}
	}
	const VertexProgram* v = vertexProgram();
	static const FragmentProgram* f = nullptr;
	static u32 fragmentFor = ~0u;
	if (v && (s_envDirty || !f || fragmentFor != (v->key & 3)))
	{
		f = fragmentProgram(*v);
		fragmentFor = v->key & 3;
	}
	if (!v || !f)
		return;
	SceGxmContext* ctx = Gxm::context();
	bool newVertex = s_bound.vp != v->program, newFragment = s_bound.fp != f->program;
	if (newVertex)
		sceGxmSetVertexProgram(ctx, v->program);
	if (newFragment)
		sceGxmSetFragmentProgram(ctx, f->program);
	s_bound.vp = v->program;
	s_bound.fp = f->program;
	setDepth(s_depthOn ? depthFunc(s_depthFunc) : SCE_GXM_DEPTH_FUNC_ALWAYS, s_depthOn && s_depthWrite);
	setCull(s_cull == GPU_CULL_BACK_CCW ? SCE_GXM_CULL_CW : SCE_GXM_CULL_NONE);
	// (the vertex shader turned the depth round: the game's map is of the depth it had)
	setDepthRange(-s_zScale, s_zOffset);
	for (int i = 0; i < 2; i++)
		if (f->shader->tex[i])
		{
			// (the sampler as it was made for the last draw if it is of the same texture, wrapped and filtered alike: four
			// calls into GXM a draw less)
			static SceGxmTexture made[2], from[2];
			static int madeWith[2] = { -1, -1 };
			C3D_Tex* t = s_units[i];
			Gxm::Texture* n = nativeOf(t);
			if (!n)
			{
				setTexture(i, whiteTexture());
				continue;
			}
			const int with = t->wrapS + t->wrapT * 1000 + t->filter * 1000000;     // (the values are past 100)
			if (madeWith[i] != with || memcmp(&from[i], &n->gxm, sizeof(SceGxmTexture)) != 0)
			{
				made[i] = sampled(t, false);
				from[i] = n->gxm;
				madeWith[i] = with;
			}
			setTexture(i, made[i]);
		}
	if (newVertex || s_unifDirty)
	{
		void* u = nullptr;
		if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &u) < 0)
			return;
		const bool skin = s_attr.count >= 5;
		int rows = std::min(v->rows, skin ? std::max(19, s_boneRows) : 21);
		memcpy(u, s_unif, rows * 16);
		if (!s_lightOn)
			memset((float*)u + 15 * 4, 0, 16);           // (no carried light: its colour nothing)
		s_unifDirty = false;
	}
	if (f->shader->constants && (newFragment || s_envDirty))
	{
		void* u = nullptr;
		if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u) < 0)
			return;
		float k[7][4] = {};
		for (int i = 0; i < 6; i++)
			for (int c = 0; c < 4; c++)
				k[i][c] = (float)(s_env[i].color >> (c * 8) & 255) / 255.0f;
		k[6][0] = ((float)s_alphaRef + (s_alphaFunc == GPU_GEQUAL ? -0.5f : 0.5f)) / 255.0f;
		memcpy(u, k, f->shader->constants * 16);
	}
	s_envDirty = false;
	sceGxmSetVertexStream(ctx, 0, s_buf.data);
	if (s_buf.data2)
		sceGxmSetVertexStream(ctx, 1, s_buf.data2);
	int r = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, (unsigned)(count / 3 * 3));
	if (r < 0)
		monitorOnce("gpu-draw", "gpu: sceGxmDraw failed (%08x)", (unsigned)r);
}

void gpuMemReclaim()
{
	Gxm::finish();
	bury(true);
}

// ---- the HUD's panel kept: most of it shows the same for seconds, and building it again (its text above all) costs the
// CPU more than drawing it, so the frames between two builds draw the pieces the last one made

void displayPanelRecord(bool on)
{
	flush2d();
	if (on)
		s_panelRuns.clear();
	s_panelRecording = on;
	s_panelKept = !on;
}

bool displayPanelReplay()
{
	if (!s_panelKept || s_panelRuns.empty())
		return false;
	s_target = &s_screens[1];
	if (!openScene())
		return false;
	flush2d();
	for (const Run& r : s_panelRuns)
	{
		if (r.tex && !nativeOf(r.tex))
			continue;
		s_verts = r.verts;
		s_indices = r.indices;
		send2d(r.tex ? sampled(r.tex, true) : whiteTexture(), false);
	}
	return true;
}

// ---- citro2d

void C2D_Prepare() {}
void C2D_SceneBegin(C3D_RenderTarget* t) { C3D_FrameDrawOn(t); }
void C2D_TargetClear(C3D_RenderTarget* t, u32 color)
{
	if (t && s_inFrame)
		clear(t, color);
}
void C2D_ViewReset() { s_view2d[0] = s_view2d[1] = 0.0f; }
void C2D_ViewTranslate(float x, float y) { s_view2d[0] += x; s_view2d[1] += y; }

bool C2D_DrawRectSolid(float x, float y, float, float w, float h, u32 c)
{
	if (w < 0.0f)
		x += w, w = -w;
	if (h < 0.0f)
		y += h, h = -h;
	const Vertex2d v[4] = { { x, y, 0, 0, 2, c }, { x + w, y, 0, 0, 2, c }, { x + w, y + h, 0, 0, 2, c }, { x, y + h, 0, 0, 2, c } };
	piece(v, 4, nullptr);
	return true;
}

bool C2D_DrawTriangle(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2, float)
{
	const Vertex2d v[3] = { { x0, y0, 0, 0, 2, c0 }, { x1, y1, 0, 0, 2, c1 }, { x2, y2, 0, 0, 2, c2 } };
	piece(v, 3, nullptr);
	return true;
}

// Corners around (cx, cy), turned by angle; the subtexture's v runs up from the picture's foot
static bool drawImage(C2D_Image img, float cx, float cy, float hw, float hh, float angle, const C2D_ImageTint* tint)
{
	if (!img.tex || !img.subtex)
		return true;
	const Tex3DS_SubTexture* s = img.subtex;
	const float c = cosf(angle), sn = sinf(angle);
	// (around the piece: top left, top right, bottom right, bottom left; the tint's corners are in reading order)
	static const float kCorner[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
	static const int kTint[4] = { 0, 1, 3, 2 };
	const float uv[4][2] = { { s->left, s->top }, { s->right, s->top }, { s->right, s->bottom }, { s->left, s->bottom } };
	Vertex2d v[4];
	for (int i = 0; i < 4; i++)
	{
		const float dx = kCorner[i][0] * hw, dy = kCorner[i][1] * hh;
		const C2D_Tint t = tint ? tint->corners[kTint[i]] : C2D_Tint{ 0xFFFFFFFF, 0.0f };
		v[i] = { cx + dx * c - dy * sn, cy + dx * sn + dy * c, uv[i][0], 1.0f - uv[i][1], std::clamp(t.blend, 0.0f, 1.0f), t.color };
	}
	piece(v, 4, img.tex);
	return true;
}

bool C2D_DrawImageAt(C2D_Image img, float x, float y, float, const C2D_ImageTint* tint, float sx, float sy)
{
	if (!img.subtex)
		return true;
	float w = img.subtex->width * sx, h = img.subtex->height * sy;
	return drawImage(img, x + w / 2, y + h / 2, w / 2, h / 2, 0.0f, tint);
}

bool C2D_DrawImageAtRotated(C2D_Image img, float x, float y, float, float angle, const C2D_ImageTint* tint, float sx, float sy)
{
	if (!img.subtex)
		return true;
	return drawImage(img, x, y, img.subtex->width * sx / 2, img.subtex->height * sy / 2, angle, tint);
}

// Before the theme's Morrowind font is loaded, as on the setup screens of a Vita with none of Morrowind's files yet: OpenMW's
// Mystic Cards (extern/mysticcards), 30 to a line as the 3DS's system font was
static const float kSystemScale = 30.0f / MysticCards::kLine;

int systemFontWidth(int cp)
{
	const int g = cp >= 32 && cp < 127 ? cp - 32 : '?' - 32;
	return (int)lroundf(MysticCards::kWidth[g] * 0.25f * kSystemScale);
}

void C2D_DrawText(const C2D_Text* t, u32, float x, float y, float, float sx, float sy, ...)
{
	if (!t || !t->s)
		return;
	va_list args;
	va_start(args, sy);
	u32 color = va_arg(args, u32);
	va_end(args);
	using namespace MysticCards;
	const int w = kCellW * kCols, h = kCellH * kRows;
	static Gxm::Texture sheet;
	static C3D_Tex font;
	if (!font.native)
	{
		std::vector<u8> px((size_t)w * h * 4, 255);
		for (int i = 0; i < w * h; i++)
			px[i * 4 + 3] = (u8)((i & 1 ? kSheet[i / 2] >> 4 : kSheet[i / 2] & 15) * 17);
		Gxm::textureCreateRgba(sheet, px.data(), w, h);
		if (!sheet.valid)
			return;
		font.native = &sheet;
		font.width = (u16)w, font.height = (u16)h;
	}
	float pen = x;
	const float kx = kSystemScale * sx, ky = kSystemScale * sy;
	for (const char* p = t->s; *p; p++)
	{
		if ((u8)*p >= 0x80 && ((u8)*p & 0xC0) == 0x80)
			continue;
		const int g = *p >= 32 && *p < 127 ? *p - 32 : '?' - 32;
		if (g)
		{
			const float u = (float)(g % kCols) / kCols, v0 = (float)(g / kCols) / kRows, l = pen - kLeft * kx, top = y - kTop * ky;
			const float r = l + kCellW * kx, b = top + kCellH * ky, u1 = u + 1.0f / kCols, v1 = v0 + 1.0f / kRows;
			const Vertex2d v[4] = { { l, top, u, v0, 1, color }, { r, top, u1, v0, 1, color }, { r, b, u1, v1, 1, color }, { l, b, u, v1, 1, color } };
			piece(v, 4, &font);
		}
		pen += systemFontWidth(g + 32) * sx;
	}
}
