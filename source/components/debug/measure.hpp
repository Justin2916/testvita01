#pragma once

// (#38) The measurements that are always on (enemy blows, clipping, text over text, the slowest script's commands): what
// they cost, kept apart and logged every 10 s of play ("measure: ..."), so a run shows they stay out of its numbers; and the
// last 10 s of frame times, for Note this moment and the benchmark
#include "platform/sys.hpp"

enum MeasurePart { MEASURE_CLIP, MEASURE_LAYOUT, MEASURE_BLOWS, MEASURE_SCRIPTS, MEASURE_NOTE, MEASURE_PARTS };

// The benchmark's pass without them (#38): each checks this first and does nothing while it is set
extern bool g_measureQuiet;
// (#38) The benchmark is running (testdrive/benchmark.cpp): the player's saves and settings.txt are not written, whatever
// asks (an autosave at a door, the Options page): its own copy of the save is played and its settings live in memory
extern bool g_benchmarkGuard;

void measureAdd(int part, u64 ticks);
struct MeasureScope
{
	int part;
	u64 at;
	explicit MeasureScope(int p) : part(p), at(sysTick()) {}
	~MeasureScope() { measureAdd(part, sysTick() - at); }
};

// Once a frame, with the time since the last (ms): the frame-time history, and every 10 s the cost line
void measureFrame(float frameMs, bool playing);
// The latest frame times, oldest first (up to max, at most 10 s of them); their count
int measureRecentFrames(float* out, int max);
static const int kMeasureRing = 640;
