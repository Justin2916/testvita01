// platform/audioout.hpp on the Vita: the main audio port at 48 kHz, fed from the third core. sceAudioOutOutput blocks
// until the port takes the block, so the thread is paced by the hardware
#include "platform/audioout.hpp"
#include "mwsound/mixer.hpp"
#include "components/debug/debuglog.hpp"

#include <psp2/audioout.h>

namespace
{
const int kRate = 48000;
const int kGrain = 512;              // samples a block: 10.7 ms
int s_port = -1;
SysThread* s_thread = nullptr;
volatile bool s_run = false;
alignas(64) s16 s_buf[2][kGrain * 2];

void audioThread(void*)
{
	int which = 0;
	while (s_run)
	{
		mixerRender(s_buf[which], kGrain, kRate);
		sceAudioOutOutput(s_port, s_buf[which]);
		which ^= 1;
	}
	sceAudioOutOutput(s_port, nullptr);       // (waits for the last block to play)
}
}

bool audioOutStart()
{
	if (s_thread)
		return true;
	s_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, kGrain, kRate, SCE_AUDIO_OUT_MODE_STEREO);
	if (s_port < 0)
	{
		logf("audio: no output port (%08x)", (unsigned)s_port);
		return false;
	}
	int vol[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
	sceAudioOutSetVolume(s_port, (SceAudioOutChannelFlag)(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH), vol);
	s_run = true;
	// (above the main thread: a late block is a click the player hears, a late frame is not)
	s_thread = sysThreadCreate(audioThread, nullptr, 32 * 1024, -8, CORE_AUDIO, "mw-audio");
	if (!s_thread)
	{
		s_run = false;
		sceAudioOutReleasePort(s_port);
		s_port = -1;
		logf("audio: no mixing thread");
		return false;
	}
	logf("audio: %d Hz stereo, blocks of %d samples, mixed on the third core", kRate, kGrain);
	return true;
}

void audioOutStop()
{
	if (!s_thread)
		return;
	s_run = false;
	sysThreadJoin(s_thread, -1);
	sysThreadFree(s_thread);
	s_thread = nullptr;
	sceAudioOutReleasePort(s_port);
	s_port = -1;
}
