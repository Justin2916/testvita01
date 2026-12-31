// tools/test/notestamp_check.py's run: the note's words on its picture and in its file (components/debug/notestamp.cpp)
#include "components/debug/notestamp.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static void put32(unsigned char* p, unsigned v) { p[0] = v, p[1] = v >> 8, p[2] = v >> 16, p[3] = v >> 24; }

// A 480 x 272 picture as Gxm::saveLastFrameHalf writes it, all one grey
static void makeBmp(const char* path)
{
	const int w = 480, h = 272, row = w * 3;
	std::vector<unsigned char> out(54 + row * h, 100);
	memset(out.data(), 0, 54);
	out[0] = 'B', out[1] = 'M';
	put32(&out[2], out.size()), put32(&out[10], 54), put32(&out[14], 40), put32(&out[18], w), put32(&out[22], h);
	out[26] = 1, out[28] = 24;
	put32(&out[34], row * h);
	FILE* f = fopen(path, "wb");
	fwrite(out.data(), 1, out.size(), f);
	fclose(f);
}

static std::vector<unsigned char> slurp(const char* path)
{
	std::vector<unsigned char> d;
	FILE* f = fopen(path, "rb");
	if (!f)
		return d;
	int c;
	while ((c = fgetc(f)) != EOF)
		d.push_back((unsigned char)c);
	fclose(f);
	return d;
}

// The picture's rows from the top: how many pixels are white, dark (the band) and the grey as it was
static void rows(const char* path, const char* tag)
{
	std::vector<unsigned char> d = slurp(path);
	const int w = 480, h = 272, row = w * 3;
	int textRows = 0, bandRows = 0, untouched = 0, white = 0;
	for (int y = 0; y < h; y++)
	{
		const unsigned char* r = &d[54 + (h - 1 - y) * row];
		int wh = 0, dark = 0, grey = 0;
		for (int x = 0; x < w; x++)
			wh += r[x * 3] == 255, dark += r[x * 3] == 25, grey += r[x * 3] == 100;
		white += wh;
		textRows += wh > 0;
		bandRows += wh + dark == w;
		untouched += grey == w;
	}
	printf("%s size %d text-rows %d band-rows %d untouched-rows %d white %d\n", tag, (int)d.size(), textRows, bandRows, untouched, white);
}

int main(int argc, char** argv)
{
	if (argc == 4 && !strcmp(argv[1], "stamp"))         // (to look at one: notestamp.exe stamp picture.bmp "words")
		return noteStampPicture(argv[2], argv[3]) ? 0 : 1;
	const std::string dir = argc > 1 ? argv[1] : ".";
	const std::string a = dir + "/short.bmp", b = dir + "/long.bmp", c = dir + "/odd.bmp", t = dir + "/note.txt", e = dir + "/empty.txt";
	makeBmp(a.c_str()), makeBmp(b.c_str()), makeBmp(c.c_str());
	printf("short-ok %d\n", noteStampPicture(a.c_str(), "cave ceilings are better"));
	rows(a.c_str(), "short");
	std::string lng;
	for (int i = 0; i < 40; i++)
		lng += "water glitching ";
	printf("long-ok %d\n", noteStampPicture(b.c_str(), lng.c_str()));
	rows(b.c_str(), "long");
	printf("odd-ok %d\n", noteStampPicture(c.c_str(), "caf\xc3\xa9 \x01 tab\there"));
	rows(c.c_str(), "odd");
	printf("not-a-picture %d\n", noteStampPicture(t.c_str(), "x"));
	FILE* f = fopen(t.c_str(), "w");
	fputs("Note this moment: build 42\npicture: x.bmp\nwhere: Seyda Neen\n", f);
	fclose(f);
	noteFileSaid(t.c_str(), "the same spot\nwith the camera moved");
	std::vector<unsigned char> n = slurp(t.c_str());
	printf("file:%s<end>\n", std::string(n.begin(), n.end()).c_str());
	f = fopen(e.c_str(), "w");
	fputs("Note this moment: build 42\nwhere: x\n", f);
	fclose(f);
	noteFileSaid(e.c_str(), "");
	n = slurp(e.c_str());
	printf("empty:%s<end>\n", std::string(n.begin(), n.end()).c_str());
	return 0;
}
