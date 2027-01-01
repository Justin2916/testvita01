#include "mwinput/bindings.hpp"

#include <cstdlib>
#include <cstring>

#include "mwinput/inputmanagerimp.hpp"
#include "platform/pad.hpp"

namespace
{
// (the names in settings.txt, and as the player reads them)
const struct { const char* key; const char* name; } kActs[ACT_COUNT] = {
	{ "none", "Nothing" }, { "activate", "Activate" }, { "attack", "Attack / cast" }, { "cast", "Cast at once" }, { "jump", "Jump" },
	{ "weapon", "Ready weapon" }, { "magic", "Ready magic" }, { "sneak", "Sneak" }, { "menu", "Menu" }, { "journal", "Journal" },
	{ "map", "Map" }, { "wheel", "Quick wheel" }, { "nextweapon", "Next weapon" }, { "prevweapon", "Previous weapon" },
	{ "nextspell", "Next spell" }, { "prevspell", "Previous spell" }, { "camera", "Change view" }, { "wait", "Rest / wait" },
	{ "quicksave", "Quick save" },
};
const struct { u32 key; const char* id; const char* name; } kButtons[PAD_COUNT] = {
	{ KEY_A, "cross", "Cross" }, { KEY_B, "circle", "Circle" }, { KEY_Y, "square", "Square" }, { KEY_X, "triangle", "Triangle" },
	{ KEY_L, "l", "L" }, { KEY_R, "r", "R" }, { KEY_DUP, "up", "D-pad up" }, { KEY_DDOWN, "down", "D-pad down" },
	{ KEY_DLEFT, "left", "D-pad left" }, { KEY_DRIGHT, "right", "D-pad right" }, { KEY_SELECT, "select", "Select" },
	{ KEY_ZL, "rearl", "Rear pad, left" }, { KEY_ZR, "rearr", "Rear pad, right" },
};
const struct { const char* name; const char* note; Binding b[PAD_COUNT]; } kPresets[PRESET_COUNT] = {
	{ "OpenMW Vita", "The OpenMW port's buttons",
		{ { ACT_ACTIVATE }, { ACT_MENU, ACT_WAIT }, { ACT_WEAPON }, { ACT_MAGIC }, { ACT_JUMP }, { ACT_ATTACK },
			{ ACT_NEXT_WEAPON, ACT_WHEEL }, { ACT_PREV_WEAPON, ACT_SNEAK }, { ACT_PREV_SPELL }, { ACT_NEXT_SPELL },
			{ ACT_JOURNAL, ACT_CAMERA }, {}, {} } },
	{ "Skyrim", "Sneak and the wheel on the D-pad, magic cast with L",
		{ { ACT_ACTIVATE }, { ACT_MENU, ACT_WAIT }, { ACT_WEAPON }, { ACT_JUMP }, { ACT_CAST }, { ACT_ATTACK },
			{ ACT_WHEEL }, { ACT_SNEAK }, { ACT_PREV_SPELL, ACT_PREV_WEAPON }, { ACT_NEXT_SPELL, ACT_NEXT_WEAPON },
			{ ACT_CAMERA, ACT_JOURNAL }, {}, {} } },
	{ "Rear touch", "The OpenMW port's, with sneak and the wheel on the rear pad",
		{ { ACT_ACTIVATE }, { ACT_MENU, ACT_WAIT }, { ACT_WEAPON }, { ACT_MAGIC }, { ACT_JUMP }, { ACT_ATTACK },
			{ ACT_NEXT_WEAPON }, { ACT_PREV_WEAPON }, { ACT_PREV_SPELL }, { ACT_NEXT_SPELL },
			{ ACT_JOURNAL, ACT_CAMERA }, { ACT_SNEAK }, { ACT_WHEEL } } },
};
const float kHold = 0.30f;                        // a button down this long does its second action

struct ButtonState { float heldFor = 0.0f; bool inMenu = false, fired = false; };
ButtonState s_state[PAD_COUNT];
bool s_sneak = false;
int s_povFrames = 0;

// An action that goes off once
void fire(int act, PlayerInput& in)
{
	switch (act)
	{
	case ACT_ACTIVATE: in.activate = true; break;
	case ACT_CAST: in.cast = true; break;
	case ACT_JUMP: in.jump = true; break;
	case ACT_WEAPON: in.readyToggle = true; break;
	case ACT_MAGIC: in.magicToggle = true; break;
	case ACT_SNEAK: s_sneak = !s_sneak; break;
	case ACT_MENU: in.openMenus = true; break;
	case ACT_JOURNAL: in.openJournal = true; break;
	case ACT_MAP: in.openMap = true; break;
	case ACT_NEXT_WEAPON: in.cycleWeapon = 1; break;
	case ACT_PREV_WEAPON: in.cycleWeapon = -1; break;
	case ACT_NEXT_SPELL: in.cycleSpell = 1; break;
	case ACT_PREV_SPELL: in.cycleSpell = -1; break;
	case ACT_CAMERA: s_povFrames = 2; break;
	case ACT_WAIT: in.rest = true; break;
	case ACT_QUICKSAVE: in.quickSave = true; break;
	default: break;
	}
}
}

Binding g_bindings[PAD_COUNT] = {
	{ ACT_ACTIVATE }, { ACT_MENU, ACT_WAIT }, { ACT_WEAPON }, { ACT_MAGIC }, { ACT_JUMP }, { ACT_ATTACK },
	{ ACT_NEXT_WEAPON, ACT_WHEEL }, { ACT_PREV_WEAPON, ACT_SNEAK }, { ACT_PREV_SPELL }, { ACT_NEXT_SPELL },
	{ ACT_JOURNAL, ACT_CAMERA }, {}, {} };

const char* actName(int act) { return act >= 0 && act < ACT_COUNT ? kActs[act].name : ""; }
const char* padButtonName(int b) { return b >= 0 && b < PAD_COUNT ? kButtons[b].name : ""; }
bool actWantsHold(int act) { return act == ACT_ATTACK || act == ACT_JUMP; }
bool actHoldReserved(int act) { return act == ACT_ACTIVATE; }
// The player's own layout, kept whichever layout is in use
static Binding s_custom[PAD_COUNT];
static bool s_hasCustom = false;

const char* presetName(int p) { return p >= 0 && p < PRESET_COUNT ? kPresets[p].name : "Your own"; }
const char* presetNote(int p)
{
	return p >= 0 && p < PRESET_COUNT ? kPresets[p].note : p == LAYOUT_CUSTOM ? "Your own buttons: kept while you look at the others"
		: "Changed from a layout";
}

void usePreset(int p)
{
	if (p >= 0 && p < PRESET_COUNT)
		memcpy(g_bindings, kPresets[p].b, sizeof(g_bindings));
	else if (p == LAYOUT_CUSTOM && s_hasCustom)
		memcpy(g_bindings, s_custom, sizeof(g_bindings));
}

int presetInUse()
{
	for (int p = 0; p < PRESET_COUNT; p++)
		if (memcmp(g_bindings, kPresets[p].b, sizeof(g_bindings)) == 0)
			return p;
	if (s_hasCustom && memcmp(g_bindings, s_custom, sizeof(g_bindings)) == 0)
		return LAYOUT_CUSTOM;
	return -1;
}

int layoutCount() { return PRESET_COUNT + (s_hasCustom ? 1 : 0); }

void keepCustomLayout()
{
	memcpy(s_custom, g_bindings, sizeof(s_custom));
	s_hasCustom = true;
}

void bindingsLoaded()
{
	if (!s_hasCustom && presetInUse() < 0)
		keepCustomLayout();
}

bool bindingsRead(const char* line)
{
	// (custom.<button>=: the player's own layout; button.<button>=: the buttons in use)
	const bool custom = strncmp(line, "custom.", 7) == 0;
	if (strncmp(line, "button.", 7) != 0 && !custom)
		return false;
	Binding* into = custom ? s_custom : g_bindings;
	if (custom)
		s_hasCustom = true;
	const char* eq = strchr(line, '=');
	const char* comma = eq ? strchr(eq, ',') : nullptr;
	if (!comma)
		return true;
	auto act = [](const char* s, size_t n) {
		for (int a = 0; a < ACT_COUNT; a++)
			if (strlen(kActs[a].key) == n && strncmp(kActs[a].key, s, n) == 0)
				return a;
		return (int)ACT_NONE;
	};
	for (int b = 0; b < PAD_COUNT; b++)
		if (strlen(kButtons[b].id) == (size_t)(eq - line - 7) && strncmp(kButtons[b].id, line + 7, eq - line - 7) == 0)
			into[b] = { (u8)act(eq + 1, comma - eq - 1), (u8)act(comma + 1, strcspn(comma + 1, "\r\n")) };
	return true;
}

std::string bindingsWrite()
{
	std::string s;
	for (int b = 0; b < PAD_COUNT; b++)
		s += std::string("button.") + kButtons[b].id + "=" + kActs[g_bindings[b].tap].key + "," + kActs[g_bindings[b].hold].key + "\n";
	for (int b = 0; s_hasCustom && b < PAD_COUNT; b++)
		s += std::string("custom.") + kButtons[b].id + "=" + kActs[s_custom[b].tap].key + "," + kActs[s_custom[b].hold].key + "\n";
	return s;
}

int buttonFor(int act, bool* held)
{
	for (int pass = 0; pass < 2; pass++)
		for (int b = 0; b < PAD_COUNT; b++)
			if ((pass ? g_bindings[b].hold : g_bindings[b].tap) == act)
			{
				if (held)
					*held = pass == 1;
				return b;
			}
	return PAD_COUNT;
}

void bindingsInput(PlayerInput& in, u32 held, u32 down, u32 up, float dt)
{
	for (int b = 0; b < PAD_COUNT; b++)
	{
		const u32 key = kButtons[b].key;
		const Binding& bind = g_bindings[b];
		ButtonState& st = s_state[b];
		// (the wheel comes up sooner: a thumb goes to the stick at once)
		const float hold = bind.hold == ACT_WHEEL ? 0.18f : kHold;
		if (down & key)
		{
			st = ButtonState();
			// (a button pressed in a menu is the menu's until it is let go: the Circle that closed it opens nothing)
			st.inMenu = g_menuForInput;
		}
		if (st.inMenu)
		{
			if (!(held & key))
				st.inMenu = false;
			continue;
		}
		if (held & key)
			st.heldFor += dt;
		// those that last as long as their button
		if (held & key)
		{
			if (bind.tap == ACT_ATTACK)
				in.attack = true;
			if (bind.tap == ACT_JUMP)
				in.up = true;                        // (swimming up, levitating)
			if (bind.tap == ACT_WHEEL || (bind.hold == ACT_WHEEL && st.heldFor >= hold))
				in.wheel = true;
		}
		if (bind.hold == ACT_NONE || actWantsHold(bind.tap) || actHoldReserved(bind.tap))
		{
			if (down & key)
				fire(bind.tap, in);
		}
		else if ((held & key) && st.heldFor >= hold && !st.fired)
		{
			st.fired = true;
			fire(bind.hold, in);
		}
		else if ((up & key) && !st.fired && st.heldFor < hold)
			fire(bind.tap, in);
	}
	in.sneak = s_sneak;
	// (Session::povUpdate switches the view when its button is let go soon after the press)
	in.togglePov = s_povFrames == 2;
	in.povHeld = s_povFrames == 2;
	if (s_povFrames > 0)
		s_povFrames--;
}

u32 padKey(int button)
{
	return button >= 0 && button < PAD_COUNT ? kButtons[button].key : 0;
}
