// The legacy layer (legacy/citro3d.h): the 3DS's assembled vertex shader. Nothing on the Vita; the PC test build's
// software GPU (tools/test/native/native_gpu.cpp) runs shaders/cell.v.pica as C++ instead
#pragma once
#include "platform/sys.hpp"
static const u8 cell_shbin[4] = { 0 };
static const u32 cell_shbin_size = sizeof(cell_shbin);
