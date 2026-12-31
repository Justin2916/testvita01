// (#42) tools/test/skelcountcheck.py's run: skeletonsLoad (mwrender/animation.cpp) counts a folder's skel_<k>.skl by
// doubling then halving. argv: a folder, then the counts to make in it one after another; each printed with what
// skeletonsLoad made of it and its looks
#include <cstdio>
#include <cstdlib>
#include <string>

#include "mwrender/animation.hpp"
#include "components/debug/debuglog.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

int main(int argc, char** argv)
{
	if (argc < 3)
		return 2;
	logInit();                // (in NATIVE_SD's folder: the looks are in its log)
	const std::string dir = argv[1];
	int made = 0;
	for (int a = 2; a < argc; a++)
	{
		const int want = atoi(argv[a]);
		for (; made < want; made++)
		{
			FILE* f = fopen((dir + "/skel_" + std::to_string(made) + ".skl").c_str(), "wb");
			if (f)
				fclose(f);
		}
		g_sharedSkeletons.clear();
		skeletonsLoad((dir + "/skeletons.skl").c_str());
		printf("files %d counted %d\n", made, (int)g_sharedSkeletons.size());
	}
	return 0;
}
