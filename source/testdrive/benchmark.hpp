#pragma once

// (#38) The automatic benchmark (TESTING.md). Once: a route recorded in play (Options > Testing > Record the route: walk
// it, through a door or a teleport if wanted, then Stop), and a save chosen to start it from. Then from the title
// (Options > Testing > Run the benchmark) the game plays it by itself: a copy of that save in
// ux0:data/vitawind/benchmark/, settings of its own in memory (Very high 300 / 300 / 300, Far detail off, Smoothest),
// clear weather at noon, the dice from a fixed seed, nobody able to hurt the player; the route walked at a limit of 40,
// again with the always-on checks off, again at 30, then a reload where it stands and a load elsewhere. Real frame times
// and the buffered log, as play: not the scripted tests' fixed steps. Nothing of the player's is written meanwhile
// (g_benchmarkGuard: saves, the saves' list, settings.txt). A results screen at the end, and the results in the log and in
// benchmark/results-<launch>.txt; then the game closes (the next start is an ordinary one)
#include "platform/sys.hpp"
#include <optional>
#include <string>
#include <vector>

struct Session;
struct ScriptedSteps;

#define VITAWIND_BENCH_DIR "ux0:data/vitawind/benchmark"

// The Testing page's Run, at the title: the title screen returns kBenchmarkStart
extern bool g_benchmarkAsked;
extern const char* const kBenchmarkStart;

// The save it starts from (its path), as chosen on the Testing page; "" none yet
std::string benchmarkSave();
void benchmarkSetSave(const std::string& path);
// The recorded route's points (0: none recorded)
int benchmarkRoutePoints();

// Recording, in play
bool benchmarkRecording();
void benchmarkRecordToggle(Session& s);
void benchmarkRecordTick(Session& s);
// The player's cast as it begins (Session::beginCast): kept with the route while recording, as the Magic screen's choice
void benchmarkNoteCast(const std::string& what);           // each frame (nothing unless recording)

// The run: the copy made and the guard on (the path to load; "" and nothing changed when it can't), the steps
std::string benchmarkBegin();
void benchmarkSteps(ScriptedSteps& out);
void benchmarkFrame(Session& s, float frameMs);  // each frame while it runs: the pass's frame times; the end
std::optional<bool> benchmarkOp(Session& s, const std::vector<std::string>& a);    // the BENCH: steps
void benchmarkLegFailed(const char* why);
// The route followed (BENCH:follow): the stick and the view, each frame of the step (the step runner, after the driver);
// true once when the route's end is reached (the step then ends)
struct PlayerInput;
void benchmarkSteer(Session& s, PlayerInput& in, u32& down, float dt);
bool benchmarkFollowEnded();
// A load's time (the engine's reload and loading-screen paths: the frame after starts its clock afresh)
void benchmarkLoadTook(int ms);       // a leg the walk gave up on (TestDriver::fail)
// Start pressed while it runs: stopped there, its results so far shown
void benchmarkStop(Session& s);
// Once the results are up the buttons are the player's again (the steps no longer drive): to close them
bool benchmarkHandsBack();
