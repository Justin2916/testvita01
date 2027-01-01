#include "components/misc/jsonarena.hpp"

#include <cstdlib>
#include <cstring>

#include "extern/cjson/cJSON.h"

namespace
{
// Every live arena's blocks, for the free (any thread's cJSON_Delete reads it: a fixed table, an entry written whole
// before it counts and emptied before its block goes back to the heap). Only the thread that owns an arena adds to it
const int kMaxBlocks = 64;
struct Range
{
	char* volatile first;
	char* volatile end;
};
Range s_ranges[kMaxBlocks];
volatile int s_liveBlocks = 0;       // (none: the free is free's, one test)
const size_t kBlock = 4u << 20;      // (a dialogue part, 400 KB of JSON, is some 2.5 MB of nodes and strings on the Vita)
bool s_off = false;
size_t s_handedOut = 0;
JsonArena* s_taking = nullptr;       // (the arena of the parse running on the thread that called parse)

void addRange(char* p, size_t n)
{
	for (Range& r : s_ranges)
		if (!r.first)
		{
			r.end = p + n;
			r.first = p;
			s_liveBlocks = s_liveBlocks + 1;
			return;
		}
}

void dropRange(char* p)
{
	for (Range& r : s_ranges)
		if (r.first == p)
		{
			r.first = nullptr;
			r.end = nullptr;
			s_liveBlocks = s_liveBlocks - 1;
			return;
		}
}

void* arenaMalloc(size_t n)
{
	void* p = s_taking ? s_taking->take(n) : nullptr;
	return p ? p : malloc(n);            // (blocks full or none to be had: the heap's, which the free frees as ever)
}

void arenaAwareFree(void* p)
{
	if (s_liveBlocks && jsonArenaOwns(p))
		return;
	free(p);
}
}

bool jsonArenaOwns(const void* p)
{
	const char* c = (const char*)p;
	for (const Range& r : s_ranges)
	{
		const char* first = r.first;
		if (first && c >= first && c < r.end)
			return true;
	}
	return false;
}

size_t jsonArenaHandedOut()
{
	return s_handedOut;
}

void jsonArenaSetOff(bool off)
{
	s_off = off;
}

void jsonArenaBegin()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	cJSON_Hooks h = { malloc, arenaAwareFree };     // (malloc as ever: cJSON keeps realloc for its printing)
	cJSON_InitHooks(&h);
}

JsonArena::~JsonArena()
{
	for (auto& b : blocks)
	{
		dropRange(b.first);
		free(b.first);
	}
}

void* JsonArena::take(size_t n)
{
	n = (n + 7) & ~(size_t)7;
	while (cur < blocks.size() && at + n > blocks[cur].second)
		cur++, at = 0;
	if (cur == blocks.size())
	{
		if (blocks.size() >= (size_t)kMaxBlocks / 2)
			return nullptr;
		const size_t size = n > kBlock ? n : kBlock;
		char* b = (char*)malloc(size);
		if (!b)
			return nullptr;
		addRange(b, size);
		blocks.push_back({ b, size });
		at = 0;
	}
	void* p = blocks[cur].first + at;
	at += n;
	s_handedOut += n;
	return p;
}

cJSON* JsonArena::parse(const char* text)
{
	if (s_off)
		return cJSON_Parse(text);
	jsonArenaBegin();
	JsonArena* was = s_taking;
	s_taking = this;
	cJSON_Hooks h = { arenaMalloc, arenaAwareFree };
	cJSON* doc = cJSON_ParseWithHooks(text, &h);
	s_taking = was;
	return doc;
}

void JsonArena::release()
{
#ifndef __vita__
	// (the PC build: what was released is scribbled over, so a node used after its section was done with reads as
	// rubbish in the checks, not as the text it held)
	for (size_t k = 0; k < blocks.size() && k <= cur; k++)
		memset(blocks[k].first, 0xDD, k < cur ? blocks[k].second : at);
#endif
	cur = 0;
	at = 0;
}

size_t JsonArena::blockBytes() const
{
	size_t n = 0;
	for (auto& b : blocks)
		n += b.second;
	return n;
}
