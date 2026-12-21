#pragma once

// The legacy combiners (citro3d's TexEnv) written out as a Cg pixel shader for the Vita (platform/vita/legacygpu.cpp). In a
// file of its own, as the PC build writes out every one the game asks for too (VITAWIND_SHADERS, tools/vita/shaders.py):
// the package carries them all compiled, so that a player needs no shader compiler
#include <algorithm>
#include <string>

#include <citro3d.h>

namespace Combiner
{
// What a shader reads: its textures, and how many rows of k, the stages' constants (0: none)
struct CombinerUse { bool tex[2] = { false, false }; int constants = 0; };

inline int argsOf(int func)
{
	return func == GPU_REPLACE ? 1 : func == GPU_INTERPOLATE || func == GPU_MULTIPLY_ADD ? 3 : 2;
}

inline bool passes(const C3D_TexEnv& e)
{
	return e.funcRgb == GPU_REPLACE && e.srcRgb[0] == GPU_PREVIOUS && e.opRgb[0] == GPU_TEVOP_RGB_SRC_COLOR
		&& e.funcAlpha == GPU_REPLACE && e.srcAlpha[0] == GPU_PREVIOUS && e.scaleRgb == 1.0f && e.scaleAlpha == 1.0f;
}

inline u32 hashByte(u32 h, int v) { return (h ^ (u32)(v & 0xFF)) * 16777619u; }

inline std::string combine(int func, const std::string& a, const std::string& b, const std::string& c, float scale)
{
	std::string s;
	switch (func)
	{
	case GPU_MODULATE: s = a + " * " + b; break;
	case GPU_ADD: s = "saturate(" + a + " + " + b + ")"; break;
	case GPU_SUBTRACT: s = "saturate(" + a + " - " + b + ")"; break;
	case GPU_INTERPOLATE: s = "lerp(" + b + ", " + a + ", " + c + ")"; break;
	case GPU_MULTIPLY_ADD: s = "saturate(" + a + " * " + b + " + " + c + ")"; break;
	default: s = a; break;
	}
	if (scale != 1.0f)
		s = "saturate((" + s + ") * " + (scale == 4.0f ? "4.0" : "2.0") + ")";
	return s;
}

// The combiners' stages as a shader. t0, t1 the textures, c the light the vertices carry, k the stages' constants (k[6].x
// the alpha test's reference), p what the stage before gave. rampFog: texture 1 is the fog's ramp, whose alpha is the
// coordinate itself, so a stage that only fogs reads no second texture
inline std::string combinerSource(const C3D_TexEnv env[6], bool alphaTest, bool rampFog, CombinerUse& out)
{
	bool tex1Rgb = false;
	auto name = [&](int src, int stage) -> std::string {
		switch (src)
		{
		case GPU_TEXTURE0: out.tex[0] = true; return "t0";
		case GPU_TEXTURE1: out.tex[1] = true; return "t1";
		case GPU_PRIMARY_COLOR: return "c";
		case GPU_CONSTANT:
			out.constants = std::max(out.constants, stage + 1);
			return "k[" + std::to_string(stage) + "]";
		default: return "p";
		}
	};
	std::string body;
	for (int i = 0; i < 6; i++)
	{
		const C3D_TexEnv& e = env[i];
		if (i > 0 && passes(e))
			continue;
		std::string rgb[3], al[3];
		for (int a = 0; a < 3; a++)
		{
			if (a < argsOf(e.funcRgb))
			{
				rgb[a] = "(half3)" + name(e.srcRgb[a], i) + (e.opRgb[a] == GPU_TEVOP_RGB_SRC_ALPHA ? ".aaa"
					: e.opRgb[a] == GPU_TEVOP_RGB_SRC_G ? ".ggg" : ".rgb");
				tex1Rgb = tex1Rgb || (e.srcRgb[a] == GPU_TEXTURE1 && e.opRgb[a] != GPU_TEVOP_RGB_SRC_ALPHA);
			}
			if (a < argsOf(e.funcAlpha))
				al[a] = "(half)" + name(e.srcAlpha[a], i) + ".a";
		}
		body += "\tp = half4(" + combine(e.funcRgb, rgb[0], rgb[1], rgb[2], e.scaleRgb) + ",\n\t\t"
			+ combine(e.funcAlpha, al[0], al[1], al[2], e.scaleAlpha) + ");\n";
	}
	if (alphaTest)
		out.constants = 7;
	const bool sample1 = out.tex[1] && (!rampFog || tex1Rgb);
	std::string s = "float4 main(float2 vTexcoord : TEXCOORD0, float2 vFog : TEXCOORD1, float4 vColor : COLOR";
	if (out.tex[0])
		s += ",\n\tuniform sampler2D uTexture0 : TEXUNIT0";
	if (sample1)
		s += ",\n\tuniform sampler2D uTexture1 : TEXUNIT1";
	if (out.constants)
		s += ",\n\tuniform float4 k[7]";
	s += ")\n{\n\thalf4 c = (half4)vColor;\n\thalf4 p = half4(0.0, 0.0, 0.0, 0.0);\n";
	if (out.tex[0])
		s += "\thalf4 t0 = (half4)tex2D(uTexture0, vTexcoord);\n";
	if (sample1)
		s += "\thalf4 t1 = (half4)tex2D(uTexture1, vFog);\n";
	else if (out.tex[1])
		s += "\thalf4 t1 = half4(0.0, 0.0, 0.0, saturate(vFog.x));\n";
	s += body;
	if (alphaTest)
		s += "\tif (p.a < (half)k[6].x)\n\t\tdiscard;\n";
	s += "\treturn p;\n}\n";
	out.tex[1] = sample1;
	return s;
}

// Its name: by what it does, so two states that come to the same shader share it
inline std::string combinerName(const std::string& source)
{
	u32 h = 2166136261u;
	for (char ch : source)
		h = hashByte(h, ch);
	char name[32];
	snprintf(name, sizeof(name), "pixel_%08x_f", (unsigned)h);
	return name;
}
}
