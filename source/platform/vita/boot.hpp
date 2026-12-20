#pragma once

// The Vita set up for the game before anything else runs: which thread is the main one, the clocks, the main thread on
// the first core
void vitaBoot();
// The game's quit: the process ends (the Vita has no "return to the menu" of its own)
void vitaQuit(int code);
