// (#37) People in the water, on the game's own code: what a fight asks an actor to play (mwmechanics/combathelpers.hpp
// stanceGroup: the weapon's version of a movement when the skeleton has it, as mwmechanics/aicombat.cpp asks) and what
// mwrender/animation.cpp actorPlay then plays, swimming and not, for every weapon kind and every movement. Built by
// tools/test/swimcheck.py with the PC build's objects. #36 played the land run in deep water whenever a weapon was out.
// One line each: "<skeleton> <weapon> <swimming> <asked> -> <played>"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "mwbase/session.hpp"
#include "mwmechanics/combathelpers.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

static void group(Skeleton& sk, const char* name)
{
	AnimGroup g = {};
	strncpy(g.name, name, sizeof(g.name));
	g.start = (float)sk.groups.size(), g.loopStart = g.start + 0.1f, g.loopStop = g.start + 0.9f, g.stop = g.start + 1.0f;
	sk.groups.push_back(g);
	sk.groupSpeed.push_back(0.0f);
}

static Skeleton skeleton(bool weaponSwims)
{
	Skeleton sk;
	SkelBone b = {};
	strcpy(b.name, "Bip01");
	b.parent = -1;
	b.rest[0] = b.rest[5] = b.rest[10] = 1.0f;
	sk.bones.push_back(b);
	sk.trackOfBone.push_back(-1);
	// (as a person's: base_anim's groups, the land's weapon versions, the water's plain ones)
	for (const char* n : { "Idle", "Idle1h", "Idle2c", "Idle2w", "IdleHH", "IdleSwim" })
		group(sk, n);
	for (const char* m : { "WalkForward", "RunForward", "WalkBack", "RunBack", "WalkLeft", "RunLeft", "WalkRight", "RunRight" })
	{
		group(sk, m);
		for (const char* t : { "1h", "2c", "2w", "HH" })
			group(sk, (std::string(m) + t).c_str());
		group(sk, ("Swim" + std::string(m)).c_str());
		// (a skeleton with a weapon's swimming version too, where its name fits a group's 16 characters)
		if (weaponSwims && strlen(m) + 6 <= sizeof(AnimGroup::name))
			group(sk, ("Swim" + std::string(m) + "1h").c_str());
	}
	sk.numIdle = 1;
	return sk;
}

int main()
{
	ActorSet set;
	set.skeletons.push_back(skeleton(false));
	set.skeletons.push_back(skeleton(true));
	// none (fists), a short blade (1h), a two-handed sword (2c), a spear (2w): weapon subtypes as the game's
	Object kinds[4] = {};
	kinds[1].subtype = 0;                    // short blade
	kinds[2].subtype = 2;                    // long blade, two-handed
	kinds[3].subtype = 6;                    // spear
	const char* names[4] = { "fists", "1h", "2c", "2w" };
	for (int sk = 0; sk < 2; sk++)
		for (int k = 0; k < 4; k++)
			for (int swim = 0; swim < 2; swim++)
				for (const char* m : { "Idle", "WalkForward", "RunForward", "WalkBack", "RunBack", "WalkLeft", "RunLeft", "WalkRight",
					"RunRight" })
				{
					Actor a{};
					a.skeleton = sk;
					a.pose.assign(12, 0.0f);
					a.swimming = swim != 0;
					set.actors.assign(1, a);
					Actor& on = set.actors[0];
					const std::string asked = stanceGroup(set, on, m, k ? &kinds[k] : nullptr);
					const bool ok = actorPlay(set, on, asked.c_str(), strcmp(m, "Idle") == 0 ? ANIM_IDLE : ANIM_LOOP);
					printf("%d %s %d %s -> %.16s\n", sk, names[k], swim, asked.c_str(), ok ? set.skeletons[sk].groups[on.group].name : "(none)");
				}
	return 0;
}
