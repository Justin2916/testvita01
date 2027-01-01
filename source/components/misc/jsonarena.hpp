#pragma once
// (#42) The game data's JSON parsed from big blocks instead of a malloc for every node and every string. A parsed
// part (game_dialogue_3.json, 400 KB) is some 30,000 nodes and as many strings: each a malloc as it was parsed and a
// free when it went, 45 parts a load (~0.2 s each on the Vita). JsonArena::parse hands cJSON an allocator of its own
// for that parse alone (cJSON_ParseWithHooks: the calling thread's, no other thread's cJSON touched); cJSON's free
// (global, jsonArenaBegin) passes over what an arena handed out, which all goes at once (release())
#include <cstddef>
#include <vector>

struct cJSON;

class JsonArena
{
public:
	~JsonArena();
	// cJSON_Parse(text), its nodes and strings in this arena. Valid until release() (or the arena goes)
	cJSON* parse(const char* text);
	// Everything parsed into it is dead now: its blocks are kept for the next parse
	void release();
	size_t blockBytes() const;

	void* take(size_t n);    // (the parse's allocator: from the block in use, a new block when it's full)
private:
	std::vector<std::pair<char*, size_t>> blocks;
	size_t cur = 0, at = 0;
};

// cJSON's free made to pass over the arenas' blocks (and free the rest as ever); for good, once
void jsonArenaBegin();
// (the free's question, and a check's) p lies in a block of a live arena
bool jsonArenaOwns(const void* p);
// (tools/test/gameloadcheck.py) parse as before, every node a malloc: the same data read both ways must agree
void jsonArenaSetOff(bool off);
size_t jsonArenaHandedOut();     // bytes every arena has handed out so far (the check's: the blocks were used)
