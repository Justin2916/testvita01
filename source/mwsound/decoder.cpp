#include "mwsound/decoder.hpp"

#include <cstring>

#define MINIMP3_IMPLEMENTATION
#include "extern/minimp3/minimp3.h"

namespace
{
u32 le32(const u8* p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
}

u16 le16(const u8* p)
{
	return (u16)(p[0] | (p[1] << 8));
}

bool fail(std::string* error, const char* why)
{
	if (error)
		*error = why;
	return false;
}

bool isWav(const u8* d, size_t size)
{
	return size >= 12 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WAVE", 4) == 0;
}

// A WAV's format and where its samples are
struct WavInfo
{
	u32 channels = 0, rate = 0, bits = 0;
	const u8* data = nullptr;
	size_t bytes = 0;
};

bool parseWav(const u8* d, size_t size, WavInfo& w, std::string* error)
{
	bool fmt = false;
	size_t at = 12;
	while (at + 8 <= size)
	{
		u32 len = le32(d + at + 4);
		const u8* body = d + at + 8;
		size_t avail = size - (at + 8);
		if (memcmp(d + at, "fmt ", 4) == 0 && len >= 16 && avail >= 16)
		{
			if (le16(body) != 1)
				return fail(error, "WAV: not PCM");
			w.channels = le16(body + 2);
			w.rate = le32(body + 4);
			w.bits = le16(body + 14);
			fmt = true;
		}
		else if (memcmp(d + at, "data", 4) == 0)
		{
			w.data = body;
			w.bytes = len < avail ? len : avail;       // (a data chunk that claims more than the file has: what is there)
			break;
		}
		at += 8 + (size_t)len + (len & 1);
	}
	if (!fmt || !w.data)
		return fail(error, "WAV: no format or no samples");
	if ((w.bits != 8 && w.bits != 16) || w.channels < 1 || w.channels > 2 || w.rate == 0)
		return fail(error, "WAV: a format it doesn't read");
	return true;
}

// WAV's samples as s16: 16-bit little-endian as they are, 8-bit unsigned centred
void wavSamples(const WavInfo& w, size_t first, size_t count, s16* out)
{
	if (w.bits == 16)
		for (size_t i = 0; i < count; i++)
			out[i] = (s16)le16(w.data + (first + i) * 2);
	else
		for (size_t i = 0; i < count; i++)
			out[i] = (s16)((w.data[first + i] - 128) << 8);
}

// Past an ID3v2 tag at the start (its size in four 7-bit bytes, ten more with a footer)
size_t skipId3(const u8* d, size_t size)
{
	if (size < 10 || memcmp(d, "ID3", 3) != 0)
		return 0;
	size_t n = ((size_t)(d[6] & 0x7F) << 21) | ((d[7] & 0x7F) << 14) | ((d[8] & 0x7F) << 7) | (d[9] & 0x7F);
	n += 10 + ((d[5] & 0x10) ? 10 : 0);
	return n < size ? n : size;
}

void toMono(PcmSound& s)
{
	if (s.channels <= 1)
		return;
	for (u32 i = 0; i < s.frames; i++)
	{
		int sum = 0;
		for (u32 c = 0; c < s.channels; c++)
			sum += s.pcm[(size_t)i * s.channels + c];
		s.pcm[i] = (s16)(sum / (int)s.channels);
	}
	s.pcm.resize(s.frames);
	s.channels = 1;
}
}

bool soundDecode(const u8* data, size_t size, bool mono, PcmSound& out, std::string* error)
{
	out = PcmSound();
	if (isWav(data, size))
	{
		WavInfo w;
		if (!parseWav(data, size, w, error))
			return false;
		size_t samples = w.bytes / (w.bits / 8);
		out.channels = w.channels;
		out.rate = w.rate;
		out.frames = (u32)(samples / w.channels);
		out.pcm.resize((size_t)out.frames * w.channels);
		wavSamples(w, 0, out.pcm.size(), out.pcm.data());
	}
	else
	{
		mp3dec_t dec;
		mp3dec_init(&dec);
		size_t at = skipId3(data, size);
		s16 frame[MINIMP3_MAX_SAMPLES_PER_FRAME];
		// (a voice's MP3 holds about three samples a byte: room for it once, not grown frame by frame)
		out.pcm.reserve(size * 3);
		while (at < size)
		{
			mp3dec_frame_info_t info;
			int n = mp3dec_decode_frame(&dec, data + at, (int)(size - at), frame, &info);
			if (info.frame_bytes == 0)
				break;
			at += (size_t)info.frame_bytes;
			if (n <= 0)
				continue;                 // (a frame of no samples: a tag, or the decoder finding its feet)
			if (!out.channels)
			{
				out.channels = (u32)info.channels;
				out.rate = (u32)info.hz;
			}
			if ((u32)info.channels != out.channels)
				continue;                 // (a stream that changes its channels midway: the odd frame left out)
			out.pcm.insert(out.pcm.end(), frame, frame + (size_t)n * info.channels);
			out.frames += (u32)n;
		}
		if (!out.frames)
			return fail(error, "not a WAV, and no MP3 frame in it");
	}
	if (mono)
		toMono(out);
	return true;
}

float soundSeconds(const u8* head, size_t headSize, size_t fileSize)
{
	if (isWav(head, headSize))
	{
		// (the format's chunk, then the data's: its size is the file's word for it, the samples needn't be here)
		u32 perSecond = 0;
		for (size_t at = 12; at + 8 <= headSize;)
		{
			u32 n = head[at + 4] | head[at + 5] << 8 | head[at + 6] << 16 | (u32)head[at + 7] << 24;
			if (memcmp(head + at, "fmt ", 4) == 0 && at + 24 <= headSize)
				perSecond = head[at + 16] | head[at + 17] << 8 | head[at + 18] << 16 | (u32)head[at + 19] << 24;
			else if (memcmp(head + at, "data", 4) == 0)
			{
				const size_t left = fileSize > at + 8 ? fileSize - at - 8 : 0;
				return perSecond ? (float)(n < left ? n : left) / perSecond : 0.0f;
			}
			at += 8 + (size_t)n + (n & 1);
		}
		return 0.0f;
	}
	mp3dec_t dec;
	mp3dec_init(&dec);
	const size_t at = skipId3(head, headSize);
	mp3dec_frame_info_t info;
	memset(&info, 0, sizeof(info));
	if (at >= headSize || mp3dec_decode_frame(&dec, head + at, (int)(headSize - at), nullptr, &info) <= 0 || info.bitrate_kbps <= 0)
		return 0.0f;
	return (float)(fileSize - at) * 8.0f / (info.bitrate_kbps * 1000.0f);
}

// ---- the stream

struct SoundStream::Impl
{
	std::vector<u8> file;
	bool open = false, mp3 = false;
	u32 rate = 0, channels = 0;
	// WAV
	WavInfo wav;
	size_t wavAt = 0;                 // samples read
	// MP3: the file's place, and what the last frame decoded that isn't read yet
	mp3dec_t dec;
	size_t at = 0;
	s16 frame[MINIMP3_MAX_SAMPLES_PER_FRAME];
	u32 frameFrames = 0, frameRead = 0;

	// The next frame with samples (false at the end)
	bool nextFrame()
	{
		while (at < file.size())
		{
			mp3dec_frame_info_t info;
			int n = mp3dec_decode_frame(&dec, file.data() + at, (int)(file.size() - at), frame, &info);
			if (info.frame_bytes == 0)
				return false;
			at += (size_t)info.frame_bytes;
			if (n > 0 && (u32)info.channels == channels)
			{
				frameFrames = (u32)n;
				frameRead = 0;
				return true;
			}
		}
		return false;
	}
};

SoundStream::SoundStream() : m(new Impl())
{
}

SoundStream::~SoundStream()
{
	delete m;
}

bool SoundStream::open(std::vector<u8>&& file, std::string* error)
{
	close();
	m->file = std::move(file);
	const u8* d = m->file.data();
	size_t size = m->file.size();
	if (isWav(d, size))
	{
		if (!parseWav(d, size, m->wav, error))
			return false;
		m->mp3 = false;
		m->rate = m->wav.rate;
		m->channels = m->wav.channels;
		m->wavAt = 0;
	}
	else
	{
		mp3dec_init(&m->dec);
		m->mp3 = true;
		m->at = skipId3(d, size);
		// The first frame says the rate and the channels (and stays decoded for the first read)
		mp3dec_frame_info_t info;
		while (m->at < size)
		{
			int n = mp3dec_decode_frame(&m->dec, d + m->at, (int)(size - m->at), m->frame, &info);
			if (info.frame_bytes == 0)
				break;
			m->at += (size_t)info.frame_bytes;
			if (n > 0)
			{
				m->rate = (u32)info.hz;
				m->channels = (u32)info.channels;
				m->frameFrames = (u32)n;
				m->frameRead = 0;
				break;
			}
		}
		if (!m->channels)
			return fail(error, "not a WAV, and no MP3 frame in it");
	}
	m->open = true;
	return true;
}

void SoundStream::close()
{
	m->open = false;
	m->file.clear();
	m->file.shrink_to_fit();
	m->rate = m->channels = 0;
	m->frameFrames = m->frameRead = 0;
}

bool SoundStream::isOpen() const
{
	return m->open;
}

u32 SoundStream::rate() const
{
	return m->rate;
}

u32 SoundStream::channels() const
{
	return m->channels;
}

u32 SoundStream::read(s16* out, u32 maxFrames)
{
	if (!m->open)
		return 0;
	u32 ch = m->channels, got = 0;
	if (!m->mp3)
	{
		size_t total = m->wav.bytes / (m->wav.bits / 8) / ch;
		size_t left = total - m->wavAt;
		got = (u32)(left < maxFrames ? left : maxFrames);
		wavSamples(m->wav, m->wavAt * ch, (size_t)got * ch, out);
		m->wavAt += got;
		return got;
	}
	while (got < maxFrames)
	{
		if (m->frameRead == m->frameFrames && !m->nextFrame())
			break;
		u32 n = m->frameFrames - m->frameRead;
		if (n > maxFrames - got)
			n = maxFrames - got;
		memcpy(out + (size_t)got * ch, m->frame + (size_t)m->frameRead * ch, (size_t)n * ch * sizeof(s16));
		m->frameRead += n;
		got += n;
	}
	return got;
}
