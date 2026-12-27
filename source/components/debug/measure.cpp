#include "components/debug/measure.hpp"
#include "components/debug/debuglog.hpp"

bool g_measureQuiet = false;
bool g_benchmarkGuard = false;

static u64 s_ticks[MEASURE_PARTS] = {};
static float s_ring[kMeasureRing];
static float s_ringMs[kMeasureRing];        // (each frame's time since the first: the history is the last 10 s)
static int s_next = 0, s_count = 0;
static float s_clock = 0.0f, s_since = 0.0f, s_frameSum = 0.0f;
static int s_frames = 0;

void measureAdd(int part, u64 ticks)
{
	if (part >= 0 && part < MEASURE_PARTS)
		s_ticks[part] += ticks;
}

void measureFrame(float frameMs, bool playing)
{
	s_clock += frameMs;
	s_ring[s_next] = frameMs;
	s_ringMs[s_next] = s_clock;
	s_next = (s_next + 1) % kMeasureRing;
	if (s_count < kMeasureRing)
		s_count++;
	if (!playing)
		return;
	s_frameSum += frameMs;
	s_frames++;
	if (s_clock - s_since < 10000.0f)
		return;
	u64 all = 0;
	for (u64 t : s_ticks)
		all += t;
	const float toMs = 1000.0f / kSysTickHz;
	logf("measure: the always-on checks took %.1f ms in %.0f s (%.2f%% of the frames' time; clipping %.1f, text %.1f, blows "
		"%.1f, scripts %.1f, notes %.1f ms)%s", all * toMs, (s_clock - s_since) / 1000.0f, s_frameSum > 0.0f ? all * toMs * 100.0f /
		s_frameSum : 0.0f, s_ticks[MEASURE_CLIP] * toMs, s_ticks[MEASURE_LAYOUT] * toMs, s_ticks[MEASURE_BLOWS] * toMs,
		s_ticks[MEASURE_SCRIPTS] * toMs, s_ticks[MEASURE_NOTE] * toMs, g_measureQuiet ? " (off: the benchmark's pass without them)" : "");
	for (u64& t : s_ticks)
		t = 0;
	s_since = s_clock;
	s_frameSum = 0.0f;
	s_frames = 0;
}

int measureRecentFrames(float* out, int max)
{
	int n = 0;
	for (int k = 0; k < s_count && n < max; k++)
	{
		const int at = (s_next - s_count + k + kMeasureRing) % kMeasureRing;
		if (s_clock - s_ringMs[at] <= 10000.0f)
			out[n++] = s_ring[at];
	}
	return n;
}
