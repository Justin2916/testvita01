#pragma once

// (#38) Note this moment (TESTING.md): the game menu's "Note this moment" takes, from the next frame shown without the
// menu, a half-size picture of the screen and a text file of where you are, who is near and how each stands, the picture
// settings, the last 10 s of frame times and the log's last 64 lines, into ux0:data/vitawind/notes/ (Pack logs takes
// them). Then the system keyboard asks what you noticed (optional). Pictures stop past 50 MB of notes; the text goes on
struct Session;

void noteAsk();                   // the game menu's item
void noteTick(Session& s);        // each frame: takes the note once the menu is gone
