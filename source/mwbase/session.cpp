#include <algorithm>
#include "platform/display.hpp"
#include "platform/pad.hpp"
#include "mwmechanics/magiceffects.hpp"
#include <array>
#include <functional>
#include <sys/stat.h>
#include <tex3ds.h>
#include <citro2d.h>
#include "mwscript/scriptstore.hpp"
#include "mwbase/session.hpp"
#include "components/debug/profile.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "mwsound/soundmanagerimp.hpp"
#include "platform/linear.hpp"
#include "components/debug/debuglog.hpp"
#include <malloc.h>
#include "mwbase/sessionhelpers.hpp"

u64 g_soundPartTicks[SOUND_PART_COUNT] = {};     // (#42, measurement: sessiontypes.hpp)


void Session::shutdown()
{
	// (each part marked and timed: the quit and a save's load run this)
	u64 t0 = sysTimeMs();
	MARK("shutdown: sounds");
	if (waterChannel >= 0)
		audioStop(waterChannel);
	waterChannel = -1;
	if (magicSoundChannel >= 0)
		audioStop(magicSoundChannel);
	magicSoundChannel = -1;
	for (auto& r : w.refs)
		if (r.voiceChannel >= 0)
			audioStop(r.voiceChannel);
	MARK("shutdown: hands and body");
	vm.free(w);
	body.free(w);
	u64 t1 = sysTimeMs();
	MARK("shutdown: cells");
	skyTexStop();
	w.freeAll();
	u64 t2 = sysTimeMs();
	// what outlives a session in globals: freed now, before a loaded save's session reads its own (the
	// skeletons and sounds of two sessions at once ran out of memory loading a save). The distant land
	// stays: the next session reuses it (distantLoad), its ~20 MB read being the hard part of a reload.
	MARK("shutdown: skeletons and sounds");
	skeletonsFree();
	audioCacheClear();
	u64 t3 = sysTimeMs();
	MARK("shutdown: game data");
	w.keepGame();
	u64 t4 = sysTimeMs();
	MARK("shutdown: map");
	if (mapThread)
	{
		sysThreadJoin(mapThread, -1);
		sysThreadFree(mapThread);
		mapThread = nullptr;
		if (mapReadOk)
		{
			LinearGuard guard;
			C3D_TexDelete(&mapTex);
		}
	}
	if (mapLoaded)
	{
		LinearGuard guard;
		deferredTexDelete(&mapTex);
		mapLoaded = false;
	}
	freeMapTiles();
	logf("shutdown: %llu ms (sounds, hands and body %llu, cells %llu, skeletons and sounds %llu, game data %llu, map %llu)",
		sysTimeMs() - t0, t1 - t0, t2 - t1, t3 - t2, t4 - t3, sysTimeMs() - t4);
}

// Per-frame time of each part of the update, summed until main logs them once a second; the hot paths' call counts
// beside them (components/debug/profile.hpp)
float g_profParts[PROF_COUNT];
float g_profSaveMs = 0.0f;
int g_profCalls[PCALL_COUNT];

bool cadenceOn(int which)
{
	static int off = -1;
	if (off < 0)
	{
		const char* e = getenv("VITAWIND_NOCADENCE");
		off = e ? atoi(e) : 0;
	}
	// The cadences that move when a person reacts (a sighting, a greeting a few frames later) are the slow CPU's: a fast
	// one keeps every frame, and the scripted questlines keep their timing. The floor walk and the monitor gate change
	// nothing a person does
	if (!g_profile.slowCpu && which != CAD_FLOOR && which != CAD_MONITOR)
		return false;
	return !(off & which);
}


// The menus that stop the world (OpenMW: a GUI mode stops the simulation). Talk, barter and the other
// services with an NPC don't (he keeps moving, as in Morrowind), nor do rest, travel, death or creation.
bool Session::worldPaused() const
{
	if (wheelOpen)
		return true;
	if (dlg.open)
		return false;
	switch (screen)
	{
	case SCR_INVENTORY: case SCR_MAGIC: case SCR_SPELLS: case SCR_STATS: case SCR_MAP: case SCR_JOURNAL:
	case SCR_SAVES: case SCR_OPTIONS: case SCR_AUDIO: case SCR_CONTROLS: case SCR_DISPLAY: case SCR_LOOK: case SCR_TESTING: case SCR_CONSOLE: case SCR_GAMEMENU: case SCR_BOOK: case SCR_CONTAINER:
		return true;
	default:
		return false;
	}
}

void Session::update(const PlayerInput& inRaw, float dt)
{
	// Gyro aim's calibration, as it went (main's gyroInput)
	extern int g_gyroCalNotice;
	if (g_gyroCalNotice)
	{
		notify(g_gyroCalNotice > 0 ? "Gyro calibrated." : "The Vita moved, so the gyro wasn't calibrated: lay it down and try again.");
		g_gyroCalNotice = 0;
	}
	u64 t = profTick();
	MARK("world update");
	w.pcWeaponDrawn = weaponDrawn;
	w.update(dt);
	profAdd(PROF_WORLD, t);
	updateWindows();
	// Every few seconds: cells the player left far behind give their objects' memory back
	if ((evictTimer -= dt) <= 0.0f)
	{
		evictTimer = 5.0f;
		evictFarCells();
		// An Old 3DS lets go of the animation skeletons no loaded actor uses (they are read again when met)
		if (g_profile.cleanAtDoors && !w.streamJob)
			trimSkeletons();
		// ... and the string pool takes its next block now, while the heap is tidy, not mid-parse
		if (g_profile.cleanAtDoors)
			Atom::prefill();
		updateCorprus();
	}

	// A worn item's effect wholly resisted as it went on says so, one notice an effect (OpenMW's applyMagicEffect)
	for (; w.wornResisted > 0; w.wornResisted--)
		notify(w.game.gmst("smagicpcresisted", "You resisted the effects of the spell."));
	// Blind is black over the view and nothing else: it says so, and what did it (the Boots of Blinding Speed look like a
	// broken game otherwise)
	if (const int blind = kOneScreen ? blindView() : 0; blind != blindWas)
	{
		if (blind > blindWas && blind >= 25)
		{
			std::string by;
			for (auto& it : w.inventory)
				if (const SpellDef* en = it.equipped ? w.enchantmentOf(it) : nullptr)
					if (en->type == ENCH_CONSTANT)
						for (auto& e : en->effects)
							if (const Object* o = e.effect == EFF_BLIND ? w.game.object(it) : nullptr)
								by = " by " + o->name.str();
			notify("You are blinded" + by + ".");
		}
		blindWas = blind;
	}

	openPendingMenu();
	startJailIfReady();
	profAddOther(PROF_O_SCREENS, t);

	bool menu = menuOpen() || wantName;
	PlayerInput in = inRaw;
	if (vitaControls() && updateWheel(in, menu))
	{
		const bool sneaking = in.sneak;
		in = PlayerInput();
		in.quick = -1;
		in.sneak = sneaking;
	}
	// Place: only walking and looking get through; its own buttons turn, set down and cancel
	if (updatePlacing(menu, dt))
	{
		PlayerInput keep = PlayerInput();
		keep.moveX = in.moveX, keep.moveY = in.moveY, keep.lookX = in.lookX, keep.lookY = in.lookY;
		keep.fast = in.fast, keep.sneak = in.sneak, keep.up = in.up, keep.down = in.down;
		keep.gyroYaw = in.gyroYaw, keep.gyroPitch = in.gyroPitch, keep.stylusYaw = in.stylusYaw, keep.stylusPitch = in.stylusPitch;
		keep.jump = keep.attack = keep.sheathe = keep.readyToggle = keep.cast = false;
		keep.quick = -1;
		in = keep;
	}
	playerControls(in, menu);
	povUpdate(in, menu, dt);
	// Classic: B opens the menus (the inventory first, as Morrowind's B), SELECT the rest menu
	if (in.openMenus && !menu && !playerDead && (w.menusEnabled & MENU_INVENTORY))
	{
		// (the B that opens the menus isn't also the inventory's B, which closes it)
		uiConsume(KEY_B);
		openScreen(SCR_INVENTORY);
	}
	else if (in.rest && !menu && !playerDead && restEnabled())
		openRest(false);
	// The Vita's own buttons (mwinput/bindings.hpp); a menu opened by one isn't also closed or answered by its press
	else if (in.openJournal && !menu && !playerDead && !w.journal.empty())
	{
		uiConsume(~0u);
		openScreen(SCR_JOURNAL);
	}
	else if (in.openMap && !menu && !playerDead && !w.game.map.file.empty() && ((w.menusEnabled & MENU_MAP) || !w.game.chargen))
	{
		uiConsume(~0u);
		openScreen(SCR_MAP);
	}
	else if (in.quickSave && !menu && !playerDead && pendingMenus.empty())
	{
		// (written by the writer thread while play goes on, as the door's autosave: it says so itself when done)
		autosave();
	}
	profAddOther(PROF_O_CONTROLS, t);
	playerMove(in, dt, t);

	// The converted land ends at the walkable bounds
	Cell& here = w.here();
	if (here.bounded() && !w.player.flying)
	{
		const float margin = 64.0f;
		float* f = w.player.feet;
		float cx = fmaxf(here.bounds[0] + margin, fminf(f[0], here.bounds[2] - margin));
		float cy = fmaxf(here.bounds[1] + margin, fminf(f[1], here.bounds[3] - margin));
		if (cx != f[0] || cy != f[1])
		{
			f[0] = cx;
			f[1] = cy;
			if (w.time > boundsNoteUntil)
			{
				notify("The land beyond here is not converted yet.");
				boundsNoteUntil = w.time + 8.0f;
			}
		}
	}
	// Outdoors: follow the player into other grid cells, loading one missing neighbour per frame
	profAddOther(PROF_O_CONTROLS, t);
	w.streamExterior(false);
	w.retryMissingTextures(dt);
	// (the responses a talk read back from the card go again once it is over)
	if (!dlg.open)
		topicsRelease();
	scriptsTick();
	profAdd(PROF_STREAM, t);

	aimAndActivate(in, menu);

	profAddOther(PROF_O_AIM, t);
	MARK("combat");
	combatUpdate(in, dt, menu);
	profAdd(PROF_AI, t);
	viewModelUpdate(in, dt);
	profAddOther(PROF_O_VIEWMODEL, t);
	MARK("gravity");
	actorGravity(dt);
	profAddOther(PROF_O_GRAVITY, t);
	MARK("effects");
	updateEffects(dt);
	rechargeItems(dt);
	castUpdate(dt);
	// (a cast, like a blow, plays out before the next: OpenMW has one spellcast animation at a time)
	// (magic raised: the attack button casts, once a press, as Morrowind's Ready Magic then Use)
	bool castNow = in.cast || (spellReadied && in.attack && !castHeld);
	castHeld = in.attack;
	if (castNow && !menu && w.controlsEnabled && !playerDead && w.magicEnabled && vm.action != VM_CAST && vm.action != VM_FOLLOW
		&& !castBusy())
	{
		// (a werewolf casts nothing, nor uses quick keys: OpenMW's HUD refuses magic and items in wolf form)
		if (!werewolfRefused())
			castSpell();
	}
	if (in.quick >= 0 && !menu && w.controlsEnabled && !playerDead && !werewolfRefused())
		useQuickKey(in.quick);
	// Classic: X or Y held with L / R steps through the weapons or the spells (OpenMW's Next / Previous Weapon and Spell)
	if (in.cycleWeapon && !menu && w.controlsEnabled && !playerDead)
		cycleWeapon(in.cycleWeapon);
	if (in.cycleSpell && !menu && w.controlsEnabled && !playerDead)
		cycleSpell(in.cycleSpell);
	profAddOther(PROF_O_EFFECTS, t);
	MARK("scripts");
	w.unsetUnwornEquip();
	scriptsRun(w, *this, dt);
	if (w.pcTraveling > 0 && travelCell < 0)
		w.pcTraveling--;
	if (w.pcInJail > 0)
		w.pcInJail--;
	profAdd(PROF_SCRIPTS, t);
	if (!menuOpen())
	{
		MARK("monitors");
		monitorActors(dt);
		MARK("greetings");
		greetings(dt);
	}
	profAdd(PROF_GREET, t);

	// (#42, measurement: the sounds' parts, "profile sound:" each second; #41's sound was 1.4 ms a frame, its parts unknown)
	u64 soundAt = sysTick();
	auto soundPart = [&](int k) {
		const u64 now = sysTick();
		g_soundPartTicks[k] += now - soundAt;
		soundAt = now;
	};
	settleVoices();
	updateMouths(dt);
	soundPart(SOUND_PART_VOICES);

	updateFootsteps(in, menu, dt);
	soundPart(SOUND_PART_STEPS);
	updateAnimationSounds();
	soundPart(SOUND_PART_ANIM);
	updateObjectSoundKeys();
	updateIdleSounds();
	soundPart(SOUND_PART_IDLE);
	if (w.werewolfJustChanged)
	{
		w.werewolfJustChanged = false;
		werewolfWitnesses();
	}

	// (the loops' mixes every third frame: a lookup by name and trig per loop, and the ear can't tell)
	if (w.frame % 3 == 0 || !cadenceOn(CAD_LOOPS))
	{
		soundAt = sysTick();
		updateAmbience();
		updateLoopSounds();
		updateMagicSound();
		soundPart(SOUND_PART_LOOPS);
	}
	soundAt = sysTick();
	updateWeatherEffects(dt);
	updateMusic(dt);
	soundPart(SOUND_PART_WEATHER);
	profAdd(PROF_SOUND, t);
	// (the tail's parts, told when they add up to a long frame: 588 ms of one as the player came out into Vivec)
	u64 tailAt = sysTick();
	float tailMs[6] = {};
	auto tailPart = [&](int k) {
		const u64 now = sysTick();
		tailMs[k] = (float)(now - tailAt) * 1000.0f / kSysTickHz;
		tailAt = now;
	};
	updateSky();
	tailPart(0);
	updateDress(dt);
	tailPart(1);
	profAdd(PROF_TAIL, t);
	soundAt = sysTick();
	updateRegionSounds(dt);
	soundPart(SOUND_PART_REGION);
	profAdd(PROF_SOUND, t);
	tailAt = sysTick();
	burnHeldLight(dt);
	updateLights();
	tailPart(2);
	ageVfx(dt);
	tailPart(3);
	if (!playerDead && w.stats.health <= 0.0f)
		playerDies();
	updateFadeAndNotes(dt);
	tailPart(4);
	profAdd(PROF_TAIL, t);
	if (tailMs[0] + tailMs[1] + tailMs[2] + tailMs[3] + tailMs[4] > 50.0f)
		logf("slow tail: sky %.1f dress %.1f lights %.1f vfx %.1f fade and notes %.1f ms", tailMs[0], tailMs[1], tailMs[2],
			tailMs[3], tailMs[4]);
	soundAt = sysTick();
	audioUpdate();
	soundPart(SOUND_PART_MIXER);
	profAdd(PROF_SOUND, t);
}
