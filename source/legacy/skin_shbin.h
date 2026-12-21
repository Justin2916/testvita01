// The legacy layer (legacy/citro3d.h): the 3DS's assembled skinning shader. Nothing on the Vita; the PC test build's
// software GPU (tools/test/native/native_gpu.cpp) runs shaders/skin.v.pica as C++ instead
#pragma once
#include "platform/sys.hpp"
static const u8 skin_shbin[4] = { 0 };
static const u32 skin_shbin_size = sizeof(skin_shbin);
