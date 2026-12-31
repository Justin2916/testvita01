#include "components/debug/notestamp.hpp"
#include "extern/debugfont/debugfont.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static bool readAll(const char* path, std::vector<unsigned char>& out)
{
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	unsigned char buf[16384];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		out.insert(out.end(), buf, buf + n);
	fclose(f);
	return true;
}

static bool writeAll(const char* path, const void* data, size_t size)
{
	FILE* f = fopen(path, "wb");
	if (!f)
		return false;
	const bool ok = fwrite(data, 1, size, f) == size;
	return fclose(f) == 0 && ok;
}

static unsigned rd32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

// The text in lines of at most `cols` characters, broken at spaces where it can be (a word longer than a line is cut)
static std::vector<std::string> wrap(const std::string& text, size_t cols)
{
	std::vector<std::string> lines;
	size_t at = 0;
	while (at < text.size())
	{
		while (at < text.size() && text[at] == ' ')
			at++;
		if (at >= text.size())
			break;
		size_t end = at + cols;
		if (end >= text.size())
			end = text.size();
		else
		{
			size_t space = text.rfind(' ', end);
			if (space != std::string::npos && space > at)
				end = space;
		}
		lines.push_back(text.substr(at, end - at));
		at = end;
	}
	return lines;
}

bool noteStampPicture(const char* bmpPath, const char* text)
{
	if (!text || !text[0])
		return false;
	std::vector<unsigned char> f;
	if (!readAll(bmpPath, f) || f.size() < 54 || f[0] != 'B' || f[1] != 'M')
		return false;
	const unsigned off = rd32(&f[10]), w = rd32(&f[18]);
	const int hs = (int)rd32(&f[22]);
	const unsigned bpp = f[28] | (f[29] << 8);
	if (bpp != 24 || w < 64 || hs == 0 || w > 4096)
		return false;
	const bool bottomUp = hs > 0;
	const unsigned h = (unsigned)(hs > 0 ? hs : -hs);
	const size_t row = ((size_t)w * 3 + 3) & ~(size_t)3;
	if (h > 4096 || off + row * h > f.size())
		return false;
	auto px = [&](unsigned x, unsigned y) { return &f[off + (bottomUp ? h - 1 - y : y) * row + x * 3]; };
	// (printable ASCII only: the font has nothing else)
	std::string s = std::string("You said: ") + text;
	for (char& c : s)
		if ((unsigned char)c < kDebugFontFirst || (unsigned char)c > kDebugFontLast)
			c = '?';
	const unsigned margin = 4, lineH = 10;
	std::vector<std::string> lines = wrap(s, (w - 2 * margin) / 8);
	const unsigned maxLines = (h / 3) / lineH;          // (a third of the picture at most: the moment stays seen)
	if (lines.size() > maxLines)
	{
		lines.resize(maxLines);
		std::string& last = lines.back();
		last = last.substr(0, last.size() > 3 ? last.size() - 3 : 0) + "...";
	}
	const unsigned band = margin + (unsigned)lines.size() * lineH + 2;
	for (unsigned y = 0; y < band && y < h; y++)
		for (unsigned x = 0; x < w; x++)
		{
			unsigned char* p = px(x, y);
			p[0] = (unsigned char)(p[0] / 4), p[1] = (unsigned char)(p[1] / 4), p[2] = (unsigned char)(p[2] / 4);
		}
	for (size_t k = 0; k < lines.size(); k++)
	{
		const unsigned y0 = margin + (unsigned)k * lineH;
		for (size_t i = 0; i < lines[k].size(); i++)
		{
			const unsigned char* g = kDebugFont[(unsigned char)lines[k][i] - kDebugFontFirst];
			const unsigned x0 = margin + (unsigned)i * 8;
			for (unsigned r = 0; r < 8; r++)
				for (unsigned c = 0; c < 8; c++)
					if (g[r] & (0x80 >> c) && x0 + c < w && y0 + r < h)
					{
						unsigned char* p = px(x0 + c, y0 + r);
						p[0] = p[1] = p[2] = 255;
					}
		}
	}
	return writeAll(bmpPath, f.data(), f.size());
}

bool noteFileSaid(const char* txtPath, const char* text)
{
	std::vector<unsigned char> f;
	if (!readAll(txtPath, f))
		return false;
	std::string s(f.begin(), f.end());
	std::string said = std::string("you said: ") + (text && text[0] ? text : "(nothing typed)") + "\n";
	for (size_t i = 0; i + 1 < said.size(); i++)
		if (said[i] == '\n' || said[i] == '\r')
			said[i] = ' ';
	const size_t nl = s.find('\n');
	s.insert(nl == std::string::npos ? s.size() : nl + 1, said);
	return writeAll(txtPath, s.data(), s.size());
}
