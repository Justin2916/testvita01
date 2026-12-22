#pragma once

// Morrowind's Data Files as the game reads them (OpenMW's components/vfs): its archives (.bsa) with the loose files laid
// over them, a file named by its path under Data Files in any case and with either slash ("Textures\\Tx_Wood.dds").
// The Vita reads Morrowind's own textures and sounds from here, as the game ships them (VITA.md): its GPU takes DXT as it
// is, and a WAV or an MP3 is little work to play. The converter makes only what the console couldn't make quickly
// (the world's geometry, collision, the game's records).
//
// The archives: Morrowind.bsa, Tribunal.bsa and Bloodmoon.bsa in that order, then any other .bsa by name; a later one's
// file wins over an earlier one's, a loose file over all of them. Reads may come from any thread.
#include <string>
#include <vector>

#include "platform/sys.hpp"

namespace Vfs
{
// Indexes dataFilesDir (its archives, then the loose files under it). False: no such folder, or nothing in it
bool init(const std::string& dataFilesDir);
// A folder of loose files laid over all of Data Files, as a mod folder is: the converter's <data>/files (what the Vita
// needs beyond Data Files: tools/convert/vita.py). False: no such folder
bool addLooseRoot(const std::string& dir);
// The background check of the kept file list (mw-vfscheck) stopped, and waited for until it has ended: called before
// anything it reads is torn down (every way out of the game; #30's title Quit crashed in it). Safe to call again
void stopBackground();
void shutdown();
bool ready();

// The key a path is looked up by: lower case, '/' between folders, no leading slash
std::string normalize(const std::string& path);

bool exists(const std::string& path);
// The whole file into out. False: no such file, or the read failed
bool read(const std::string& path, std::vector<u8>& out);
// Its first bytes, at most n (a header's)
bool readHead(const std::string& path, std::vector<u8>& out, size_t n);
// Its size (0: no such file)
u32 size(const std::string& path);

// The files whose keys start with prefix and end with suffix, in key order, at most max of them (a texture test's pick)
std::vector<std::string> list(const std::string& prefix, const std::string& suffix, size_t max);

// The card measured once (the log's "vfs: card measured"), and the way archives are read this session chosen by it
void probeCard();

// For the log: how many files, from how many archives
size_t fileCount();
size_t archiveCount();
}
