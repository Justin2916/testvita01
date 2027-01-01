#pragma once

// Vita-Wind's own look: its name, its colours and the pieces its screens are made of. What is drawn with these goes on the
// canvas: the Vita's whole display, 960 x 544 (legacy/citro2d.h C2D_Canvas). The font, the icons and the title's picture
// are Morrowind's, from the player's game
#include "platform/sys.hpp"
#include <citro2d.h>
#include <string>
#include <vector>

#include "mwgui/widgets.hpp"

namespace Brand
{
static const char* const kName = "Vita-Wind";
static const float kW = 960.0f, kH = 544.0f;       // the canvas
static const float kMargin = 24.0f;                // nothing is laid out nearer the screen's edge

// Morrowind's golds on near black: Night under things, Bronze where the focus lies, Gold for what can be chosen, Bone for
// what is read, Ash for what can't be had or matters less
static const u32 kNight = C2D_Color32(12, 10, 8, 255), kBronze = C2D_Color32(140, 92, 38, 255), kGold = C2D_Color32(212, 172, 102, 255),
	kBone = C2D_Color32(238, 222, 190, 255), kAsh = C2D_Color32(150, 138, 116, 255);
// A colour with another alpha, 0 to 1
inline u32 fade(u32 c, float a) { return (c & 0x00FFFFFF) | (u32)(a < 0 ? 0 : a > 1 ? 255 : a * 255.0f + 0.5f) << 24; }

// Morrowind's own title picture over the whole canvas, darkened by dim (0 to 1); plain night without the game's data
void backdrop(float dim = 0.0f);

// Text with a soft shadow: what lies over the world. align: -1 left of x on, 0 centred on it, 1 ending there
void text(float x, float y, float scale, u32 color, const std::string& s, int align = -1);
// Text cut to fit room (pixels at that scale) with "..." after it (UI_QUALITY.md)
std::string fitted(const std::string& s, float scale, float room);
// A dark plate text or bars sit on
void plate(float x, float y, float w, float h, float a = 0.62f);
// One more hint after hints()'s, for the Select button ("SELECT  Search"); true when it is tapped
bool selectHint(const std::string& what);
// A choice in a list or a menu: its words, and while it has the focus a bronze stroke under them. True: tapped
bool choice(float x, float y, float w, float h, const std::string& label, const std::string& note, bool focused, bool enabled = true);

// The Vita's buttons, drawn: in hints instead of their names
enum Button { CROSS, CIRCLE, SQUARE, TRIANGLE };
void button(Button b, float cx, float cy, float r);
// A button and what it does; returns where the next one starts
float hint(Button b, float x, float y, const std::string& what);

// ---- a full-screen menu: the world dimmed behind it, its tabs across the top (L and R), what it lists at the left, what is
// known of the one chosen at the right, the buttons along the foot
static const float kTop = 80.0f, kFoot = 492.0f;   // between the tabs and the hints

// A window without tabs: the world dimmed, its title at the top left, a note (the gold) at the right
void heading(const std::string& title, const std::string& note);
// The tabs; returns the one L, R or a touch went to, or -1
int tabs(const std::vector<std::string>& names, int at);
// A row of filters under them. `focused`: the D-pad is on the row (left / right go along it). Returns the one now chosen
int filters(const std::vector<std::string>& names, int at, float x, float y, float w, bool focused);
// A question over everything, with two answers: Cross (or a touch) for yes, Circle for no. 1 yes, 0 no, -1 not yet
// (mwgui/menus.cpp: the game's menus and the title's Load game ask with it)
int confirm(const std::string& question, const std::string& yes, const std::string& no);
struct Hint { Button b; std::string what; };
void hints(const std::vector<Hint>& list, const std::string& right = "");

// A list. mark: a gold dot before the row (the spell that is ready); note: smaller, at the right
struct Row { std::string text, note; int icon = -1; bool mark = false, dim = false; std::string sub; };   // sub: a dim line under the text
// Both: the D-pad moves while keys is set; up from the first row sets *above (the filters take the focus). Returns the one
// chosen: Cross on it, or a touch on the one already selected (a first touch selects)
int rows(UiList& list, float x, float y, float w, float h, float rowH, const std::vector<Row>& items, bool keys, bool* above = nullptr);
int grid(UiGrid& g, float x, float y, float w, float h, float cell, const std::vector<UiGridItem>& items, bool keys,
	bool* above = nullptr);
// The thin bar at the right of something longer than its place
void scrollbar(float x, float y, float h, float scroll, float content);
}
