#pragma once

// (#38) Every launch's log kept. log.txt stays the log of the launch running (the tools and tests read it there); at the
// next start, before it is opened again, it is moved into ux0:data/vitawind/logs/ under the name its first line gives
// ("b38-0004_2027-01-03_14-05.txt": build, launch number, date and time), so nothing is overwritten and a launch that
// crashed keeps its log. Past 100 MB in logs/ the oldest are deleted (the newest 5 always stay). A move is a rename: no
// copy, nothing in play
#include "platform/sys.hpp"
#include <string>
#include <vector>

#define VITAWIND_LOG_DIR "ux0:data/vitawind/logs"

// At the start, before log.txt is opened: the last launch's log.txt moved into logs/, this launch's name and number
// worked out, the oldest logs deleted past the limit. Any file call it makes failing leaves log.txt as before
void logKeepStart();
// What logKeepStart did, for the log's first lines (logf works by then)
void logKeepReport();
const char* logLaunchName();             // "b38-0004_2027-01-03_14-05"
int logLaunchNumber();                   // this build's launch number, from 1

// The date of a sysTimeMs value (local time, from 1 January 1900)
struct LogDate { int year, month, day, hour, minute, second; };
LogDate logDateOf(u64 ms1900);

// The kept logs (oldest first), and whether each went into a packed file already (Pack logs, #38)
struct KeptLog { std::string name; u64 bytes; long mtime; bool packed; };
std::vector<KeptLog> logKeptList();
// Marks these as packed (logs/packed.txt): the next Pack logs takes the rest
void logMarkPacked(const std::vector<std::string>& names);
