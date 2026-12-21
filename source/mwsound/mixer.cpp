#include "mwsound/mixer.hpp"

#include <cstring>

namespace
{
struct Channel
{
	float rate = 32728.0f, left = 1.0f, right = 1.0f;
	MixFormat format = MIX_PCM16;
	s16 coefs[16] = {};
	MixBuffer* queue[kMixQueue] = {};
	int count = 0;
	double pos = 0;                // in the playing buffer, in its samples
	// DSP-ADPCM: frames decoded as play reaches them, the last few kept for the interpolation
	int h1 = 0, h2 = 0;
	u32 decoded = 0;               // samples of the playing buffer decoded so far
	s16 recent[4] = {};
};

Channel s_ch[kMixChannels];
SysLock s_lock;
bool s_instant = false;

bool valid(int ch)
{
	return ch >= 0 && ch < kMixChannels;
}

// A buffer starting (or looping round): the decoder takes the buffer's start state, or carries on without one
void adpcmStart(Channel& c, const MixBuffer* b)
{
	c.decoded = 0;
	if (b->adpcm)
	{
		c.h1 = b->adpcm->history0;
		c.h2 = b->adpcm->history1;
	}
}

// Sample p of the playing buffer, decoded up to p (play only moves forward). Frames of 8 bytes: a header (predictor,
// scale), then 14 four-bit samples
s16 adpcmAt(Channel& c, const MixBuffer* b, u32 p)
{
	const u8* d = (const u8*)b->data;
	while (c.decoded <= p && c.decoded < b->nsamples)
	{
		u32 k = c.decoded, frame = k / 14, at = k % 14;
		u8 head = d[frame * 8], byte = d[frame * 8 + 1 + at / 2];
		int r = at % 2 ? byte & 15 : byte >> 4;
		r = r >= 8 ? r - 16 : r;
		int pi = (head >> 4) & 7;
		int v = (((r * (1 << (head & 15))) * 2048) + 1024 + c.coefs[pi * 2] * c.h1 + c.coefs[pi * 2 + 1] * c.h2) >> 11;
		v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
		c.h2 = c.h1;
		c.h1 = v;
		c.recent[k & 3] = (s16)v;
		c.decoded++;
	}
	return c.recent[(p < c.decoded ? p : c.decoded - 1) & 3];
}

void resetLocked(Channel& c)
{
	for (int i = 0; i < c.count; i++)
		c.queue[i]->status = MIXBUF_DONE;
	c = Channel();
}
}

void mixerInit()
{
	SysLockGuard<SysLock> g(&s_lock);
	for (Channel& c : s_ch)
		c = Channel();
}

void mixerReset(int ch)
{
	if (!valid(ch))
		return;
	SysLockGuard<SysLock> g(&s_lock);
	resetLocked(s_ch[ch]);
}

void mixerSetRate(int ch, float hz)
{
	if (!valid(ch))
		return;
	SysLockGuard<SysLock> g(&s_lock);
	s_ch[ch].rate = hz;
}

void mixerSetFormat(int ch, MixFormat f)
{
	if (!valid(ch))
		return;
	SysLockGuard<SysLock> g(&s_lock);
	s_ch[ch].format = f;
}

void mixerSetAdpcmCoefs(int ch, const u16 coefs[16])
{
	if (!valid(ch))
		return;
	SysLockGuard<SysLock> g(&s_lock);
	memcpy(s_ch[ch].coefs, coefs, sizeof(s_ch[ch].coefs));
}

void mixerSetVolume(int ch, float left, float right)
{
	if (!valid(ch))
		return;
	SysLockGuard<SysLock> g(&s_lock);
	s_ch[ch].left = left;
	s_ch[ch].right = right;
}

bool mixerQueue(int ch, MixBuffer* b)
{
	if (!valid(ch) || !b)
		return false;
	SysLockGuard<SysLock> g(&s_lock);
	Channel& c = s_ch[ch];
	if (s_instant || c.count >= kMixQueue || !b->data || b->nsamples == 0)
	{
		b->status = MIXBUF_DONE;
		return false;
	}
	b->status = c.count == 0 ? MIXBUF_PLAYING : MIXBUF_QUEUED;
	c.queue[c.count++] = b;
	return true;
}

u32 mixerPosition(int ch)
{
	if (!valid(ch))
		return 0;
	SysLockGuard<SysLock> g(&s_lock);
	return s_ch[ch].count ? (u32)s_ch[ch].pos : 0;
}

void mixerSetInstant(bool on)
{
	s_instant = on;
}

void mixerRender(s16* out, int frames, int outRate)
{
	// (in blocks, so the sum stays on the stack)
	const int kBlock = 256;
	float acc[kBlock * 2];
	SysLockGuard<SysLock> g(&s_lock);
	for (int done = 0; done < frames; done += kBlock)
	{
		int n = frames - done < kBlock ? frames - done : kBlock;
		memset(acc, 0, sizeof(float) * n * 2);
		for (Channel& c : s_ch)
		{
			double step = c.rate / outRate;
			for (int i = 0; i < n && c.count; i++)
			{
				MixBuffer* b = c.queue[0];
				u32 total = b->nsamples, p = (u32)c.pos;
				float f = (float)(c.pos - p);
				float s0 = 0, s1 = 0;
				if (c.format == MIX_PCM16_STEREO)
				{
					const s16* d = (const s16*)b->data;
					u32 q = p + 1 < total ? p + 1 : p;
					float l = d[p * 2] + (d[q * 2] - d[p * 2]) * f, r = d[p * 2 + 1] + (d[q * 2 + 1] - d[p * 2 + 1]) * f;
					acc[i * 2] += l * c.left;
					acc[i * 2 + 1] += r * c.right;
				}
				else if (c.format == MIX_ADPCM)
				{
					if (c.decoded == 0)
						adpcmStart(c, b);
					s1 = adpcmAt(c, b, p + 1 < total ? p + 1 : p);
					s0 = adpcmAt(c, b, p);
				}
				else
				{
					const s16* d = (const s16*)b->data;
					s0 = d[p];
					s1 = p + 1 < total ? d[p + 1] : s0;
				}
				if (c.format != MIX_PCM16_STEREO)
				{
					float v = s0 + (s1 - s0) * f;
					acc[i * 2] += v * c.left;
					acc[i * 2 + 1] += v * c.right;
				}
				c.pos += step;
				if (c.pos >= total)
				{
					c.decoded = 0;
					if (b->looping)
						c.pos -= total;
					else
					{
						b->status = MIXBUF_DONE;
						memmove(c.queue, c.queue + 1, sizeof(c.queue[0]) * (--c.count));
						c.pos = 0;
						if (c.count)
							c.queue[0]->status = MIXBUF_PLAYING;
					}
				}
			}
		}
		s16* o = out + done * 2;
		for (int i = 0; i < n * 2; i++)
			o[i] = (s16)(acc[i] > 32767.0f ? 32767 : acc[i] < -32768.0f ? -32768 : acc[i]);
	}
}
