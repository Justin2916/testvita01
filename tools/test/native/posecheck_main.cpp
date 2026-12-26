// offscreenposes (#35) against posing as before, on the game's own animation code (source/mwrender/animation.cpp, linked
// from the PC build's objects by tools/test/posecheck.py): made-up skeletons and actors, a long run of random events (a
// script's PlayGroup / LoopGroup with and without a group waiting, walking at changing speeds, a blow while walking, a
// torch held out and put away, deaths, idles, the head turning) and frame times.
//   posecheck full: every posing makes the clock and the bones (actorAnimate, as before #35)
//   posecheck lazy: every posing moves the clock on, and the bones only now and then (as offscreenposes leaves an actor
//                   out of view); whatever reads the bones calls actorBonesCatchUp first
// Each prints every actor's clock after every posing and its bones wherever they are read; posecheck.py requires the
// two to print the same, bit for bit
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "mwrender/animation.hpp"

// (the game's platform hooks, platform/platform.hpp: nothing here calls them)
void platformRunOver() {}
bool platformFailFast() { return false; }

static void groupAt(Skeleton& sk, const char* name, float start, float loopStart, float loopStop, float stop)
{
	AnimGroup g = {};
	strncpy(g.name, name, sizeof(g.name));
	g.start = start, g.loopStart = loopStart, g.loopStop = loopStop, g.stop = stop;
	sk.groups.push_back(g);
	sk.groupSpeed.push_back(strncmp(name, "Walk", 4) == 0 || strncmp(name, "Run", 3) == 0 ? 120.0f : 0.0f);
}

static Skeleton makeSkeleton(std::mt19937& rng, int nBones)
{
	std::uniform_real_distribution<float> u(-1.0f, 1.0f);
	Skeleton sk;
	const char* const named[] = { "Bip01", "Bip01 Pelvis", "Bip01 Spine", "Bip01 Spine1", "Bip01 Neck", "Bip01 Head",
		"Bip01 L Clavicle", "Bip01 L UpperArm", "Bip01 L Forearm", "Bip01 L Hand", "Bip01 R Clavicle", "Bip01 R UpperArm",
		"Bip01 L Thigh", "Bip01 R Thigh" };
	const int parents[] = { -1, 0, 1, 2, 3, 4, 3, 6, 7, 8, 3, 10, 1, 1 };
	for (int i = 0; i < nBones; i++)
	{
		SkelBone b = {};
		if (i < 14)
		{
			strncpy(b.name, named[i], sizeof(b.name) - 1);
			b.parent = parents[i];
		}
		else
		{
			snprintf(b.name, sizeof(b.name), "Bone %d", i);
			b.parent = (int)(rng() % i);
		}
		float q[4] = { u(rng), u(rng), u(rng), u(rng) }, n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
		for (float& x : q)
			x /= n;
		float w = q[0], x = q[1], y = q[2], z = q[3];
		const float r[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y), 2 * (x * y + w * z),
			1 - 2 * (x * x + z * z), 2 * (y * z - w * x), 2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y) };
		for (int row = 0; row < 3; row++)
		{
			for (int col = 0; col < 3; col++)
				b.rest[row * 4 + col] = r[row * 3 + col];
			b.rest[row * 4 + 3] = u(rng) * 20.0f;
		}
		sk.bones.push_back(b);
	}
	sk.accumBone = 0;
	sk.headBone = 5;
	// tracks on most bones: rotations, some translations and scales, keys over 0..20 s
	sk.trackOfBone.assign(nBones, -1);
	for (int i = 0; i < nBones; i++)
	{
		if (rng() % 5 == 0)
			continue;
		Track t;
		t.bone = i;
		float at = 0.0f;
		while (at < 20.0f)
		{
			float q[4] = { u(rng), u(rng), u(rng), u(rng) }, n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
			t.rot.push_back({ at, (s16)(q[0] / n * 32767), (s16)(q[1] / n * 32767), (s16)(q[2] / n * 32767), (s16)(q[3] / n * 32767) });
			if (i % 3 == 0)
				t.trans.push_back({ at, u(rng) * 30.0f, u(rng) * 30.0f, u(rng) * 30.0f });
			if (i % 7 == 0)
				t.scale.push_back({ at, 1.0f + u(rng) * 0.2f });
			at += 0.05f + (rng() % 100) / 400.0f;
		}
		sk.trackOfBone[i] = (int)sk.tracks.size();
		sk.tracks.push_back(t);
	}
	groupAt(sk, "Idle", 0.0f, 0.0f, 2.0f, 2.0f);
	groupAt(sk, "Idle2", 2.0f, 2.0f, 3.5f, 3.5f);
	groupAt(sk, "Idle3", 3.5f, 3.5f, 4.2f, 4.2f);
	sk.numIdle = 3;
	groupAt(sk, "WalkForward", 4.2f, 4.4f, 5.4f, 5.5f);
	groupAt(sk, "RunForward", 5.5f, 5.5f, 6.1f, 6.1f);
	groupAt(sk, "Torch", 6.1f, 6.1f, 7.0f, 7.0f);
	groupAt(sk, "WeaponOneHand", 7.0f, 7.5f, 7.5f, 8.4f);     // (equal loop keys: a held frame)
	groupAt(sk, "Death1", 8.4f, 8.4f, 9.9f, 9.9f);
	groupAt(sk, "Hit1", 9.9f, 9.9f, 10.4f, 10.4f);
	groupAt(sk, "Bow", 10.4f, 10.6f, 12.0f, 12.3f);
	groupAt(sk, "Dance", 12.3f, 12.8f, 15.0f, 16.0f);
	return sk;
}

static unsigned long long hashBytes(const void* p, size_t n, unsigned long long h = 1469598103934665603ull)
{
	const unsigned char* c = (const unsigned char*)p;
	for (size_t i = 0; i < n; i++)
		h = (h ^ c[i]) * 1099511628211ull;
	return h;
}

static void printClock(int step, int k, const Actor& a)
{
	unsigned long long h = 0;
	h = hashBytes(&a.group, sizeof(a.group), h ? h : 1469598103934665603ull);
	h = hashBytes(&a.time, sizeof(a.time), h);
	h = hashBytes(&a.mode, sizeof(a.mode), h);
	h = hashBytes(&a.loopsLeft, sizeof(a.loopsLeft), h);
	h = hashBytes(&a.rate, sizeof(a.rate), h);
	h = hashBytes(&a.moveSpeed, sizeof(a.moveSpeed), h);
	h = hashBytes(a.lastXY, sizeof(a.lastXY), h);
	h = hashBytes(&a.blinkTimer, sizeof(a.blinkTimer), h);
	h = hashBytes(&a.blinkTime, sizeof(a.blinkTime), h);
	h = hashBytes(&a.torchTime, sizeof(a.torchTime), h);
	h = hashBytes(&a.legTime, sizeof(a.legTime), h);
	h = hashBytes(&a.legFrames, sizeof(a.legFrames), h);
	h = hashBytes(&a.queued, sizeof(a.queued), h);
	h = hashBytes(&a.scripted, sizeof(a.scripted), h);
	printf("%d %d clock %d %.6f %d %016llx\n", step, k, a.group, a.time, (int)a.mode, h);
}

int main(int argc, char** argv)
{
	const bool lazy = argc > 1 && strcmp(argv[1], "lazy") == 0;
	// (#36) a posing rate, a second (each People's movement setting poses at 60, 30, 15 or 10, by how near and how much in
	// view: platform/console.cpp's kPose): the time between posings that rate's, give or take a frame's unevenness. 0,
	// none given: 16 to 120 ms, every rate at once
	const float rate = argc > 2 ? (float)atof(argv[2]) : 0.0f;
	std::mt19937 rng(35);              // (the events: the same in both)
	std::mt19937 when(3535);           // (lazy: which posings make the bones too, and which steps read them)
	ActorSet set;
	set.skeletons.push_back(makeSkeleton(rng, 14));
	set.skeletons.push_back(makeSkeleton(rng, 60));
	set.skeletons.push_back(makeSkeleton(rng, 110));
	const int nActors = 24;
	for (int k = 0; k < nActors; k++)
	{
		Actor a{};
		a.ref = k;
		a.skeleton = k % 3;
		for (int r = 0; r < 12; r++)
			a.place[r] = r % 5 == 0 ? 1.0f : 0.0f;
		a.place[3] = (float)(k * 300);
		for (int i = 0; i < 8; i++)
			a.idle[i] = (u8)(rng() % 60);
		a.pose.assign(set.skeletons[a.skeleton].bones.size() * 12, 0.0f);
		set.actors.push_back(a);
	}
	const char* const groups[] = { "Idle", "WalkForward", "RunForward", "WeaponOneHand", "Death1", "Hit1", "Bow", "Dance",
		"Idle2", "Nothing" };
	const AnimMode modes[] = { ANIM_IDLE, ANIM_LOOP, ANIM_ONCE, ANIM_HOLD };
	unsigned reads = 0, behind = 0, caught = 0;
	for (int step = 0; step < 6000; step++)
	{
		// a frame: 16 ms to 120 ms, now and then a long one (a load, a save)
		float dt = rate > 0.0f ? (90 + rng() % 61) / (100.0f * rate) : (16 + rng() % 105) / 1000.0f;
		if (rng() % 500 == 0)
			dt = 0.7f;
		for (int k = 0; k < nActors; k++)
		{
			Actor& a = set.actors[k];
			const Skeleton& sk = set.skeletons[a.skeleton];
			// the game's doings, before the posing (the AI, scripts, the player)
			switch (rng() % 40)
			{
			case 0: actorPlay(set, a, groups[rng() % 10], modes[rng() % 4]); break;
			case 1: a.scripted = actorPlay(set, a, groups[rng() % 10], modes[rng() % 4]); if (a.scripted && rng() % 2) a.loopsLeft = (s8)(rng() % 4); break;
			case 2: if (a.scripted) { a.queued = (int)(rng() % sk.groups.size()); a.queuedMode = modes[rng() % 4]; a.queuedLoops = (s8)((int)(rng() % 4) - 1); } break;
			case 3: a.torchOut = !a.torchOut; break;
			case 4: a.legGroup = rng() % 2 ? 3 : -1; break;
			case 5: a.headYaw = (rng() % 100) / 100.0f - 0.5f; a.headPitch = (rng() % 100) / 200.0f - 0.25f; break;
			case 6: a.scripted = false; break;
			case 7: a.swimming = rng() % 4 == 0; break;
			default: break;
			}
			// walking on: the placement moves, at a speed that changes
			const float speed = (float)(rng() % 300);
			a.place[3] += speed * dt * 0.7f;
			a.place[7] += speed * dt * 0.7f;
			a.talkLevel = rng() % 10 == 0 ? 0.5f : 0.0f;
			// the posing
			if (!lazy)
				actorAnimate(set, a, dt);
			else
			{
				actorAdvance(set, a, dt);
				if (when() % 6 == 0)
				{
					actorPoseBones(set, a);
					a.bonesBehind = false;
				}
				else
				{
					a.bonesBehind = true;
					behind++;
				}
			}
			printClock(step, k, a);
			// a read of the bones (drawn, an effect on a bone, a test): a third of the steps, or one of the lazy draws
			const bool read = (step * 7 + k * 3) % 3 == 0;
			if (lazy)
				when();                        // (the same draws either way)
			if (read)
			{
				if (lazy && actorBonesCatchUp(set, a, (u32)step))
					caught++;
				reads++;
				printf("%d %d bones %016llx\n", step, k, hashBytes(a.pose.data(), a.pose.size() * sizeof(float)));
			}
		}
	}
	fprintf(stderr, "%s%s: %u reads of the bones, %u posings left the bones behind, %u brought up to the clock to be read\n",
		lazy ? "lazy" : "full", rate > 0.0f ? (" at " + std::to_string((int)rate) + " a second").c_str() : "", reads, behind, caught);
	return 0;
}
