#pragma once

// The game was laid out for two screens. The Vita's one shows the world whole, and the bottom screen's picture as a panel
// over it, where touches are read (platform/pad.hpp). Three ways to lay them out:
//   TITLE: the title and loading screens: the top screen's picture whole, the panel large, low in the middle
//   PLAY: the HUD made for the display (Session::drawPlayHud), on the canvas; touches in its pixels
//   MENU: the top screen's texts (an item's details, a page) on the left, the panel (the menu) on the right
#ifdef __vita__
static const bool kOneScreen = true;         // nothing is kept on the bottom screen between frames: it is drawn each frame
#else
// (the PC test build has the two screens its scripted taps are written for; VITAWIND_ONE_SCREEN=1 gives it the Vita's one,
// so the menus made for that can be driven and looked at there)
#include <cstdlib>
inline const bool kOneScreen = getenv("VITAWIND_ONE_SCREEN") != nullptr;
#endif
struct DisplayRect { float x, y, w, h; };     // in the display's pixels (960 x 544)
enum DisplayLayout { DISPLAY_TITLE, DISPLAY_PLAY, DISPLAY_MENU };
void displayLayout(DisplayLayout l);
DisplayRect displayPanel();
DisplayRect displayTouchUnits();               // what a touch on the panel is measured in: w x h (320 x 240, or the canvas's pixels)
DisplayRect displayTop();                     // where the top screen's 2D goes (its world always fills the display)
// The panel's pieces kept as they are built (on, then off after the last one), and drawn again without building them.
// false: nothing kept to draw
void displayPanelRecord(bool on);
bool displayPanelReplay();

// The diagnostic screen: when GXM can't start, the Vita shows what the game is doing as text, drawn by
// the CPU straight into the display's buffers (no GPU, no shaders). A heading, the frame rate and the frame's work, and
// the log's latest lines (components/debug/debuglog.hpp logRecent). It stays as the screen for a start that fails
// before the renderer is up. The PC test build has none.
bool diagInit();
// Once a frame, as it ends: redrawn a few times a second, then waits for the display's next refresh (60 Hz)
void diagFrame();
void diagExit();
// With the game on screen: a line over it (frame rate, the frame's work, memory), on with Options > Game > Performance
void diagOverlay();
// The CPU's own work in a frame is what passes between a start and the next stop (the waits for the GPU and the display
// lie outside); diagFrameDone closes the frame's count
void diagWorkStart();
void diagWorkStop();
void diagFrameDone(bool shown);
// The frame's own work, in ms (the engine's measure, before the wait), shown in the heading
void diagNoteWork(float ms);
