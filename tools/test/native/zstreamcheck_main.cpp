// (#42) tools/test/zstreamcheck.py's run: the console's compressed-file stream (components/files/zfile.cpp, built here
// with ZFILE_STREAMS_TEST: the Vita's fopencookie stream, glibc has one too) read as the game reads its files, small
// fields, big blocks, skips forward, the place asked, against the file as it was before packing. argv: the packed
// file, the plain one, the reads ("r n", "c k" fseek forward from here, "s p" fseek to p, "t" ftell)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "components/files/zfile.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }
unsigned long zInflateCalls();

int main(int argc, char** argv)
{
	if (argc < 4)
		return 2;
	FILE* plain = fopen(argv[2], "rb");
	FILE* ops = fopen(argv[3], "r");
	if (!plain || !ops)
		return 2;
	std::vector<unsigned char> want;
	{
		unsigned char buf[65536];
		for (size_t n; (n = fread(buf, 1, sizeof(buf), plain)) > 0;)
			want.insert(want.end(), buf, buf + n);
		fclose(plain);
	}
	FILE* f = zopen(argv[1]);
	if (!f)
	{
		printf("FAIL zopen\n");
		return 1;
	}
	const unsigned long before = zInflateCalls();
	size_t at = 0, reads = 0, bad = 0, readBytes = 0;
	char op[8];
	long v;
	std::vector<unsigned char> got;
	while (fscanf(ops, "%7s %ld", op, &v) >= 1)
	{
		if (op[0] == 'r')
		{
			got.assign(v, 0);
			const size_t n = fread(got.data(), 1, v, f);
			const size_t expect = at + v <= want.size() ? v : want.size() - at;
			if (n != expect || memcmp(got.data(), want.data() + at, n) != 0)
			{
				if (bad < 5)
					printf("differs: read %ld at %zu got %zu\n", v, at, n);
				bad++;
			}
			at += n;
			reads++;
			readBytes += n;
		}
		else if (op[0] == 'c')
		{
			if (fseek(f, v, SEEK_CUR) == 0)
				at += v;
			else if (bad++ < 5)
				printf("differs: seek +%ld at %zu refused\n", v, at);
		}
		else if (op[0] == 's')
		{
			if (fseek(f, v, SEEK_SET) == 0)
				at = v;
			else if (bad++ < 5)
				printf("differs: seek to %ld at %zu refused\n", v, at);
		}
		else if (op[0] == 't')
		{
			const long t = ftell(f);
			if (t != (long)at && bad++ < 5)
				printf("differs: ftell %ld, at %zu\n", t, at);
		}
	}
	// at the end, a read gives nothing more
	unsigned char extra[16];
	const size_t tail = fread(extra, 1, sizeof(extra), f);
	if (at >= want.size() && tail != 0)
		bad++;
	zclose(f);
	printf("reads %zu bytes %zu differ %zu inflates %lu\n", reads, readBytes, bad, zInflateCalls() - before);
	return 0;
}
