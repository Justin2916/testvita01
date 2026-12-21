#pragma once

#include <string>

// What a player still has to do before the game can start, found at its start and said on the screen: Morrowind's own files
// not copied, nothing converted, a copy that was cut short, a folder put one too deep. True: go on and start
bool setupReady(const char* dataDir, const char* dataFilesDir);

// The layout of the converted data this build reads: the converter writes the same number in the data's converted.txt
// (tools/convert/manifest.py FORMAT). One up whenever older converted data no longer works
static const int kDataFormat = 1;
