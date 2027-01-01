// (#42) tools/test/skelreadcheck.py's run: a skeleton file (the converter's write_skeletons, packed by crew.compress)
// read by skeletonsLoadInto (mwrender/animation.cpp) through the Vita's packed-file stream (zfile.cpp built with
// ZFILE_STREAMS_TEST), every value printed for the check to compare with what was written
#include <cstdio>
#include <vector>

#include "mwrender/animation.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	std::vector<Skeleton> out;
	if (!skeletonsLoadInto(argv[1], out))
	{
		printf("not read\n");
		return 1;
	}
	for (const Skeleton& sk : out)
	{
		printf("skeleton %zu bones %zu tracks %zu groups %zu sounds\n", sk.bones.size(), sk.tracks.size(), sk.groups.size(),
			sk.sounds.size());
		for (const SkelBone& b : sk.bones)
			printf("b %s %d %.6g\n", b.name, b.parent, b.rest[11]);
		for (const Track& t : sk.tracks)
		{
			printf("t %d %zu %zu %zu\n", t.bone, t.rot.size(), t.trans.size(), t.scale.size());
			for (const RotKey& k : t.rot)
				printf("r %.6g %d %d %d %d\n", k.t, k.w, k.x, k.y, k.z);
			for (const VecKey& k : t.trans)
				printf("v %.6g %.6g %.6g %.6g\n", k.t, k.x, k.y, k.z);
			for (const ScaleKey& k : t.scale)
				printf("s %.6g %.6g\n", k.t, k.s);
		}
		for (const AnimGroup& g : sk.groups)
			printf("g %s %.6g %.6g\n", g.name, g.start, g.stop);
		for (const auto& k : sk.sounds)
			printf("k %.6g %s\n", k.time, k.id);
	}
	return 0;
}
