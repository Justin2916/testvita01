#pragma once

// (#38) Options > Testing > Pack logs: one file to send, ux0:data/vitawind/vitawind-logs.zip (the last one kept as
// vitawind-logs-previous.zip), holding every launch's log not packed before (logs/), this launch's so far, the notes
// (Note this moment, notes/) not packed before, the benchmark's results, crash.txt, watchdog.txt and a copy of
// settings.txt. What went in is marked, so the next pack takes only what is new. Nothing is deleted
#include <string>

struct PackResult
{
	bool ok = false;
	int files = 0;
	unsigned long long bytes = 0;     // the zip's size
	std::string why;                  // when not ok
};
PackResult logPack();
// What the next pack would take: launches' logs and notes not packed yet (for the Testing page)
int logPackWaiting();
