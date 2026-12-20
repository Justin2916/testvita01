#pragma once

// The software mixer: the 3DS's DSP did this work in hardware. Channels each play a queue of buffers (PCM16 mono or
// stereo, or the 3DS converter's DSP-ADPCM: tools/convert/dspadpcm.py) at their own rate and left / right volume, mixed
// to 16-bit stereo.
// The Vita runs mixerRender on its own core (platform/vita/audioout.cpp); the PC test build once a frame into a WAV
// (tools/test/native/native_stubs.cpp). Every call takes the mixer's lock: the main thread and the mixing thread both
// use it.
#include "platform/sys.hpp"

static const int kMixChannels = 24;
static const int kMixQueue = 68;              // buffers queued on a channel at once

enum MixFormat
{
	MIX_PCM16,                     // mono
	MIX_PCM16_STEREO,              // left, right interleaved (the music, as Morrowind ships it); nsamples counts frames
	MIX_ADPCM,
};

// A buffer's state, as the mixer moves it along (it writes status: read it, never write it, while queued)
enum MixStatus : u8
{
	MIXBUF_FREE,
	MIXBUF_QUEUED,
	MIXBUF_PLAYING,
	MIXBUF_DONE,
};

// DSP-ADPCM's state at a buffer's start: the first frame's header and the two samples before it
struct MixAdpcmStart
{
	u16 index;
	s16 history0, history1;
};

struct MixBuffer
{
	const void* data;
	u32 nsamples;
	MixAdpcmStart* adpcm;          // (ADPCM: the decoder's start; nullptr carries on from the buffer before)
	bool looping;
	volatile u8 status;            // MixStatus
};

void mixerInit();
void mixerReset(int ch);                       // stops it: its buffers DONE, its settings back to the start
void mixerSetRate(int ch, float hz);
void mixerSetFormat(int ch, MixFormat f);
void mixerSetAdpcmCoefs(int ch, const u16 coefs[16]);
void mixerSetVolume(int ch, float left, float right);
// Queues b at the end of the channel's list. False: the list is full (b is then DONE)
bool mixerQueue(int ch, MixBuffer* b);
u32 mixerPosition(int ch);                     // the sample the playing buffer is at
// frames of 16-bit stereo at outRate into out, everything playing moved along by them
void mixerRender(s16* out, int frames, int outRate);
// The PC test build when it records no sound: a buffer is finished the moment it is queued (the scripted runs' timing,
// as they have always run). Never on the console
void mixerSetInstant(bool on);
