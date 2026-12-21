#pragma once

// Morrowind's own sounds (Data Files: components/vfs) decoded to 16-bit PCM, as the game ships them: WAV (PCM, 8 or
// 16-bit; Morrowind's are 16-bit mono at 22 kHz, a few at 44 or 11) and MP3 (the voices and the music, through minimp3).
// The 3DS build read the converter's DSP-ADPCM instead; the Vita decodes these itself, the music a piece at a time on
// its way to the mixer (mwsound/mixer.hpp). Shared by the Vita and the PC test build.
#include <string>
#include <vector>

#include "platform/sys.hpp"

struct PcmSound
{
	std::vector<s16> pcm;            // the channels interleaved
	u32 frames = 0, rate = 0, channels = 0;
};

// The whole file, by what it starts with (RIFF / WAVE, else MP3). mono: the channels averaged into one (effects and
// voices: the mixer pans them). False, with a reason in error: a format it doesn't read, or nothing decodable in it
bool soundDecode(const u8* data, size_t size, bool mono, PcmSound& out, std::string* error = nullptr);

// How long a sound is, in seconds, from its file's first bytes and whole size, without decoding it: a WAV's exactly, an MP3's
// by its first frame's bit rate (Morrowind's are of one rate throughout). 0: neither
float soundSeconds(const u8* head, size_t headSize, size_t fileSize);

// A long sound decoded a piece at a time (the music), from the file's bytes, which it keeps
class SoundStream
{
public:
	SoundStream();
	~SoundStream();
	SoundStream(const SoundStream&) = delete;
	SoundStream& operator=(const SoundStream&) = delete;

	bool open(std::vector<u8>&& file, std::string* error = nullptr);
	void close();
	bool isOpen() const;
	u32 rate() const;
	u32 channels() const;
	// Up to maxFrames frames into out (the channels interleaved); fewer only at the end, 0 when it is over
	u32 read(s16* out, u32 maxFrames);

private:
	struct Impl;
	Impl* m;
};
