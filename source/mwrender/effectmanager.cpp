// Spell and creature visual effects, particle sprites, and drawing what is in flight
#include <algorithm>
#include "platform/gpumem.hpp"
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <unordered_set>
#include "components/debug/debuglog.hpp"
#include "mwbase/session.hpp"
#include <array>
#include <functional>
#include <sys/stat.h>
#include <tex3ds.h>
#include <citro2d.h>
#include <malloc.h>

// Spell visuals' pieces (meshes, flipbook sheets, baked frames) stay loaded once seen, for the next cast; only with
// linear memory running short are those no visual is playing let go (the next cast loads its own again: the log's
// "viewmodel: loaded" lines say what that costs). Freed in the update: the memory goes back once the GPU is done
// with the frame (linearRetire)
void Session::trimVfxPieces()
{
	if (gpuMemAvail() >= (g_profile.slowCpu ? (3u << 20) : (4u << 20)))
		return;
	std::unordered_set<std::string> fx, used;
	for (auto& kv : w.game.firstPerson.vfx)
		fx.insert(kv.second);
	for (auto& v : vfx)
		used.insert(v.piece);
	int kept = 0;
	std::vector<std::string> idle;
	for (auto& kv : vm.pieces)
		if (kv.second && fx.count(kv.first))
		{
			kept++;
			if (!used.count(kv.first))
				idle.push_back(kv.first);
		}
	int freed = 0;
	for (auto& n : idle)
	{
		fpFreePiece(w, vm.pieces[n]);
		vm.pieces.erase(n);
		kept--;
		freed++;
	}
	if (freed)
		logf("vfx: %d unused visual pieces let go (%d kept, linear free %u KB)", freed, kept, (unsigned)(gpuMemAvail() / 1024));
}

bool Session::spawnVfx(const std::string& staticId, const float pos[3], float life, int follow, float yaw, float scale, bool loop, int effect)
{
	auto it = w.game.firstPerson.vfx.find(lower(staticId));
	if (it == w.game.firstPerson.vfx.end())
		return false;
	// Many casters at once: only those near the player show, the nearest when there are too many
	auto dist2 = [&](const float* p) {
		float dx = p[0] - w.player.feet[0], dy = p[1] - w.player.feet[1], dz = p[2] - w.player.feet[2];
		return dx * dx + dy * dy + dz * dz;
	};
	float d2 = dist2(pos);
	if (d2 > kVfxRange * kVfxRange)
		return false;
	// (placed objects' own visuals don't count: they come and go with their objects)
	int spells = 0;
	for (auto& o : vfx)
		spells += !o.world;
	if (spells >= kMaxVfx)
	{
		int far = -1;
		for (size_t i = 0; i < vfx.size(); i++)
			if (!vfx[i].world && (far < 0 || dist2(vfx[i].pos) > dist2(vfx[far].pos)))
				far = (int)i;
		if (far < 0 || dist2(vfx[far].pos) <= d2)
			return false;
		vfx.erase(vfx.begin() + far);
	}
	// (a continuous one cast again takes the old one's place: one bubble, not two)
	if (loop)
		for (size_t i = 0; i < vfx.size();)
			if (vfx[i].loop && vfx[i].piece == it->second && vfx[i].follow == follow)
				vfx.erase(vfx.begin() + i);
			else
				i++;
	// a visual lasts as long as its longest controller runs, particle sprays' too (OpenMW drops a non-looping effect
	// when it has played: FindMaxControllerLengthVisitor), else as long as its own animation
	auto len = w.game.firstPerson.vfxLength.find(it->second);
	FpPiece* piece = vm.pieceSoon(w, it->second);
	float length = len != w.game.firstPerson.vfxLength.end() ? len->second : piece ? piece->length : 0.0f;
	Vfx v;
	v.piece = it->second;
	v.what = lower(staticId);
	memcpy(v.pos, pos, sizeof(v.pos));
	v.age = 0.0f;
	v.life = length > 0.0f && !loop ? length : life;
	v.lengthSoon = !piece && length <= 0.0f && !loop;      // (still being read: its own length once it is in, ageVfx)
	v.loop = loop;
	v.follow = follow;
	v.yaw = yaw;
	v.scale = scale;
	v.effect = effect;
	vfx.push_back(v);
	return true;
}

void Session::spellVfx(const SpellDef& sp, int kind, const float pos[3], int follow, float yaw, int range)
{
	static const char* kDefault[3] = { "vfx_defaultcast", "vfx_defaulthit", "vfx_defaultarea" };
	std::vector<std::pair<std::string, float>> shown;
	for (auto& e : sp.effects)
	{
		if (kind == 2 && (e.range != range || e.area <= 0))
			continue;
		auto me = w.game.magicEffects.find(e.effect);
		if (me == w.game.magicEffects.end())
			continue;
		const std::string& id = kind == 0 ? me->second.cvfx : kind == 1 ? me->second.hvfx : me->second.avfx;
		std::pair<std::string, float> one(id.empty() ? std::string(kDefault[kind]) : id, kind == 2 ? e.area * 2.0f : 1.0f);
		if (std::find(shown.begin(), shown.end(), one) != shown.end())
			continue;
		shown.push_back(one);
		// a continuous effect's hit repeats for as long as the effect lasts (OpenMW's ContinuousVfx: a shield's bubble)
		bool loop = kind == 1 && (me->second.flags & 0x20) && e.duration > 1;
		spawnVfx(one.first, pos, loop ? (float)e.duration : 1.2f, follow, yaw, one.second, loop, e.effect);
		if (kind == 1)
			return;                                    // one hit visual a spell (the first effect's)
	}
}

void Session::castVfx(const SpellDef& sp, int caster)
{
	const float* feet = caster < 0 ? w.player.feet : w.refs[caster].pos;
	float yaw = caster < 0 ? w.player.yaw : w.refs[caster].rot[2];
	spellVfx(sp, 0, feet, caster, yaw);
	// The glow on both hands as the cast starts: VFX_Hands on each hand bone, in the particle texture of the spell's
	// last effect (OpenMW's CharacterController); the player's on their first-person arms out of third person
	if (sp.effects.empty())
		return;
	for (const char* bone : { "Bip01 L Hand", "Bip01 R Hand" })
	{
		float at[3];
		if (vfxBonePos(caster, bone, at) && spawnVfx("vfx_hands", at, 1.2f, caster, yaw, 1.0f, false, sp.effects.back().effect))
			vfx.back().bone = bone;
	}
}

// Where a bone of a visual's actor is now: the player's body (third person) for -1, else the actor of that ref; false
// when it has no such bone or isn't posed
bool Session::vfxBonePos(int follow, const std::string& bone, float out[3])
{
	Actor* a = nullptr;
	ActorSet* set = nullptr;
	if (follow == -1 && !thirdPerson)
	{
		// the first-person arms: the bone from the eye, turned with the view as ViewModel::draw turns the rig
		float p[3];
		if (!armsEyeSet || !vm.boneFromEye(bone.c_str(), p))
			return false;
		float cy = cosf(-w.player.yaw), sy = sinf(-w.player.yaw), cp = cosf(w.player.pitch), sp = sinf(w.player.pitch);
		float y1 = cp * p[1] - sp * p[2], z1 = sp * p[1] + cp * p[2];
		out[0] = armsEye[0] + cy * p[0] - sy * y1;
		out[1] = armsEye[1] + sy * p[0] + cy * y1;
		out[2] = armsEye[2] + z1;
		return true;
	}
	if (follow == -1)
	{
		if (!body.ready || body.set.actors.empty())
			return false;
		set = &body.set;
		a = &body.set.actors[0];
	}
	else if (follow >= 0 && follow < (int)w.refs.size() && w.active(follow))
	{
		// (a despawned summon's slot has no cell: its place would be cells[-1])
		a = w.actorOf(follow);
		set = a ? w.actorsOf(follow) : nullptr;
	}
	if (!a || !set)
		return false;
	// (offscreenposes, #35: its bones brought up to its clock first, if the world's update left them)
	if (actorBonesCatchUp(*set, *a, w.frame))
		g_offscreenCounts.forEffects++;
	const Skeleton& sk = actorSkeleton(*set, a->skeleton);
	for (size_t b = 0; b < sk.bones.size(); b++)
		if (strcasecmp(sk.bones[b].name, bone.c_str()) == 0)
		{
			if ((b + 1) * 12 > a->pose.size())
				return false;
			// the bone's origin in the world: the actor's placement after its pose
			const float* P = a->place;
			const float* Q = &a->pose[b * 12];
			for (int i = 0; i < 3; i++)
				out[i] = P[i * 4] * Q[3] + P[i * 4 + 1] * Q[7] + P[i * 4 + 2] * Q[11] + P[i * 4 + 3];
			return true;
		}
	return false;
}

// A bolt flies as its first target effect's bolt model, VFX_DefaultBolt for an effect without one (OpenMW's
// ProjectileManager::launchMagicBolt); looked up once, when it leaves
std::string Session::boltPiece(const SpellDef& sp, int* effect)
{
	for (auto& e : sp.effects)
	{
		if (e.range != 2)
			continue;
		auto me = w.game.magicEffects.find(e.effect);
		std::string id = me == w.game.magicEffects.end() || me->second.bvfx.empty() ? std::string("vfx_defaultbolt") : me->second.bvfx;
		auto pc = w.game.firstPerson.vfx.find(id);
		if (pc != w.game.firstPerson.vfx.end())
		{
			if (effect)
				*effect = e.effect;
			return pc->second;
		}
	}
	return "";
}

// A spell visual's shape drawn in its magic effect's own particle texture when it takes one (OpenMW's
// overrideFirstRootTexture: the shapes sharing the model root's first texture), else its own
C3D_Tex* Session::fxTexture(const ActorMesh& m, C3D_Tex* own, int effect)
{
	if (!m.fx || effect < 0)
		return own;
	auto it = w.game.firstPerson.ptex.find(effect);
	C3D_Tex* t = it == w.game.firstPerson.ptex.end() ? nullptr : skyTex(it->second);
	return t ? t : own;
}

// A particle record's size at its age: grown in over the spray's grow time, shrunk over its fade (OpenMW's
// GrowFadeAffector)
static float spriteSize(const ActorMesh& m, float size, float age, float life)
{
	if (m.spriteGrow > 0.0f && age < m.spriteGrow)
		size *= age / m.spriteGrow;
	if (m.spriteFade > 0.0f && life - age < m.spriteFade)
		size *= (life - age) / m.spriteFade;
	return size;
}

// Its colour at that share of its life: the spray's colour keys, straight lines between (0xAABBGGRR)
static u32 spriteColour(const ActorMesh& m, float f)
{
	u32 c = m.spriteKeyC.empty() ? 0xFFFFFFFF : m.spriteKeyC[0];
	for (size_t k = 0; k + 1 < m.spriteKeyT.size(); k++)
		if (f >= m.spriteKeyT[k])
		{
			float t0 = m.spriteKeyT[k], t1 = m.spriteKeyT[k + 1];
			float w2 = t1 > t0 ? fminf(1.0f, (f - t0) / (t1 - t0)) : 1.0f;
			u32 c0 = m.spriteKeyC[k], c1 = m.spriteKeyC[k + 1];
			c = 0;
			for (int ch = 0; ch < 4; ch++)
			{
				float x0 = (c0 >> (8 * ch)) & 255, x1 = (c1 >> (8 * ch)) & 255;
				c |= (u32)(x0 + (x1 - x0) * w2) << (8 * ch);
			}
		}
	return c;
}

// A thinned visual's particles drawn a little bigger to fill in, only once it is far enough to be small on screen
// (from 600 units, fully by 1500) and at most 40 % bigger: up close thinning alone looks right, bigger ones looked
// blown up
static float vfxThinGrow(float share, float dist)
{
	if (share >= 1.0f)
		return 1.0f;
	float far = fminf(1.0f, fmaxf(0.0f, (dist - 600.0f) / 900.0f));
	return 1.0f + fminf(0.4f, 1.0f / sqrtf(share) - 1.0f) * far;
}

// Placed objects drawn as their visual (particles.py world_entry): a steaming pool or a lava river's steam
// over and over, Dagoth Ur's death sparkles from when they are enabled, an activator (the Akulakhan chamber, its
// bridge) held at rest until a script plays one of its groups. Kept while the object shows and is near
// An actor's ability with a continuous effect shows that effect's hit visual for as long as the actor has it (OpenMW's
// playEffects as the effect is first applied, looping for one with ContinuousVfx, and
// CharacterController::updateContinuousVfx taking it off once the effect is gone or the actor is dead): Dagoth Ur's
// fire, frost and lightning shields, given and taken by his script (DagothUrCreature2) as the Heart is struck
void Session::updateAbilityVfx()
{
	std::vector<std::pair<int, int>> want;     // (ref, effect)
	w.forLoadedActors([&](int ri) {
		const Ref& r = w.refs[ri];
		if (r.dead || !r.visible() || r.actor < 0)
			return;
		auto look = [&](const std::string& id) {
			auto sp = w.game.spells.find(id);
			if (sp == w.game.spells.end() || sp->second.type != 1 || !w.actorHasSpell(r, id))
				return;
			for (auto& e : sp->second.effects)
			{
				auto me = w.game.magicEffects.find(e.effect);
				if (me != w.game.magicEffects.end() && (me->second.flags & 0x20) && !me->second.hvfx.empty())
					want.push_back({ ri, e.effect });
			}
		};
		for (auto& id : r.spells)
			look(id);
		for (auto& s : w.game.actors[r.actor].spells)
			look(lower(s));
	});
	for (size_t i = 0; i < vfx.size();)
	{
		const Vfx& v = vfx[i];
		if (v.ability && std::find(want.begin(), want.end(), std::make_pair(v.follow, v.effect)) == want.end())
			vfx.erase(vfx.begin() + i);
		else
			i++;
	}
	for (auto& [ri, effect] : want)
	{
		bool have = false;
		for (auto& v : vfx)
			have |= v.ability && v.follow == ri && v.effect == effect;
		if (have)
			continue;
		const Ref& r = w.refs[ri];
		if (spawnVfx(w.game.magicEffects[effect].hvfx, r.pos, 1e9f, ri, r.rot[2], 1.0f, true, effect))
			vfx.back().ability = true;
	}
}

void Session::updateWorldFx()
{
	updateAbilityVfx();
	// a Clockwork City door's moving collision goes once it is open, comes back once it is shut (playObjectGroup)
	for (auto it = objectCollision.begin(); it != objectCollision.end();)
	{
		const CollisionDue& c = it->second;
		if (w.time < c.since || it->first >= (int)w.refs.size())
		{
			it = objectCollision.erase(it);
			continue;
		}
		if (w.time < c.at)
		{
			++it;
			continue;
		}
		if (c.gone)
			w.loseCollision(it->first);
		else
			w.regainCollision(it->first);
		logf("world: %s's collision %s", w.refs[it->first].id.c_str(), c.gone ? "moves away (open)" : "is back (shut)");
		it = objectCollision.erase(it);
	}
	bool on = !w.game.firstPerson.worldFx.empty();
	std::unordered_set<int> have;
	for (size_t i = 0; i < vfx.size();)
	{
		Vfx& v = vfx[i];
		if (v.world && (!on || v.follow < 0 || v.follow >= (int)w.refs.size() || !w.refs[v.follow].visible()
			|| w.refs[v.follow].cell < 0 || !w.cells[w.placeOf(v.follow)].live || w.distanceToPlayer(v.follow) > kWorldFxRange * 1.1f))
		{
			vfx.erase(vfx.begin() + i);
			continue;
		}
		if (v.world)
			have.insert(v.follow);
		i++;
	}
	if (!on)
		return;
	w.forLoadedRefs([&](int ri) {
		const Ref& r = w.refs[ri];
		// (the few objects with a visual are marked once at load: no string lookup for every ref every frame)
		if (!r.obj || !(r.obj->fx & 1) || !r.visible() || have.count(ri))
			return;
		auto it = w.game.firstPerson.worldFx.find(r.idLower);
		if (it == w.game.firstPerson.worldFx.end() || w.distanceToPlayer(ri) > kWorldFxRange)
			return;
		const FirstPersonDef::WorldFxDef& d = it->second;
		Vfx v;
		v.piece = d.piece;
		memcpy(v.pos, r.pos, sizeof(v.pos));
		v.yaw = r.rot[2];
		v.scale = r.scale;
		v.follow = ri;
		v.what = r.idLower;
		v.world = true;
		v.life = 1e9f;
		v.loop = d.loop;
		// an activator with groups: at its idle (or its start) until a script plays one
		auto idle = d.groups.find("idle");
		v.age = d.groups.empty() ? 0.0f : idle != d.groups.end() ? idle->second.first : 0.0f;
		v.until = d.groups.empty() ? -1.0f : v.age;
		// (a group a script played before it came in range: as far into it as the time since)
		auto pg = objectGroups.find(ri);
		auto g = pg != objectGroups.end() ? d.groups.find(pg->second.first) : d.groups.end();
		if (g != d.groups.end())
		{
			v.age = fminf(g->second.second, g->second.first + (float)(w.time - pg->second.second));
			v.until = g->second.second;
		}
		else if (r.colGone && !d.away.empty())
		{
			// (a door left open in a save: at the end of its opening, as its collision is)
			auto open = d.groups.find(d.away.begin()->first);
			if (open != d.groups.end())
				v.age = v.until = open->second.second;
		}
		// (behind a room's loading screen now; a cell that streams in, when the card gives it)
		const bool room = w.current >= 0 && w.cells[w.current].interior;
		room ? vm.piece(w, v.piece) : vm.pieceSoon(w, v.piece);
		vfx.push_back(v);
		// Its sprays that OpenMW keeps emitting while the clock stands at its idle (the emitter is on while that time is
		// within its emit start .. stop, the particles live on in real time): over and over until a script plays a group
		// (Akulakhan's steam over its head and by the Heart)
		if (!d.rest.empty() && pg == objectGroups.end())
		{
			Vfx rv = v;
			rv.piece = d.rest;
			rv.loop = true;
			rv.age = 0.0f;
			rv.until = -1.0f;
			rv.rest = true;
			room ? vm.piece(w, rv.piece) : vm.pieceSoon(w, rv.piece);
			vfx.push_back(rv);
		}
	});
}

// PlayGroup on an object with a world visual: its group from its start, held at its end (OpenMW: an activator's
// animation; the chamber's collapse, the bridge falling)
void Session::playObjectGroup(int ref, const std::string& group, bool loop)
{
	if (!loop)
		objectGroups[ref] = { group, (float)w.time };
	// Its group's "Sound:" keys, each due as the group's clock reaches it (OpenMW's CharacterController::handleTextKey on
	// an animated object: the booms of Akulakhan's collapse, the bridge to the Heart breaking). A group played again
	// starts its keys over
	if (!loop && ref >= 0 && ref < (int)w.refs.size())
	{
		for (size_t i = 0; i < objectSoundKeys.size();)
			if (objectSoundKeys[i].ref == ref)
				objectSoundKeys.erase(objectSoundKeys.begin() + i);
			else
				i++;
		auto d = w.game.firstPerson.worldFx.find(w.refs[ref].idLower);
		if (d != w.game.firstPerson.worldFx.end())
		{
			std::string g = lower(group);
			auto keys = d->second.sounds.find(g);
			auto span = d->second.groups.find(g);
			if (keys != d->second.sounds.end() && span != d->second.groups.end())
				for (const auto& k : keys->second)
					objectSoundKeys.push_back({ ref, w.time + (k.first - span->second.first), k.second });
		}
	}
	// A death group on an object (Bamz-Amschend's cave-in blown by the satchel charge: its boulders fly apart): its
	// collision goes with it, as OpenMW's animated collision does (the shapes moved away by the group's end)
	if (lower(group).compare(0, 5, "death") == 0 && ref >= 0 && ref < (int)w.refs.size() && w.refs[ref].colCount)
	{
		w.loseCollision(ref);
		logf("world: %s's collision goes with its %s", w.refs[ref].id.c_str(), group.c_str());
	}
	// A door whose collision is animated (Sotha Sil's, opened by their levers): OpenMW moves its collision shapes with
	// the animation (PhysicsSystem's animated objects). Here its moving part is switched: gone once the opening has
	// carried it more than half its way, back once the closing has brought it more than half its way home
	// (particles.py collision_moves). The door's frame stays solid
	if (ref >= 0 && ref < (int)w.refs.size() && w.refs[ref].colCount && !loop)
	{
		auto d = w.game.firstPerson.worldFx.find(w.refs[ref].idLower);
		if (d != w.game.firstPerson.worldFx.end())
		{
			std::string g = lower(group);
			auto away = d->second.away.find(g), back = d->second.back.find(g);
			if (away != d->second.away.end())
				objectCollision[ref] = { w.time, w.time + away->second, true };
			else if (back != d->second.back.end())
				objectCollision[ref] = { w.time, w.time + back->second, false };
		}
	}
	// (its rest piece stops: the clock leaves its idle, its own piece carries the sprays on from there)
	for (size_t i = 0; i < vfx.size();)
		if (vfx[i].world && vfx[i].rest && vfx[i].follow == ref)
			vfx.erase(vfx.begin() + i);
		else
			i++;
	for (auto& v : vfx)
		if (v.world && v.follow == ref)
		{
			auto d = w.game.firstPerson.worldFx.find(v.what);
			if (d == w.game.firstPerson.worldFx.end())
				return;
			auto g = d->second.groups.find(group);
			if (g == d->second.groups.end())
			{
				v.age = 0.0f;                    // (no such group: its animation from the start, Dagoth Ur's sparkles)
				return;
			}
			v.age = g->second.first;
			v.until = loop ? -1.0f : g->second.second;
			logf("worldfx: %s plays %s (%.2f - %.2f)", v.what.c_str(), group.c_str(), g->second.first, g->second.second);
			return;
		}
}

// A creature's sprays (an atronach's fire, a ghost's death spray, the Heart's bursts) shed into the world from their
// emitter bones as its animation passes each particle's birth (OpenMW's world-space particles): the records are in the
// bone's frame, born at times on the model's own animation timeline; a group just started counts from its start
void Session::updateCreatureFx(float dt)
{
	if (w.game.firstPerson.cpfx.empty())
	{
		creatureFx.clear();
		return;
	}
	std::unordered_set<int> seen;
	w.forLoadedActors([&](int ri) {
		const Ref& r = w.refs[ri];
		if (!r.obj || !(r.obj->fx & 2))
			return;
		auto pc = w.game.firstPerson.cpfx.find(r.idLower);
		Actor* a = pc != w.game.firstPerson.cpfx.end() && r.visible() ? w.actorOf(ri) : nullptr;
		if (!a || w.distanceToPlayer(ri) > kVfxRange)
			return;
		seen.insert(ri);
		CreatureFx& st = creatureFx[ri];
		st.piece = pc->second;
		FpPiece* piece = vm.pieceSoon(w, st.piece);
		if (!piece)
			return;
		// (offscreenposes, #35: the sprays shed from its bones as they are now)
		if (actorBonesCatchUp(*w.actorsOf(ri), *a, w.frame))
			g_offscreenCounts.forEffects++;
		const Skeleton& sk = actorSkeleton(*w.actorsOf(ri), a->skeleton);
		if (st.bones.size() != piece->meshes.size())
		{
			st.bones.assign(piece->meshes.size(), -1);
			for (size_t k = 0; k < piece->meshes.size(); k++)
				for (size_t b = 0; b < sk.bones.size(); b++)
					if (strcasecmp(sk.bones[b].name, piece->meshes[k].boneName.c_str()) == 0)
						st.bones[k] = (int)b;
		}
		float cur = a->time;
		if (st.prevTime < 0.0f)
			st.prevTime = cur;
		else if (st.prevGroup != a->group || cur < st.prevTime || cur - st.prevTime > 1.0f)
			st.prevTime = cur - 0.001f;
		for (size_t k = 0; k < piece->meshes.size(); k++)
		{
			const ActorMesh& m = piece->meshes[k];
			int b = st.bones[k];
			if (m.sprites.empty() || b < 0 || (size_t)(b + 1) * 12 > a->pose.size())
				continue;
			// the bone's frame in the world: the actor's placement after its pose
			const float* P = a->place;
			const float* Q = &a->pose[b * 12];
			float B[12];
			for (int i = 0; i < 3; i++)
				for (int j = 0; j < 4; j++)
				{
					float v = 0.0f;
					for (int q = 0; q < 3; q++)
						v += P[i * 4 + q] * Q[q * 4 + j];
					B[i * 4 + j] = v + (j == 3 ? P[i * 4 + 3] : 0.0f);
				}
			// A spray that goes on (its records one period of it) emits in real time while the animation is within its
			// emit start .. stop, as OpenMW's emitter does, held pose or not; a burst's records are born at their times
			// on the timeline
			float period = m.spriteRepeat[0], from = m.spriteRepeat[1], until = m.spriteRepeat[2];
			// (a burst while its animation time stands still, a held pose, inside its emit time: it goes on emitting in
			// real time, as OpenMW's emitter does, its records over again)
			if (period <= 0.0f && cur == st.prevTime && !m.sprites.empty())
			{
				float lo = 1e9f, hi = -1e9f;
				for (size_t i = 0; i < m.sprites.size(); i += 9)
					lo = fminf(lo, m.sprites[i]), hi = fmaxf(hi, m.sprites[i]);
				if (cur >= lo && cur <= hi + 0.05f)
					period = fmaxf(0.2f, hi - lo + 0.05f), from = lo, until = 1e9f;
			}
			if (st.clock.size() != piece->meshes.size())
				st.clock.assign(piece->meshes.size(), 0.0f);
			float c0 = st.clock[k], c1 = c0;
			if (period > 0.0f && cur >= from && cur < until)
				c1 = st.clock[k] = c0 + dt;
			for (size_t i = 0; i + 9 <= m.sprites.size(); i += 9)
			{
				const float* rc = &m.sprites[i];
				float age;
				if (period > 0.0f)
				{
					float off = rc[0] - from;                           // its moment in the period
					float n = floorf((c0 - off) / period) + 1.0f;
					float at = off + fmaxf(0.0f, n) * period;           // its next birth on the emitting clock
					if (at <= c0 || at > c1)
						continue;
					age = c1 - at;
				}
				else
				{
					if (rc[0] <= st.prevTime || rc[0] > cur)
						continue;
					age = cur - rc[0];
				}
				if (st.live.size() >= 600 * 10)
					continue;
				float lv[10];
				lv[0] = (float)k;
				for (int q = 0; q < 3; q++)
				{
					lv[1 + q] = B[q * 4] * rc[1] + B[q * 4 + 1] * rc[2] + B[q * 4 + 2] * rc[3] + B[q * 4 + 3];
					lv[4 + q] = B[q * 4] * rc[4] + B[q * 4 + 1] * rc[5] + B[q * 4 + 2] * rc[6];
				}
				for (int q = 0; q < 3; q++)
					lv[1 + q] += lv[4 + q] * age;
				lv[7] = age;
				lv[8] = rc[7];
				lv[9] = rc[8];
				st.live.insert(st.live.end(), lv, lv + 10);
			}
		}
		st.prevTime = cur;
		st.prevGroup = a->group;
		// the live ones fly on: their spray's pull (in the creature's frame), then gone at the end of their life
		size_t o = 0;
		for (size_t i = 0; i + 10 <= st.live.size(); i += 10)
		{
			float* lv = &st.live[i];
			const ActorMesh& m = piece->meshes[(size_t)lv[0]];
			for (int q = 0; q < 3; q++)
			{
				float acc = a->place[q * 4] * m.spriteAccel[0] + a->place[q * 4 + 1] * m.spriteAccel[1]
					+ a->place[q * 4 + 2] * m.spriteAccel[2];
				lv[4 + q] += acc * dt;
				lv[1 + q] += lv[4 + q] * dt;
			}
			lv[7] += dt;
			if (lv[7] < lv[8])
			{
				if (o != i)
					memmove(&st.live[o], lv, 10 * sizeof(float));
				o += 10;
			}
		}
		st.live.resize(o);
	});
	for (auto it = creatureFx.begin(); it != creatureFx.end();)
		if (!seen.count(it->first))
			it = creatureFx.erase(it);
		else
			++it;
}

// ---- torches held out

// Morrowind has one torch people carry (l\light_torch10.nif); its two sprays' numbers: particles a second, speed and how much
// it varies, life and the same, size, how far off straight up they leave (radians), seconds they grow in and shrink out
struct TorchSpray { float rate, speed, speedVar, life, lifeVar, size, spread, grow, fade; };
static const TorchSpray kTorchSprays[2] = { { 6.0f, 9.0f, 2.25f, 1.2f, 0.33f, 6.0f, 0.21f, 0.0f, 1.0667f },
	{ 5.25f, 15.0f, 3.75f, 2.0f, 0.0f, 12.5f, 0.19f, 1.3333f, 0.0f } };
static const float kTorchRange = 2500.0f;         // farther ones keep their quads
static const size_t kMaxTorches = 12;             // the nearest so many at once (about 20 particles each)

// (its own dice: the game's are left as they roll)
static float torchDie()
{
	static u32 s = 0x2545F491u;
	s ^= s << 13, s ^= s >> 17, s ^= s << 5;
	return (float)(s >> 8) / 16777216.0f;
}

// One torch's particles `dt` on, and the new ones where its flame is now. The flame goes with the hand for the most part,
// the smoke is left behind in the air
void Session::shedTorch(int key, Actor& a, const std::vector<C3D_Tex*>& textures, float dt)
{
	TorchFx& t = torchFx[key];
	float at[2][3], up[2][3], scale[2];
	bool have[2] = { false, false };
	for (auto& m : a.meshes)
	{
		if (m.hand != 1 || !m.rise || !m.verts || m.numVerts < 4 || m.tex < 0 || m.tex >= (int)textures.size() || !textures[m.tex])
			continue;
		// The quads meshes.py made of the spray say where it starts and which way is up: their feet half a size under the
		// emitter, as wide as a particle each way
		const int k = (m.flags & BATCH_CLAMP) ? 0 : 1;
		float foot[3] = {}, top[3] = {}, half = 0.0f;
		int nf = 0, nt = 0;
		const u8* v = (const u8*)m.verts;
		for (u32 i = 0; i < m.numVerts; i++)
		{
			float p[5];
			memcpy(p, v + i * 24, 20);
			float* to = p[4] < 0.5f ? foot : top;
			(p[4] < 0.5f ? nf : nt)++;
			for (int c = 0; c < 3; c++)
				to[c] += p[c];
		}
		if (!nf || !nt)
			continue;
		for (int c = 0; c < 3; c++)
			foot[c] /= nf, top[c] /= nt;
		for (u32 i = 0; i < m.numVerts; i++)
		{
			float p[5];
			memcpy(p, v + i * 24, 20);
			if (p[4] < 0.5f)
				half = fmaxf(half, sqrtf((p[0] - foot[0]) * (p[0] - foot[0]) + (p[1] - foot[1]) * (p[1] - foot[1]) + (p[2] - foot[2]) * (p[2] - foot[2])));
		}
		float axis[3] = { top[0] - foot[0], top[1] - foot[1], top[2] - foot[2] };
		const float len = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
		if (len < 1e-3f || half < 1e-3f)
			continue;
		C3D_Mtx mm;
		actorMeshMatrix(a, m, &mm);
		float size = 0.0f;
		for (int c = 0; c < 3; c++)
		{
			const C3D_FVec& r = mm.r[c];
			float e[3];
			for (int q = 0; q < 3; q++)
				e[q] = foot[q] + axis[q] / len * half * 0.5f;
			at[k][c] = r.x * e[0] + r.y * e[1] + r.z * e[2] + r.w;
			up[k][c] = (r.x * axis[0] + r.y * axis[1] + r.z * axis[2]) / len;
			size += up[k][c] * up[k][c];
		}
		size = sqrtf(size);
		// (halfway between the torch's own axis and straight up: one held at a slant burns upwards)
		up[k][0] /= size, up[k][1] /= size, up[k][2] = up[k][2] / size + 1.0f;
		const float n = fmaxf(1e-3f, sqrtf(up[k][0] * up[k][0] + up[k][1] * up[k][1] + up[k][2] * up[k][2]));
		for (int c = 0; c < 3; c++)
			up[k][c] /= n;
		scale[k] = size * half / kTorchSprays[k].size;
		t.tex[k] = textures[m.tex];
		have[k] = true;
	}
	a.torchSprites = have[0] || have[1];
	if (!a.torchSprites)
		return;
	t.seen = true;
	const float* here = have[0] ? at[0] : at[1];
	float moved[3] = { here[0] - t.at[0], here[1] - t.at[1], here[2] - t.at[2] };
	// (just lit, seen again, or carried through a door: burning as if it always had)
	const bool fresh = t.live.empty() || moved[0] * moved[0] + moved[1] * moved[1] + moved[2] * moved[2] > 300.0f * 300.0f;
	memcpy(t.at, here, sizeof(t.at));
	if (fresh)
		t.live.clear();
	size_t o = 0;
	for (size_t i = 0; i + 10 <= t.live.size(); i += 10)
	{
		float* p = &t.live[i];
		p[7] += dt;
		if (p[7] >= p[8])
			continue;
		for (int c = 0; c < 3; c++)
			p[1 + c] += p[4 + c] * dt + (p[0] == 0.0f ? moved[c] * 0.9f : 0.0f);
		if (o != i)
			memmove(&t.live[o], p, 10 * sizeof(float));
		o += 10;
	}
	t.live.resize(o);
	for (int k = 0; k < 2; k++)
	{
		if (!have[k])
			continue;
		const TorchSpray& s = kTorchSprays[k];
		t.owed[k] = fresh ? s.rate * s.life : fminf(3.0f, t.owed[k] + s.rate * dt);
		for (; t.owed[k] >= 1.0f; t.owed[k] -= 1.0f)
		{
			const float life = s.life + s.lifeVar * (torchDie() - 0.5f), age = fresh ? life * torchDie() : 0.0f;
			const float speed = (s.speed + s.speedVar * (torchDie() - 0.5f)) * scale[k];
			const float lean = tanf(s.spread * (torchDie() * 2.0f - 1.0f)), way = 6.2831853f * torchDie();
			float p[10] = { (float)k, 0, 0, 0, up[k][0] + lean * cosf(way), up[k][1] + lean * sinf(way), up[k][2], age, life, s.size * scale[k] };
			for (int c = 0; c < 3; c++)
			{
				p[4 + c] *= speed;
				p[1 + c] = at[k][c] + p[4 + c] * age;
			}
			t.live.insert(t.live.end(), p, p + 10);
		}
	}
}

void Session::updateTorchFx(float dt)
{
	for (auto& t : torchFx)
		t.second.seen = false;
	std::vector<std::pair<float, int>> near;
	w.forLoadedActors([&](int ri) {
		Actor* a = w.actorOf(ri);
		if (!a)
			return;
		a->torchSprites = false;
		if (!a->torchOut || !w.refs[ri].visible())
			return;
		const float d = w.distanceToPlayer(ri);
		if (d < kTorchRange)
			near.push_back({ d, ri });
	});
	std::sort(near.begin(), near.end());
	if (near.size() > kMaxTorches)
		near.resize(kMaxTorches);
	for (auto& n : near)
		if (LoadedCell* l = w.cells[w.placeOf(n.second)].live)
			shedTorch(n.second, *w.actorOf(n.second), l->cell.textures, dt);
	if (!body.set.actors.empty())
	{
		body.set.actors[0].torchSprites = false;
		if (thirdPerson && !previewFace && body.ready && body.set.actors[0].torchOut)
			shedTorch(kTorchBody, body.set.actors[0], body.textures, dt);
	}
	for (auto it = torchFx.begin(); it != torchFx.end();)
		if (it->second.seen)
			++it;
		else
			it = torchFx.erase(it);
}

// The smoke, then the fire over it
void Session::drawTorchFx(int key)
{
	auto it = torchFx.find(key);
	if (it == torchFx.end())
		return;
	const TorchFx& t = it->second;
	rendererOwnLight(true);
	for (int k = 1; k >= 0; k--)
	{
		const TorchSpray& s = kTorchSprays[k];
		float pos[32 * 3], half[32];
		u32 col[32];
		int n = 0;
		for (size_t i = 0; i + 10 <= t.live.size() && n < 32; i += 10)
		{
			const float* p = &t.live[i];
			if ((int)p[0] != k)
				continue;
			memcpy(&pos[n * 3], p + 1, 12);
			half[n] = p[9];
			if (s.grow > 0.0f && p[7] < s.grow)
				half[n] *= p[7] / s.grow;
			if (s.fade > 0.0f && p[8] - p[7] < s.fade)
				half[n] *= (p[8] - p[7]) / s.fade;
			// (the smoke's colour keys: a dark grey, going; a little of the fire's light on it)
			col[n] = k == 0 ? 0xFFFFFFFFu : (u32)(255.0f * (1.0f - p[7] / p[8])) << 24 | 0x4C545Cu;
			n++;
		}
		if (n && t.tex[k])
			rendererDrawSprites(pos, half, n, t.tex[k], 0xFFFFFFFF, col, k == 0);
	}
	rendererOwnLight(false);
}

void Session::drawCreatureFxOne(int ref, CreatureFx& st, const float eye[3], bool secondEye)
{
	FpPiece* piece = st.live.empty() ? nullptr : vm.pieceSoon(w, st.piece);
	if (!piece)
		return;
	const Ref& r = w.refs[ref];
	float ex = r.pos[0] - eye[0], ey = r.pos[1] - eye[1], ez = r.pos[2] - eye[2];
	float dist = sqrtf(ex * ex + ey * ey + ez * ez);
	float weight = fminf(2.0f, fmaxf(0.3f, 400.0f / fmaxf(1.0f, dist)));
	float share = fminf(1.0f, rendererSpriteShare() * weight);
	u32 keepBelow = share >= 1.0f ? 0xFFFFFFFFu : (u32)(share * 4294967295.0f);
	float grow = vfxThinGrow(share, dist);
	int wanted = 0;
	for (size_t k = 0; k < piece->meshes.size(); k++)
	{
		const ActorMesh& m = piece->meshes[k];
		float pos[100 * 3], half[100];
		u32 col[100];
		int n = 0;
		for (size_t i = 0; i + 10 <= st.live.size(); i += 10)
		{
			const float* lv = &st.live[i];
			if ((size_t)lv[0] != k)
				continue;
			wanted++;
			if (n >= 100 || (u32)((i / 10 + 1) * 2654435761u) > keepBelow)
				continue;
			pos[n * 3] = lv[1];
			pos[n * 3 + 1] = lv[2];
			pos[n * 3 + 2] = lv[3];
			half[n] = spriteSize(m, lv[9], lv[7], lv[8]) * grow;
			col[n] = spriteColour(m, lv[7] / lv[8]);
			n++;
		}
		if (n)
			rendererDrawSprites(pos, half, n, piece->textures[m.tex], 0xFFFFFFFF, col, (m.flags & BATCH_ADDITIVE) != 0);
	}
	if (!secondEye)
		rendererSpritesWanted(wanted * weight);
}

// Projectiles, the rain and ash, then the player's arms over everything (after rendererDrawWorld); arms false: a view held elsewhere for
// a side-by-side shot, no arms (the body still, in third person)
// Where a dropped or placed item is drawn: on the ground turned by yaw; set against a wall (tilt -90 degrees) lying flat on
// it, facing out along yaw, turned there by spin
static void droppedModel(const FpPiece& piece, const float pos[3], float yaw, float tilt, float spin, C3D_Mtx& model)
{
	float off[3];
	dropDrawOffset(piece, off);
	Mtx_Identity(&model);
	if (tilt == 0.0f)
	{
		Mtx_Translate(&model, pos[0], pos[1], pos[2] + off[2], true);
		Mtx_RotateZ(&model, -yaw, true);
		Mtx_Translate(&model, off[0], off[1], 0.0f, true);
		return;
	}
	Mtx_Translate(&model, pos[0], pos[1], pos[2], true);
	Mtx_RotateZ(&model, -yaw, true);
	Mtx_RotateX(&model, tilt, true);              // (its up, out of the ground, now out of the wall)
	Mtx_RotateZ(&model, -spin, true);
	Mtx_Translate(&model, off[0], off[1], off[2], true);
}

void Session::drawExtras(const float eye[3], bool secondEye, bool arms)
{
	// (the creatures' sprays and the spell visuals' blended parts went in among the world's blended surfaces:
	// queueBlendedExtras)
	for (auto& p : projectiles)
	{
		if (!p.spell.empty())
		{
			// the bolt's own visual (found when it left), else a glow of its school's colour
			FpPiece* bolt = p.bolt.empty() ? nullptr : vm.pieceSoon(w, p.bolt);
			if (!bolt)
			{
				rendererDrawGlow(p.pos, 9.0f, p.glow);
				continue;
			}
			float hb = sqrtf(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1]);
			C3D_Mtx bm;
			Mtx_Identity(&bm);
			Mtx_Translate(&bm, p.pos[0], p.pos[1], p.pos[2], true);
			Mtx_RotateZ(&bm, -atan2f(p.vel[0], p.vel[1]), true);
			Mtx_RotateX(&bm, atan2f(p.vel[2], hb), true);
			float age = bolt->length > 0.0f ? fmodf(3.0f - p.life, bolt->length) : 0.0f;    // its animation over and over
			// Particle records (particles.py, a bolt's '#pfx' piece): its sprays shed where the bolt has been, each
			// particle left behind as it leaves (OpenMW's world-space bolt particles); its fixed quads aren't drawn
			bool shed = false;
			for (auto& m : bolt->meshes)
				shed |= !m.sprites.empty();
			for (auto& m : bolt->meshes)
			{
				if (!m.sprites.empty())
					continue;
				C3D_Mtx at;
				if (fpTrackMatrix(m, bm, age, at))
					rendererDrawMesh(m, &at, fxTexture(m, bolt->textures[m.tex], p.boltEffect));
			}
			if (shed)
			{
				float speed = sqrtf(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
				float d[3] = { p.vel[0] / speed, p.vel[1] / speed, p.vel[2] / speed };
				float flight = 3.0f - p.life;
				auto vl = w.game.firstPerson.vfxLength.find(p.bolt);
				float cycle = vl != w.game.firstPerson.vfxLength.end() && vl->second > 0.0f ? vl->second : 1.0f;
				float ex = p.pos[0] - eye[0], ey = p.pos[1] - eye[1], ez = p.pos[2] - eye[2];
				float dist = sqrtf(ex * ex + ey * ey + ez * ez);
				float weight = fminf(2.0f, fmaxf(0.3f, 400.0f / fmaxf(1.0f, dist)));
				float share = fminf(1.0f, rendererSpriteShare() * weight);
				u32 keepBelow = share >= 1.0f ? 0xFFFFFFFFu : (u32)(share * 4294967295.0f);
				float grow = vfxThinGrow(share, dist);
				int wanted = 0;
				for (auto& m : bolt->meshes)
				{
					if (m.sprites.empty())
						continue;
					float pos[100 * 3], half[100];
					u32 col[100];
					int n = 0;
					// each record a particle of one emission cycle, born again every cycle the bolt has flown
					for (size_t i = 0; i + 9 <= m.sprites.size(); i += 9)
					{
						const float* r = &m.sprites[i];
						if (r[0] < 0.0f || r[0] > flight)
							continue;
						for (int k = (int)((flight - r[0]) / cycle); k >= 0; k--)
						{
							float a = flight - r[0] - k * cycle;
							if (a >= r[7])
								break;
							if (a < 0.0f)
								continue;
							wanted++;
							if (n >= 100 || (u32)((i / 9 + 1 + k * 7919) * 2654435761u) > keepBelow)
								continue;
							float lp[3];
							for (int c = 0; c < 3; c++)
								lp[c] = r[1 + c] + r[4 + c] * a + 0.5f * m.spriteAccel[c] * a * a;
							// (where the bolt was when it left, its own frame then: a straight flight keeps the frame)
							for (int c = 0; c < 3; c++)
								pos[n * 3 + c] = bm.r[c].x * lp[0] + bm.r[c].y * lp[1] + bm.r[c].z * lp[2] + bm.r[c].w
									- d[c] * speed * a;
							half[n] = spriteSize(m, r[8], a, r[7]) * grow;
							col[n] = spriteColour(m, a / r[7]);
							n++;
						}
					}
					rendererDrawSprites(pos, half, n, fxTexture(m, bolt->textures[m.tex], p.boltEffect), 0xFFFFFFFF, col,
						(m.flags & BATCH_ADDITIVE) != 0);
				}
				if (!secondEye)
					rendererSpritesWanted(wanted * weight);
			}
			continue;
		}
		auto it = w.game.firstPerson.items.find(w.game.modelId(p.item));
		FpPiece* piece = it != w.game.firstPerson.items.end() ? vm.pieceSoon(w, it->second.model) : nullptr;
		if (!piece)
			continue;
		// The model's +Y points along the flight
		float h = sqrtf(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1]);
		C3D_Mtx model;
		Mtx_Identity(&model);
		Mtx_Translate(&model, p.pos[0], p.pos[1], p.pos[2], true);
		Mtx_RotateZ(&model, -atan2f(p.vel[0], p.vel[1]), true);
		Mtx_RotateX(&model, atan2f(p.vel[2], h), true);
		u32 glow = w.game.enchantGlow(p.item);      // an enchanted arrow or dart shimmers in flight
		for (auto& m : piece->meshes)
			rendererDrawMeshGlow(m, &model, piece->textures[m.tex], glow);
	}
	// Dropped items, with their own mesh where they lie
	for (int i : w.spawned)
	{
		const Ref& r = w.refs[i];
		if (!r.dropped || !r.visible() || r.cell < 0 || !w.cells[w.placeOf(i)].live)
			continue;
		float dx = r.pos[0] - eye[0], dy = r.pos[1] - eye[1];
		if (dx * dx + dy * dy > 3000.0f * 3000.0f)
			continue;
		auto it = w.game.firstPerson.items.find(w.game.modelId(r.idLower));
		FpPiece* piece = it != w.game.firstPerson.items.end() ? vm.pieceSoon(w, it->second.model) : nullptr;
		if (!piece)
			continue;
		C3D_Mtx model;
		droppedModel(*piece, r.pos, r.rot[2], r.rot[0], r.rot[1], model);
		u32 glow = w.game.enchantGlow(r.idLower);   // an enchanted one shimmers where it lies
		for (auto& m : piece->meshes)
			rendererDrawMeshGlow(m, &model, piece->textures[m.tex], glow);
	}
	// Place: the item, see-through, where it would stand
	if (placing && placeOk)
	{
		auto it = w.game.firstPerson.items.find(w.game.modelId(lower(placeItem.id)));
		if (FpPiece* piece = it != w.game.firstPerson.items.end() ? vm.pieceSoon(w, it->second.model) : nullptr)
		{
			C3D_Mtx model;
			droppedModel(*piece, placePos, placeWall ? placeWallYaw : placeYaw, placeWall ? kPlaceTilt : 0.0f, placeSpin, model);
			rendererMeshAlpha(0.55f + 0.15f * sinf(sysTimeMs() * 0.006f));
			for (auto& m : piece->meshes)
				rendererDrawMesh(m, &model, piece->textures[m.tex]);
			rendererMeshAlpha(1.0f);
		}
	}
	drawPrecipitation(eye, secondEye);
	if (!arms && !thirdPerson)
		return;
	if (thirdPerson || previewFace)
	{
		body.draw(w, !secondEye);
		drawTorchFx(kTorchBody);
	}
	else
	{
		vm.draw(eye, w.player.yaw, w.player.pitch, !secondEye);
		if (!secondEye)
		{
			memcpy(armsEye, eye, sizeof(armsEye));
			armsEyeSet = true;
		}
	}
}

// An opaque mesh of a spell visual or world piece (no blending, no sprays): drawn with the world's opaque surfaces
static bool vfxMeshOpaque(const ActorMesh& m)
{
	return m.sprites.empty() && !(m.flags & BATCH_BLEND);
}

// Spell visuals of the moment, facing as their actor faces (none past kVfxRange from the eye: many casters at once), and
// the world pieces. opaque: only their opaque meshes, else all the rest
// A spell visual's or world piece's place: where it stands, turned and sized
static void vfxPlace(const World& w, const RenderState::Vfx& v, const FpPiece* piece, C3D_Mtx& out)
{
	Mtx_Identity(&out);
	Mtx_Translate(&out, v.pos[0], v.pos[1], v.pos[2], true);
	// (a placed object's own piece turned as the object is, all three ways as a placed static: the bridge to the
	// Heart, tilted down along its length, went up the other way with its yaw only)
	if (v.world && v.follow >= 0 && v.follow < (int)w.refs.size())
	{
		Mtx_RotateX(&out, -w.refs[v.follow].rot[0], true);
		Mtx_RotateY(&out, -w.refs[v.follow].rot[1], true);
	}
	Mtx_RotateZ(&out, -v.yaw, true);
	// (a piece with no animation of its own swells into place)
	float grow = v.scale * (piece->length > 0.0f ? 1.0f : 0.6f + 0.4f * fminf(1.0f, v.age / 0.25f));
	Mtx_Scale(&out, grow, grow, grow);
}

static bool vfxInRange(const RenderState::Vfx& v, const float eye[3])
{
	float dx = v.pos[0] - eye[0], dy = v.pos[1] - eye[1];
	float range = v.world ? RenderState::kWorldFxRange : RenderState::kVfxRange;
	return dx * dx + dy * dy <= range * range;
}

void Session::drawVfx(const float eye[3], bool secondEye, bool opaque)
{
	for (auto& v : vfx)
		drawVfxOne(v, eye, secondEye, opaque);
}

void Session::drawVfxOne(Vfx& v, const float eye[3], bool secondEye, bool opaque)
{
	if (!vfxInRange(v, eye))
		return;
	FpPiece* piece = vm.pieceSoon(w, v.piece);
	if (!piece)
		return;
	C3D_Mtx vm_;
	vfxPlace(w, v, piece, vm_);
	// (the sprays it draws, for its place among the blended surfaces next frame: queueBlendedExtras)
	if (!opaque && !secondEye)
		v.drawnSet = false;
	float age = v.loop && piece->length > 0.0f ? fmodf(v.age, piece->length) : v.age;   // (a continuous one over and over)
	bool sprited = false;
	for (auto& m : piece->meshes)
	{
		C3D_Mtx at;
		if (opaque != vfxMeshOpaque(m))
			continue;
		if (!m.sprites.empty())
		{
			// particle records: each where its velocity and the spray's pull have it now, its size and colour
			// over its life (particles.py)
			float pos[100 * 3], half[100];
			u32 col[100];
			int n = 0;
			// (a continuous one replays its particles every cycle; the last cycle's still finish)
			auto vl = w.game.firstPerson.vfxLength.find(v.piece);
			float cycle = vl != w.game.firstPerson.vfxLength.end() ? vl->second : 0.0f;
			float now = v.loop && cycle > 0.0f ? fmodf(v.age, cycle) : v.age;
			// (the frame's budget spread evenly: every visual keeps the same share of its particles, the same ones
			// each frame, each drawn as much bigger as it stands for more)
			// (weighted by distance: a near one keeps more, a far one, small on screen, fewer)
			float ex = v.pos[0] - eye[0], ey = v.pos[1] - eye[1], ez = v.pos[2] - eye[2];
			float dist = sqrtf(ex * ex + ey * ey + ez * ez);
			float weight = fminf(2.0f, fmaxf(0.3f, 400.0f / fmaxf(1.0f, dist)));
			float share = fminf(1.0f, rendererSpriteShare() * weight);
			u32 keepBelow = share >= 1.0f ? 0xFFFFFFFFu : (u32)(share * 4294967295.0f);
			float grow = vfxThinGrow(share, dist);
			int wanted = 0;
			for (size_t i = 0; i + 9 <= m.sprites.size() * (v.loop && cycle > 0.0f ? 2 : 1); i += 9)
			{
				size_t ri = i % m.sprites.size();
				const float* r = &m.sprites[ri];
				float a = now - r[0] + (i >= m.sprites.size() ? cycle : 0.0f);
				if (a < 0.0f || a >= r[7] || (i >= m.sprites.size() && v.age < cycle))
					continue;
				// (born before 0: one the model was saved with, alive at the start only, not every cycle)
				if (r[0] < 0.0f && v.age >= cycle && v.loop)
					continue;
				wanted++;
				if (n >= 100 || (u32)((ri / 9 + 1) * 2654435761u) > keepBelow)
					continue;
				float lp[3];
				for (int k = 0; k < 3; k++)
					lp[k] = r[1 + k] + r[4 + k] * a + 0.5f * m.spriteAccel[k] * a * a;
				for (int k = 0; k < 3; k++)
					pos[n * 3 + k] = vm_.r[k].x * lp[0] + vm_.r[k].y * lp[1] + vm_.r[k].z * lp[2] + vm_.r[k].w;
				half[n] = spriteSize(m, r[8], a, r[7]) * v.scale * grow;
				col[n] = spriteColour(m, a / r[7]);
				n++;
			}
			if (!secondEye)
			{
				rendererSpritesWanted(wanted * weight);
				if (n > 0)
					sprited = true;
			}
			if (!opaque && !secondEye)
				for (int s = 0; s < n; s++)
					for (int k = 0; k < 3; k++)
					{
						float p = pos[s * 3 + k];
						v.drawnLo[k] = v.drawnSet && v.drawnLo[k] < p ? v.drawnLo[k] : p;
						v.drawnHi[k] = v.drawnSet && v.drawnHi[k] > p ? v.drawnHi[k] : p;
						v.drawnSet = v.drawnSet || k == 2;
					}
			rendererDrawSprites(pos, half, n, fxTexture(m, piece->textures[m.tex], v.effect), 0xFFFFFFFF, col,
				(m.flags & BATCH_ADDITIVE) != 0);
			continue;
		}
		if (!fpTrackMatrix(m, vm_, age, at))
			continue;
		// its texture sliding and its fade, as their controllers have them at this point (looping with it)
		float trackT = v.loop && piece->length > 0.0f ? age : v.age;
		if (!m.uvTrack.empty())
		{
			size_t nT = m.uvTrack.size() / 2;
			size_t k = std::min(nT - 1, (size_t)(trackT * kVfxFps));
			if (v.loop)
				k = (size_t)(trackT * kVfxFps) % nT;
			rendererUvOverride(true, m.uvTrack[k * 2], -m.uvTrack[k * 2 + 1]);
		}
		if (!m.alphaTrack.empty())
		{
			size_t nT = m.alphaTrack.size();
			size_t k = v.loop ? (size_t)(trackT * kVfxFps) % nT : std::min(nT - 1, (size_t)(trackT * kVfxFps));
			rendererAlphaScale(m.alphaTrack[k]);
		}
		if (m.flipFrames)
		{
			int f = (int)(v.age * m.flipFps);
			f = v.loop ? f % m.flipFrames : std::min((int)m.flipFrames - 1, f);
			rendererUvOverride(true, (float)(f % m.flipCols) / m.flipCols, -(float)(f / m.flipCols) / m.flipRows);
		}
		if (!m.pathFrames.empty())
		{
			ActorMesh fm = m;
			fm.verts = m.pathFrames[std::min(m.pathFrames.size() - 1, (size_t)(v.age * m.pathFps))];
			rendererDrawMesh(fm, &at, fxTexture(m, piece->textures[m.tex], v.effect));
		}
		else
			rendererDrawMesh(m, &at, fxTexture(m, piece->textures[m.tex], v.effect));
		rendererUvOverride(false);
		if (!m.alphaTrack.empty())
			rendererAlphaScale(1.0f);
	}
	if (sprited && !secondEye)
		vfxSprited++;
}

// The extras' opaque meshes, between rendererDrawWorld and rendererDrawWorldBlended: Akulakhan, drawn after the
// blended queue, painted over Dagoth Ur's blended body and the Heart's shield (both behind it from the door). Then the
// sprays and the visuals' blended parts queued among the blended surfaces (queueBlendedExtras)
void Session::drawOpaqueExtras(const float eye[3], bool secondEye)
{
	if (!secondEye)
	{
		rendererSpriteFrame();
		vfxSpritedLast = vfxSprited;
		vfxSprited = 0;
	}
	drawVfx(eye, secondEye, true);
	queueBlendedExtras(eye, secondEye);
}

static float midDist2(const float lo[3], const float hi[3], const float eye[3])
{
	float d2 = 0.0f;
	for (int k = 0; k < 3; k++)
	{
		float d = (lo[k] + hi[k]) * 0.5f - eye[k];
		d2 += d * d;
	}
	return d2;
}

// Where an actor's blended meshes are in the blended queue (rendererDrawWorld sorts them by its middle, 64 over its
// feet), just nearer: what is drawn there comes right after them. -1: not drawn as one (or gone: a summon's end visual
// outlives the summon)
static float afterActorDist2(World& w, int ref, const float eye[3])
{
	const Actor* a = ref >= 0 && ref < (int)w.refs.size() && w.active(ref) ? w.actorOf(ref) : nullptr;
	if (!a)
		return -1.0f;
	float d[3] = { a->place[3] - eye[0], a->place[7] - eye[1], a->place[11] + 64.0f - eye[2] };
	return (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * 0.99999f;
}

// The creatures' sprays and the spell visuals' and world pieces' blended parts go in among the world's blended surfaces
// (rendererQueueBlendCall), as OpenMW sorts its transparent bin by distance: drawn after all of them, one behind a
// blended surface showed in front of it. One that belongs to an actor (its sprays, a spell visual on it) comes right after
// that actor's own meshes, as before: its body's depth hides what is behind it, and the near side of a shield around it
// goes over it (Dagoth Ur's). Another by the middle of what it draws: its meshes' bounds where it stands joined with the
// sprays it drew the frame before
void Session::queueBlendedExtras(const float eye[3], bool secondEye)
{
	memcpy(queuedEye, eye, sizeof(queuedEye));
	queuedSecondEye = secondEye;
	for (auto& kv : torchFx)
	{
		if (kv.first == kTorchBody)
			continue;                      // (after the body, drawn after the world: drawExtras)
		const float* p = kv.second.at;
		const float d[3] = { p[0] - eye[0], p[1] - eye[1], p[2] - eye[2] };
		rendererQueueBlendCall(d[0] * d[0] + d[1] * d[1] + d[2] * d[2], [](void* s, int key) { ((Session*)s)->drawTorchFx(key); }, this, kv.first);
	}
	for (auto& kv : creatureFx)
	{
		const CreatureFx& st = kv.second;
		if (st.live.size() < 10)
			continue;
		float key = afterActorDist2(w, kv.first, eye);
		if (key < 0.0f)
		{
			float lo[3], hi[3];
			for (size_t i = 0; i + 10 <= st.live.size(); i += 10)
				for (int k = 0; k < 3; k++)
				{
					float p = st.live[i + 1 + k];
					lo[k] = i && lo[k] < p ? lo[k] : p;
					hi[k] = i && hi[k] > p ? hi[k] : p;
				}
			key = midDist2(lo, hi, eye);
		}
		rendererQueueBlendCall(key, [](void* s, int ref) {
			Session* ss = (Session*)s;
			auto it = ss->creatureFx.find(ref);
			if (it != ss->creatureFx.end())
				ss->drawCreatureFxOne(ref, it->second, ss->queuedEye, ss->queuedSecondEye);
		}, this, kv.first);
	}
	for (size_t i = 0; i < vfx.size(); i++)
	{
		const Vfx& v = vfx[i];
		FpPiece* piece = vfxInRange(v, eye) ? vm.pieceSoon(w, v.piece) : nullptr;
		if (!piece)
			continue;
		float key = !v.world ? afterActorDist2(w, v.follow, eye) : -1.0f;
		if (key >= 0.0f)
		{
			queueVfx(key, i);
			continue;
		}
		float lo[3], hi[3];
		bool any = false;
		if (piece->lo[0] != piece->hi[0] || piece->lo[1] != piece->hi[1] || piece->lo[2] != piece->hi[2])
		{
			C3D_Mtx at;
			vfxPlace(w, v, piece, at);
			for (int c = 0; c < 2; c++)
			{
				const float* q = c ? piece->hi : piece->lo;
				for (int k = 0; k < 3; k++)
				{
					float p = at.r[k].x * q[0] + at.r[k].y * q[1] + at.r[k].z * q[2] + at.r[k].w;
					lo[k] = any && lo[k] < p ? lo[k] : p;
					hi[k] = any && hi[k] > p ? hi[k] : p;
				}
				any = true;
			}
		}
		if (v.drawnSet)
			for (int k = 0; k < 3; k++)
			{
				lo[k] = any ? fminf(lo[k], v.drawnLo[k]) : v.drawnLo[k];
				hi[k] = any ? fmaxf(hi[k], v.drawnHi[k]) : v.drawnHi[k];
			}
		if (!any && !v.drawnSet)
			for (int k = 0; k < 3; k++)
				lo[k] = hi[k] = v.pos[k];
		queueVfx(midDist2(lo, hi, eye), i);
	}
}

void Session::queueVfx(float d2, size_t i)
{
	rendererQueueBlendCall(d2, [](void* s, int i) {
		Session* ss = (Session*)s;
		if (i >= 0 && i < (int)ss->vfx.size())
			ss->drawVfxOne(ss->vfx[i], ss->queuedEye, ss->queuedSecondEye, false);
	}, this, (int)i);
}

// spell visuals age and go
// A hit visual is attached to its target's own node (OpenMW: Animation::addEffect), so it goes where the target goes
void Session::ageVfx(float dt)
{
	for (Vfx& v : vfx)
		if (v.lengthSoon)
			if (FpPiece* piece = vm.pieceSoon(w, v.piece))
			{
				v.lengthSoon = false;
				v.age = 0.0f;
				if (piece->length > 0.0f)
					v.life = piece->length;
			}
	for (size_t i = 0; i < vfx.size();)
		if ((vfx[i].age += dt) >= vfx[i].life && !vfx[i].world)
			vfx.erase(vfx.begin() + i);
		else
		{
			if (vfx[i].follow == -1)
			{
				memcpy(vfx[i].pos, w.player.feet, sizeof(vfx[i].pos));
				vfx[i].yaw = w.player.yaw;
			}
			else if (vfx[i].follow >= 0 && vfx[i].follow < (int)w.refs.size())
			{
				memcpy(vfx[i].pos, w.refs[vfx[i].follow].pos, sizeof(vfx[i].pos));
				vfx[i].yaw = w.refs[vfx[i].follow].rot[2];
			}
			if (!vfx[i].bone.empty())
				vfxBonePos(vfx[i].follow, vfx[i].bone, vfx[i].pos);   // (else it stays where it was last)
			if (vfx[i].until >= 0.0f && vfx[i].age > vfx[i].until)
				vfx[i].age = vfx[i].until;
			i++;
		}
}
