#pragma once

// (#38) The comparison switches: each puts one thing back the way an earlier build did it, for a run that compares the
// two. On for one launch from Options > Testing (written to ux0:data/vitawind/nextlaunch.txt, read and deleted at the next
// start, so the launch after that is ordinary again), or as before #38 by an empty file of its name in ux0:data/vitawind/
// (on until the file is removed). The log's first lines name every one that is on; the screen shows "TEST" in a corner
// while any is (testSwitchAny)

struct TestSwitch
{
	const char* name;           // its file's name, and its word in the log
	const char* label;          // on the Testing page
	const char* what;           // the page's line under it: what it changes, and what to expect
	bool comparison;            // false: a measurement that is always on from #38 (the file is still recognised)
};
const TestSwitch* testSwitchList(int* count);

// At the start, just after logInit: nextlaunch.txt read and deleted, the files looked for, the log told
void testSwitchesInit();
bool testSwitch(const char* name);
bool testSwitchAny();                         // any comparison switch on this launch
// Whether it was asked for from the Testing page (not by a file); the page's tick
bool testSwitchFromPage(const char* name);
// The Testing page's choice for the next launch (nextlaunch.txt written, or deleted when none)
bool testSwitchNextLaunch(const char* name);
void testSwitchSetNextLaunch(const char* name, bool on);
// "smallreads fixedcellorder" or "none": the switches this launch runs with, for the log and the benchmark's results
const char* testSwitchSummary();
