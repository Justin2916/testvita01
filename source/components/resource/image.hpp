#pragma once

// A picture from Morrowind's own files (Data Files: components/vfs), decoded into what the Vita's GPU takes. DDS keeps
// its DXT blocks as they are (the GPU samples DXT1 / 3 / 5 itself: GXM's UBC1 / 2 / 3) with the mip levels the file
// has; uncompressed DDS, TGA and BMP become 8-bit RGBA. The GPU's own layout (swizzling) is the renderer's: here the
// levels are in rows, as the files hold them. Shared by the Vita and the PC test build.
#include <string>
#include <vector>

#include "platform/sys.hpp"

enum ImageFormat
{
	IMAGE_RGBA8,                     // 4 bytes a texel: r, g, b, a
	IMAGE_DXT1,                      // 8 bytes a 4 x 4 block
	IMAGE_DXT3,                      // 16 bytes a block (explicit 4-bit alpha)
	IMAGE_DXT5,                      // 16 bytes a block (interpolated alpha)
};

struct Image
{
	ImageFormat format = IMAGE_RGBA8;
	u32 width = 0, height = 0;
	u32 levels = 0;                  // mip levels, the full size first
	std::vector<u8> data;            // every level back to back
	std::vector<u32> levelOffset, levelSize;
	bool alpha = false;              // some texel isn't opaque (DXT1: the file uses its transparent colour; DXT3 / 5:
	                                 // assumed, the blocks aren't read)
};

bool imageCompressed(ImageFormat f);
// Bytes of a 4 x 4 block (DXT) or of a texel (RGBA8)
u32 imageUnitBytes(ImageFormat f);
// A level's size in bytes, as the file lays it out (blocks round up: a 2 x 2 level is one block)
u32 imageLevelBytes(ImageFormat f, u32 width, u32 height);
// One axis of level l: halved each level, never under 1
inline u32 imageLevelDim(u32 full, u32 level)
{
	u32 d = full >> level;
	return d ? d : 1;
}

// Decodes a file by what it starts with (DDS) or by its name's extension (.tga, .bmp). False, with a reason in error:
// a format it doesn't read, or a file cut short
bool imageDecode(const u8* data, size_t size, const std::string& name, Image& out, std::string* error = nullptr);

// DXT into RGBA8, every level (a size the GPU can't take compressed: not a power of two). True if it was converted or
// already RGBA8
bool imageToRgba(Image& img);

// The levels kept up to n (the smallest ones dropped)
void imageKeepLevels(Image& img, u32 n);
