// (#45) Spells and the player, on the game's own code: where a spell thrown at the player is aimed (npcCombat, with
// mwmechanics/movingtarget.hpp), a creature with no cast of its own casting with its first attack (npcCastSpell), the
// Sound effect's noise (updateMagicSound) and what a paralyzed player can still do (playerControls). Built by
// tools/test/castcheck.py with the PC build's objects. One line a fact: "<name> <value>"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

#include "mwbase/session.hpp"
#include "mwmechanics/magiceffects.hpp"
#include "mwmechanics/movingtarget.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

static const float kDt = 1.0f / 30.0f;

struct Room
{
	std::unique_ptr<LoadedCell> cell = std::make_unique<LoadedCell>();
	std::unique_ptr<Session> s = std::make_unique<Session>();
};

// An interior with one creature at the origin, in a fight with the player; its groups as given
static Room room(std::initializer_list<const char*> groups)
{
	Room m;
	World& w = m.s->w;
	w.cells.resize(1);
	w.cells[0].interior = true;
	w.current = 0;
	m.cell->index = 0;
	w.cells[0].live = m.cell.get();
	w.loaded.push_back(m.cell.get());
	SpellDef bolt{};
	bolt.id = "bolt", bolt.name = "Bolt", bolt.type = 5, bolt.flags = 4;
	SpellEffect e{};
	e.effect = 14, e.skill = e.attribute = -1, e.min = e.max = 20, e.duration = 1, e.range = 2;
	bolt.effects = { e };
	w.game.spells["bolt"] = bolt;
	SpellDef heal = bolt;
	heal.id = "heal", heal.name = "Heal", heal.type = 0;
	heal.effects[0].effect = 75, heal.effects[0].range = 0;
	w.game.spells["heal"] = heal;
	w.game.magicEffects[14].cost = 5.0f, w.game.magicEffects[14].flags = 0x10;      // (fire damage: harmful)
	ActorDef d;
	d.id = d.name = Atom("spider");
	d.creature = true;
	d.afloat = 0xC0;
	d.fight = 90, d.health = 400;
	d.attack = { { 1, 1 }, { 1, 1 }, { 1, 1 } };
	d.combatSpells.push_back(Atom("bolt"));
	w.game.actors.push_back(d);
	ActorSet& set = m.cell->actors;
	Skeleton sk;
	SkelBone b = {};
	strcpy(b.name, "Bip01");
	b.parent = -1;
	b.rest[0] = b.rest[5] = b.rest[10] = 1.0f;
	sk.bones.push_back(b);
	sk.trackOfBone.push_back(-1);
	for (const char* n : groups)
	{
		AnimGroup g = {};
		strncpy(g.name, n, sizeof(g.name) - 1);
		g.start = sk.groups.empty() ? 0.0f : sk.groups.back().stop + 1.0f;
		g.loopStart = g.loopStop = g.start + 0.5f, g.stop = g.start + 1.5f;
		sk.groups.push_back(g);
		sk.groupSpeed.push_back(0.0f);
	}
	sk.numIdle = 1;
	set.skeletons.push_back(sk);
	Actor a{};
	a.skeleton = 0;
	a.pose.assign(12, 0.0f);
	a.place[0] = a.place[5] = a.place[10] = 1.0f;
	a.lastXY[0] = 1e9f;
	set.actors.push_back(a);
	Ref r;
	r.id = r.idLower = Atom("spider");
	r.recType = REC_CREA;
	r.actor = 0, r.cell = 0, r.cellActor = -1, r.anim = 0;
	for (int k = 0; k < 3; k++)
		r.pos[k] = r.start[k] = r.rot[k] = 0.0f;
	r.health = r.healthMax = 400.0f, r.fatigue = r.fatigueMax = 300.0f, r.magicka = r.magickaMax = 100.0f;
	r.ai = AI_COMBAT;
	r.listed = true;
	w.refs.push_back(r);
	w.loadedActors.push_back(0);
	w.refIndexStale = true;
	w.stats.health = w.stats.healthMax = 1e6f;
	w.stats.fatigue = w.stats.fatigueMax = 400.0f;
	return m;
}

// The player `far` north of the creature, going east at `speed` for half a second; the spell leaves it on the last
// frame: how far off the player its line passes when the player gets there (0: struck in the middle)
static void aim(const char* name, float far, float speed, bool jumpedThere = false)
{
	Room m = room({ "Idle", "Attack1" });
	Session& s = *m.s;
	World& w = s.w;
	PlayerInput in{};
	Player& p = w.player;
	p.feet[0] = 0.0f, p.feet[1] = far, p.feet[2] = 0.0f;
	p.onGround = true;
	s.w.refs[0].attackTimer = s.w.refs[0].castTimer = s.w.refs[0].potionTimer = 99.0f;
	for (int f = 0; f < 15; f++)
	{
		w.time += kDt, w.frame++;
		p.feet[0] += speed * kDt;
		if (f == 14)
		{
			if (jumpedThere)
				p.feet[0] += 2000.0f;
			w.refs[0].castSpell = 0;
			w.refs[0].hitAt = w.time;
		}
		s.combatUpdate(in, kDt, false);
	}
	if (s.projectiles.size() != 1)
	{
		printf("%s none\n", name);
		return;
	}
	const Projectile& b = s.projectiles[0];
	const float t = (p.feet[1] - b.pos[1]) / b.vel[1];
	// (Morrowind leads by 1.25 times the speed: wanted is that point, told against where the player was)
	printf("%s %.1f\n", name, b.pos[0] + b.vel[0] * t - p.feet[0]);
}

int main()
{
	// 1. Aim: a player standing still, going across far and near, and one just put somewhere else
	aim("lead-still", 1200.0f, 0.0f);
	aim("lead-across", 1200.0f, 300.0f);
	aim("lead-near", 400.0f, 300.0f);
	aim("lead-teleported", 1200.0f, 0.0f, true);
	// the lead's own sum: a target 1000 north at 240 a second east, a spell at 1000: 1 s to it, 300 on; then sqrt(1000^2 +
	// 300^2) / 1000 = 1.044 s, 313.2 on
	{
		const float at[3] = { 0, 1000, 0 }, zero[3] = {}, vel[3] = { 240, 0, 0 }, jump[3] = { 240, 0, 320 };
		float out[3];
		leadTarget(zero, zero, at, vel, 1000.0f, out);
		printf("lead-sum %.1f\n", out[0]);
		leadTarget(zero, zero, at, jump, 1000.0f, out);          // (400 a second in all: 500 on, then 1.118 s: 559.0)
		printf("lead-sum-jumping %.1f\n", out[0]);
		printf("lead-sum-height %.1f\n", out[2]);
	}
	// 2. A creature with no cast group moves as its first attack does and casts at once; one with its own cast waits for
	// its mark (0.5 into it)
	for (int own = 0; own < 2; own++)
	{
		Room m = own ? room({ "Idle", "Attack1", "CastTarget" }) : room({ "Idle", "Attack1" });
		Session& s = *m.s;
		World& w = s.w;
		w.game.spells["bolt"].type = 0;                          // (npcCastSpell takes spells, not powers)
		w.player.feet[1] = 900.0f;
		w.stats.health = w.stats.healthMax = 60.0f;             // (the spell worth more to it than its claws)
		float wait = -1.0f;
		for (int k = 0; k < 200 && wait < 0.0f; k++)             // (one cast in three is let go by)
		{
			w.refs[0].hitAt = -1.0f;
			s.npcCastSpell(0);
			if (w.refs[0].hitAt >= 0.0f)
				wait = w.refs[0].hitAt - w.time;
		}
		const Actor& a = m.cell->actors.actors[0];
		printf("%s %.2f\n", own ? "cast-own-wait" : "cast-attack-wait", wait);
		printf("%s %s\n", own ? "cast-own-group" : "cast-attack-group", a.group >= 0 ? m.cell->actors.skeletons[0].groups[a.group].name : "-");
	}
	// 3. The Sound effect's noise: none, 40 points, 130 points (full), a script's (none), ended, and with a new session
	// holding the effect from the start (as a save loaded)
	{
		Room m = room({ "Idle" });
		Session& s = *m.s;
		World& w = s.w;
		auto told = [&](const char* n) { s.updateMagicSound(); printf("%s %.2f\n", n, s.magicSoundVolume); };
		told("sound-none");
		ActiveEffect e{};
		e.effect = EFF_SOUND, e.attribute = e.skill = -1, e.magnitude = 40.0f, e.remaining = 10.0f;
		w.effects.push_back(e);
		told("sound-40");
		w.effects.push_back(e), w.effects.back().magnitude = 90.0f;
		told("sound-130");
		w.effects.clear();
		told("sound-ended");
		w.stats.scriptEffects.push_back({ EFF_SOUND, 50 });
		told("sound-script");
	}
	// 4. Paralyzed: standing with every button down, then sneaking with Sneak let go; and free
	{
		Room m = room({ "Idle" });
		Session& s = *m.s;
		World& w = s.w;
		auto press = [&](bool sneaking, bool sneakHeld) {
			PlayerInput in{};
			in.moveY = 1.0f;
			in.jump = in.attack = in.cast = in.sheathe = in.readyToggle = in.magicToggle = true;
			in.sneak = sneakHeld;
			w.player.sneaking = sneaking;
			s.playerControls(in, false);
			return in;
		};
		auto any = [](const PlayerInput& in) {
			return in.jump || in.attack || in.cast || in.sheathe || in.readyToggle || in.magicToggle ? 1 : 0;
		};
		PlayerInput in = press(false, true);
		printf("free-sneaks %d\nfree-acts %d\n", in.sneak ? 1 : 0, in.readyToggle && in.magicToggle ? 1 : 0);
		ActiveEffect e{};
		e.effect = EFF_PARALYZE, e.attribute = e.skill = -1, e.magnitude = 1.0f, e.remaining = 10.0f;
		w.effects.push_back(e);
		in = press(false, true);
		printf("held-stays-up %d\nheld-acts %d\n", in.sneak ? 0 : 1, any(in));
		in = press(true, false);
		printf("held-stays-down %d\n", in.sneak ? 1 : 0);
	}
	return 0;
}
