#pragma once

// The Vita's controls: what each button does, tapped or held, chosen in Options > Buttons and kept in settings.txt. The
// sticks move and look, START is always the game menu. The default is the OpenMW Vita port's layout, with what it had on
// the touch screen on held buttons instead
#include "platform/sys.hpp"
#include <string>

struct PlayerInput;

enum Act : u8
{
	ACT_NONE, ACT_ACTIVATE, ACT_ATTACK, ACT_CAST, ACT_JUMP, ACT_WEAPON, ACT_MAGIC, ACT_SNEAK, ACT_MENU, ACT_JOURNAL, ACT_MAP,
	ACT_WHEEL, ACT_NEXT_WEAPON, ACT_PREV_WEAPON, ACT_NEXT_SPELL, ACT_PREV_SPELL, ACT_CAMERA, ACT_WAIT, ACT_QUICKSAVE, ACT_COUNT
};
enum PadButton : u8
{
	PAD_CROSS, PAD_CIRCLE, PAD_SQUARE, PAD_TRIANGLE, PAD_L, PAD_R, PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_SELECT,
	PAD_REAR_L, PAD_REAR_R, PAD_COUNT
};
struct Binding { u8 tap = ACT_NONE, hold = ACT_NONE; };

extern Binding g_bindings[PAD_COUNT];

const char* actName(int act);                    // "Ready weapon"
const char* padButtonName(int button);           // "D-pad up"
// Attacking goes on while its button is down and jumping rises while it is: these take a button whole, no second action on it
bool actWantsHold(int act);

enum { PRESET_OPENMW, PRESET_SKYRIM, PRESET_REAR, PRESET_COUNT };
const char* presetName(int preset);
const char* presetNote(int preset);
void usePreset(int preset);
int presetInUse();                               // -1: the player's own

// One of settings.txt's lines ("button.cross=activate,none"); false: not one of these
bool bindingsRead(const char* line);
std::string bindingsWrite();

// The buttons as the player's input this frame, in a menu or in play. The caller reads the sticks
void bindingsInput(PlayerInput& in, u32 held, u32 down, u32 up, float dt);
// The button an action is on, for hints: PAD_COUNT, none. held: it is the button's second action
int buttonFor(int act, bool* held = nullptr);
