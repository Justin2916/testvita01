#pragma once

// The sound output: a thread of its own that asks the mixer (mwsound/mixer.hpp) for each block the hardware takes.
// The PC test build has none (it mixes a frame's worth into a WAV as each frame ends)
bool audioOutStart();               // false: no output (the game goes on silent)
void audioOutStop();
