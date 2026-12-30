#pragma once

#include <atomic>
#include <cstdio>
#include <string>
#include <zlib.h>

// Sounds and textures live in 64 subfolders chosen by a checksum of the file name (the SD card's
// file system scans a whole folder to open or create a file; thousands in one folder crawl).
// tools/convert/textures.py shard_dir computes the same.
inline std::string shardedPath(const std::string& dataDir, const char* folder, const std::string& name);

// A cell's file (stem: its name without extension; ext: ".cel", ".act", ".json"): cells/<xx>/<stem><ext>
// (tools/convert/level.py shard_cells), else the older flat cells/<stem><ext>
inline std::string cellPath(const std::string& dataDir, const std::string& stem, const char* ext);

// A first-person or body piece (data/fp, tools/convert/firstperson.py): fp/<xx>/<name>.fpm when the converter split the
// folder (tools/convert/level.py shard_fp writes fp/layout.txt), else the older flat fp/<name>.fpm. The 3,537 pieces in
// one folder took 86 ms each to open on the Vita's card (#38 benchmark), the 64 subfolders' files about 12
inline std::string fpPath(const std::string& dataDir, const std::string& name);

inline std::string shardedPath(const std::string& dataDir, const char* folder, const std::string& name)
{
	char shard[4];
	unsigned c = crc32(0L, (const Bytef*)name.data(), name.size()) & 63;
	snprintf(shard, sizeof(shard), "%02x", c);
	return dataDir + "/" + folder + "/" + shard + "/" + name;
}

inline std::string cellPath(const std::string& dataDir, const std::string& stem, const char* ext)
{
	std::string p = shardedPath(dataDir, "cells", stem) + ext;
	if (FILE* f = fopen(p.c_str(), "rb"))
	{
		fclose(f);
		return p;
	}
	return dataDir + "/cells/" + stem + ext;
}

inline std::string fpPath(const std::string& dataDir, const std::string& name)
{
	// (asked once: fp/layout.txt is there or not; two threads asking at once both get the same answer)
	static std::atomic<int> split{ -1 };
	int s = split.load(std::memory_order_relaxed);
	if (s < 0)
	{
		FILE* f = fopen((dataDir + "/fp/layout.txt").c_str(), "rb");
		s = f != nullptr;
		if (f)
			fclose(f);
		split.store(s, std::memory_order_relaxed);
	}
	return s ? shardedPath(dataDir, "fp", name) + ".fpm" : dataDir + "/fp/" + name + ".fpm";
}
