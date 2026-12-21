#include "components/resource/image.hpp"

#include <algorithm>
#include <cstring>

namespace
{
u16 le16(const u8* p)
{
	return (u16)(p[0] | (p[1] << 8));
}

u32 le32(const u8* p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
}

bool fail(std::string* error, const char* why)
{
	if (error)
		*error = why;
	return false;
}

std::string lowerExt(const std::string& name)
{
	size_t dot = name.rfind('.');
	std::string e = dot == std::string::npos ? "" : name.substr(dot);
	for (char& c : e)
		c = (char)tolower((unsigned char)c);
	return e;
}

void setRgba(Image& out, u32 w, u32 h)
{
	out.format = IMAGE_RGBA8;
	out.width = w;
	out.height = h;
	out.levels = 1;
	out.data.assign((size_t)w * h * 4, 0);
	out.levelOffset = { 0 };
	out.levelSize = { (u32)out.data.size() };
}

void noteAlpha(Image& out)
{
	out.alpha = false;
	for (size_t i = 3; i < out.data.size(); i += 4)
		if (out.data[i] != 255)
		{
			out.alpha = true;
			return;
		}
}

// ---- DDS

const u32 kDdsdMipCount = 0x20000;
const u32 kDdpfAlphaPixels = 0x1, kDdpfFourCC = 0x4, kDdpfRgb = 0x40, kDdpfLuminance = 0x20000;

// One channel out of a packed texel by its mask, scaled to 0..255
u8 channel(u32 texel, u32 mask)
{
	if (!mask)
		return 0;
	int shift = 0;
	while (!((mask >> shift) & 1))
		shift++;
	u32 bits = 0;
	while (shift + bits < 32 && ((mask >> (shift + bits)) & 1))
		bits++;
	u32 v = (texel & mask) >> shift, max = bits >= 32 ? 0xFFFFFFFFu : (1u << bits) - 1;
	return (u8)(max ? v * 255 / max : 0);
}

// DXT1: the block uses its transparent colour (colour 0 not above colour 1, and an index of 3 somewhere)
bool dxt1HasAlpha(const u8* blocks, size_t count)
{
	for (size_t b = 0; b < count; b++)
	{
		const u8* p = blocks + b * 8;
		if (le16(p) > le16(p + 2))
			continue;
		u32 idx = le32(p + 4);
		for (int i = 0; i < 16; i++)
			if (((idx >> (i * 2)) & 3) == 3)
				return true;
	}
	return false;
}

bool decodeDds(const u8* d, size_t size, Image& out, std::string* error)
{
	if (size < 128 || le32(d + 4) != 124)
		return fail(error, "DDS: a broken header");
	u32 flags = le32(d + 8), h = le32(d + 12), w = le32(d + 16), mips = le32(d + 28);
	u32 pfFlags = le32(d + 80), fourCC = le32(d + 84), bits = le32(d + 88);
	u32 rMask = le32(d + 92), gMask = le32(d + 96), bMask = le32(d + 100), aMask = le32(d + 104);
	if (w == 0 || h == 0 || w > 8192 || h > 8192)
		return fail(error, "DDS: a size out of range");
	u32 levels = (flags & kDdsdMipCount) && mips > 0 ? mips : 1;
	const u8* src = d + 128;
	size_t avail = size - 128;
	if (pfFlags & kDdpfFourCC)
	{
		ImageFormat f;
		if (fourCC == 0x31545844u)            // "DXT1"
			f = IMAGE_DXT1;
		else if (fourCC == 0x33545844u)       // "DXT3"
			f = IMAGE_DXT3;
		else if (fourCC == 0x35545844u)       // "DXT5"
			f = IMAGE_DXT5;
		else
			return fail(error, "DDS: a compression other than DXT1 / 3 / 5");
		out.format = f;
		out.width = w;
		out.height = h;
		out.levelOffset.clear();
		out.levelSize.clear();
		u32 total = 0, kept = 0;
		for (u32 l = 0; l < levels && l < 16; l++)
		{
			u32 n = imageLevelBytes(f, imageLevelDim(w, l), imageLevelDim(h, l));
			if (total + n > avail)
				break;                        // (a file cut short keeps the levels it has)
			out.levelOffset.push_back(total);
			out.levelSize.push_back(n);
			total += n;
			kept++;
		}
		if (!kept)
			return fail(error, "DDS: cut short");
		out.levels = kept;
		out.data.assign(src, src + total);
		out.alpha = f != IMAGE_DXT1 || dxt1HasAlpha(out.data.data(), out.levelSize[0] / 8);
		return true;
	}
	// Uncompressed: each texel's channels by the masks, the first level only (the renderer makes no mips of these)
	if (!(pfFlags & (kDdpfRgb | kDdpfLuminance)) || (bits != 8 && bits != 16 && bits != 24 && bits != 32))
		return fail(error, "DDS: a pixel format it doesn't read");
	u32 bpp = bits / 8;
	if ((size_t)w * h * bpp > avail)
		return fail(error, "DDS: cut short");
	setRgba(out, w, h);
	bool lum = pfFlags & kDdpfLuminance;
	bool hasAlpha = (pfFlags & kDdpfAlphaPixels) && aMask;
	for (u32 i = 0; i < w * h; i++)
	{
		const u8* p = src + i * bpp;
		u32 t = bpp == 1 ? p[0] : bpp == 2 ? le16(p) : bpp == 3 ? (p[0] | (p[1] << 8) | (p[2] << 16)) : le32(p);
		u8* o = &out.data[i * 4];
		if (lum)
			o[0] = o[1] = o[2] = channel(t, rMask);
		else
		{
			o[0] = channel(t, rMask);
			o[1] = channel(t, gMask);
			o[2] = channel(t, bMask);
		}
		o[3] = hasAlpha ? channel(t, aMask) : 255;
	}
	noteAlpha(out);
	return true;
}

// ---- TGA (types 1 / 9 colour-mapped, 2 / 10 true colour, 3 / 11 grey; 8 to 32 bits)

void tgaTexel(const u8* p, u32 bpp, bool alphaBits, u8* o)
{
	switch (bpp)
	{
	case 1:
		o[0] = o[1] = o[2] = p[0];
		o[3] = 255;
		break;
	case 2:
	{
		u16 v = le16(p);
		o[0] = (u8)(((v >> 10) & 31) * 255 / 31);
		o[1] = (u8)(((v >> 5) & 31) * 255 / 31);
		o[2] = (u8)((v & 31) * 255 / 31);
		o[3] = alphaBits ? ((v & 0x8000) ? 255 : 0) : 255;
		break;
	}
	default:
		o[0] = p[2];
		o[1] = p[1];
		o[2] = p[0];
		o[3] = bpp == 4 && alphaBits ? p[3] : 255;
	}
}

bool decodeTga(const u8* d, size_t size, Image& out, std::string* error)
{
	if (size < 18)
		return fail(error, "TGA: cut short");
	u32 idLen = d[0], cmapType = d[1], type = d[2];
	u32 cmapFirst = le16(d + 3), cmapLen = le16(d + 5), cmapBits = d[7];
	u32 w = le16(d + 12), h = le16(d + 14), bits = d[16], desc = d[17];
	bool rle = type >= 9;
	u32 base = rle ? type - 8 : type;
	if ((base != 1 && base != 2 && base != 3) || w == 0 || h == 0)
		return fail(error, "TGA: an image type it doesn't read");
	if (bits != 8 && bits != 15 && bits != 16 && bits != 24 && bits != 32)
		return fail(error, "TGA: a bit depth it doesn't read");
	u32 bpp = (bits + 7) / 8;
	bool alphaBits = (desc & 15) != 0;
	size_t at = 18 + idLen;
	// The colour map, as RGBA
	std::vector<u8> cmap;
	if (cmapType == 1)
	{
		u32 cbpp = (cmapBits + 7) / 8;
		if (at + (size_t)cmapLen * cbpp > size)
			return fail(error, "TGA: cut short");
		cmap.resize((size_t)(cmapFirst + cmapLen) * 4, 255);
		for (u32 i = 0; i < cmapLen; i++)
			tgaTexel(d + at + i * cbpp, cbpp, cmapBits == 32 || cmapBits == 16, &cmap[(cmapFirst + i) * 4]);
		at += (size_t)cmapLen * cbpp;
	}
	if (base == 1 && (cmap.empty() || bpp != 1))
		return fail(error, "TGA: a colour map it doesn't read");
	setRgba(out, w, h);
	auto put = [&](u32 i, const u8* p) {
		u8* o = &out.data[(size_t)i * 4];
		if (base == 1)
		{
			u32 k = p[0] * 4u;
			if (k + 4 <= cmap.size())
				memcpy(o, &cmap[k], 4);
		}
		else
			tgaTexel(p, bpp, alphaBits, o);
	};
	u32 n = w * h;
	if (!rle)
	{
		if (at + (size_t)n * bpp > size)
			return fail(error, "TGA: cut short");
		for (u32 i = 0; i < n; i++)
			put(i, d + at + (size_t)i * bpp);
	}
	else
	{
		u32 i = 0;
		while (i < n)
		{
			if (at >= size)
				return fail(error, "TGA: cut short");
			u32 packet = d[at++], count = (packet & 0x7F) + 1;
			if (packet & 0x80)
			{
				if (at + bpp > size)
					return fail(error, "TGA: cut short");
				for (u32 k = 0; k < count && i < n; k++)
					put(i++, d + at);
				at += bpp;
			}
			else
			{
				if (at + (size_t)count * bpp > size)
					return fail(error, "TGA: cut short");
				for (u32 k = 0; k < count && i < n; k++)
					put(i++, d + at + (size_t)k * bpp);
				at += (size_t)count * bpp;
			}
		}
	}
	// (rows run bottom up unless the descriptor's bit 5 says top down)
	if (!(desc & 0x20))
		for (u32 y = 0; y < h / 2; y++)
			std::swap_ranges(out.data.begin() + (size_t)y * w * 4, out.data.begin() + (size_t)(y + 1) * w * 4,
				out.data.begin() + (size_t)(h - 1 - y) * w * 4);
	noteAlpha(out);
	return true;
}

// ---- BMP (uncompressed: 1 / 4 / 8-bit with a palette, 24 and 32-bit)

bool decodeBmp(const u8* d, size_t size, Image& out, std::string* error)
{
	if (size < 54 || d[0] != 'B' || d[1] != 'M')
		return fail(error, "BMP: a broken header");
	u32 dataAt = le32(d + 10), infoSize = le32(d + 14);
	int w = (int)le32(d + 18), hSigned = (int)le32(d + 22);
	u32 bits = le16(d + 28), compression = le32(d + 30), colours = le32(d + 46);
	bool topDown = hSigned < 0;
	u32 h = (u32)(topDown ? -hSigned : hSigned);
	if (w <= 0 || h == 0 || (compression != 0 && !(compression == 3 && bits == 32)))
		return fail(error, "BMP: a compressed or broken image");
	if (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32)
		return fail(error, "BMP: a bit depth it doesn't read");
	std::vector<u8> palette;
	if (bits <= 8)
	{
		u32 count = colours ? colours : 1u << bits;
		size_t at = 14 + infoSize;
		if (at + (size_t)count * 4 > size)
			return fail(error, "BMP: cut short");
		palette.assign(d + at, d + at + count * 4);
	}
	u32 stride = ((u32)w * bits + 31) / 32 * 4;
	if (dataAt + (size_t)stride * h > size)
		return fail(error, "BMP: cut short");
	setRgba(out, (u32)w, h);
	for (u32 y = 0; y < h; y++)
	{
		const u8* row = d + dataAt + (size_t)stride * (topDown ? y : h - 1 - y);
		u8* o = &out.data[(size_t)y * w * 4];
		for (int x = 0; x < w; x++, o += 4)
		{
			if (bits <= 8)
			{
				u32 per = 8 / bits, shift = (per - 1 - x % per) * bits;
				u32 k = (row[x / per] >> shift) & ((1u << bits) - 1);
				if (k * 4 + 3 < palette.size())
				{
					o[0] = palette[k * 4 + 2];
					o[1] = palette[k * 4 + 1];
					o[2] = palette[k * 4];
				}
				o[3] = 255;
			}
			else
			{
				const u8* p = row + x * (bits / 8);
				o[0] = p[2];
				o[1] = p[1];
				o[2] = p[0];
				o[3] = 255;                   // (BMP's fourth byte is padding in the files that have one)
			}
		}
	}
	out.alpha = false;
	return true;
}

// ---- DXT to RGBA

void rgb565(u16 c, u8* o)
{
	o[0] = (u8)(((c >> 11) & 31) * 255 / 31);
	o[1] = (u8)(((c >> 5) & 63) * 255 / 63);
	o[2] = (u8)((c & 31) * 255 / 31);
}

// A block's colour part (8 bytes): four colours, the fourth transparent when DXT1 uses its one-bit alpha
void colourBlock(const u8* b, bool dxt1, u8 out[16][4])
{
	u16 c0 = le16(b), c1 = le16(b + 2);
	u8 pal[4][4];
	rgb565(c0, pal[0]);
	rgb565(c1, pal[1]);
	pal[0][3] = pal[1][3] = pal[2][3] = pal[3][3] = 255;
	if (c0 > c1 || !dxt1)
		for (int k = 0; k < 3; k++)
		{
			pal[2][k] = (u8)((2 * pal[0][k] + pal[1][k]) / 3);
			pal[3][k] = (u8)((pal[0][k] + 2 * pal[1][k]) / 3);
		}
	else
	{
		for (int k = 0; k < 3; k++)
		{
			pal[2][k] = (u8)((pal[0][k] + pal[1][k]) / 2);
			pal[3][k] = 0;
		}
		pal[3][3] = 0;
	}
	u32 idx = le32(b + 4);
	for (int i = 0; i < 16; i++)
		memcpy(out[i], pal[(idx >> (i * 2)) & 3], 4);
}

void decodeBlock(ImageFormat f, const u8* b, u8 out[16][4])
{
	if (f == IMAGE_DXT1)
	{
		colourBlock(b, true, out);
		return;
	}
	colourBlock(b + 8, false, out);
	if (f == IMAGE_DXT3)
	{
		for (int i = 0; i < 16; i++)
		{
			u8 a = (b[i / 2] >> ((i & 1) * 4)) & 15;
			out[i][3] = (u8)(a * 17);
		}
		return;
	}
	// DXT5: two alpha ends, eight steps between them (or six and the two extremes), 3-bit indices
	u8 a0 = b[0], a1 = b[1], pal[8];
	pal[0] = a0;
	pal[1] = a1;
	if (a0 > a1)
		for (int k = 1; k < 7; k++)
			pal[k + 1] = (u8)(((7 - k) * a0 + k * a1) / 7);
	else
	{
		for (int k = 1; k < 5; k++)
			pal[k + 1] = (u8)(((5 - k) * a0 + k * a1) / 5);
		pal[6] = 0;
		pal[7] = 255;
	}
	u64 bitsA = 0;
	for (int k = 0; k < 6; k++)
		bitsA |= (u64)b[2 + k] << (8 * k);
	for (int i = 0; i < 16; i++)
		out[i][3] = pal[(bitsA >> (3 * i)) & 7];
}
}

bool imageCompressed(ImageFormat f)
{
	return f != IMAGE_RGBA8;
}

u32 imageUnitBytes(ImageFormat f)
{
	return f == IMAGE_DXT1 ? 8 : f == IMAGE_RGBA8 ? 4 : 16;
}

u32 imageLevelBytes(ImageFormat f, u32 width, u32 height)
{
	if (f == IMAGE_RGBA8)
		return width * height * 4;
	return ((width + 3) / 4) * ((height + 3) / 4) * imageUnitBytes(f);
}

bool imageDecode(const u8* data, size_t size, const std::string& name, Image& out, std::string* error)
{
	out = Image();
	if (size >= 4 && memcmp(data, "DDS ", 4) == 0)
		return decodeDds(data, size, out, error);
	std::string ext = lowerExt(name);
	if (ext == ".tga")
		return decodeTga(data, size, out, error);
	if ((size >= 2 && data[0] == 'B' && data[1] == 'M') || ext == ".bmp")
		return decodeBmp(data, size, out, error);
	return fail(error, "not a DDS, TGA or BMP");
}

bool imageToRgba(Image& img)
{
	if (!imageCompressed(img.format))
		return true;
	Image out;
	out.format = IMAGE_RGBA8;
	out.width = img.width;
	out.height = img.height;
	out.levels = img.levels;
	u32 total = 0;
	for (u32 l = 0; l < img.levels; l++)
	{
		out.levelOffset.push_back(total);
		u32 n = imageLevelBytes(IMAGE_RGBA8, imageLevelDim(img.width, l), imageLevelDim(img.height, l));
		out.levelSize.push_back(n);
		total += n;
	}
	out.data.assign(total, 0);
	u8 block[16][4];
	for (u32 l = 0; l < img.levels; l++)
	{
		u32 w = imageLevelDim(img.width, l), h = imageLevelDim(img.height, l), bw = (w + 3) / 4, bh = (h + 3) / 4;
		const u8* src = img.data.data() + img.levelOffset[l];
		u8* dst = out.data.data() + out.levelOffset[l];
		for (u32 by = 0; by < bh; by++)
			for (u32 bx = 0; bx < bw; bx++)
			{
				decodeBlock(img.format, src + (by * bw + bx) * imageUnitBytes(img.format), block);
				for (u32 py = 0; py < 4; py++)
					for (u32 px = 0; px < 4; px++)
					{
						u32 x = bx * 4 + px, y = by * 4 + py;
						if (x < w && y < h)
							memcpy(dst + ((size_t)y * w + x) * 4, block[py * 4 + px], 4);
					}
			}
	}
	out.alpha = img.alpha;
	img = std::move(out);
	return true;
}

void imageKeepLevels(Image& img, u32 n)
{
	if (n == 0 || n >= img.levels)
		return;
	img.levels = n;
	img.levelOffset.resize(n);
	img.levelSize.resize(n);
	img.data.resize(img.levelOffset[n - 1] + img.levelSize[n - 1]);
}
