// Save games: one JSON file with everything that changes while playing. References are stored
// by cell file + index with their id, so a save made before the data was re-converted skips references
// that no longer line up instead of applying their state to the wrong object. Only objects that
// changed are written; cells not in memory keep theirs in World::cellStates (the same items).
#include "components/debug/measure.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include "mwstate/omwsave.hpp"
#include "platform/sys.hpp"

#include "extern/cjson/cJSON.h"
#include "platform/cellarena.hpp"
#include "platform/console.hpp"
#include "components/debug/debuglog.hpp"
#include <vector>
#include <zlib.h>
#include <algorithm>
#include <array>
#include <functional>
#include <sys/stat.h>
#include <tex3ds.h>
#include <citro2d.h>
#include "mwbase/session.hpp"
#include <cmath>
#include "mwsound/soundmanagerimp.hpp"
#include <malloc.h>
#include "mwstate/statehelpers.hpp"

// 2: the cells out of memory follow the JSON as the compressed blocks they are kept in ('MWC1'); 1: all inside it.
// Both load; a build that knows only 1 refuses a 2 rather than lose those cells
static const int kSaveVersion = 2;

// A kept cell's changes packed for memory and the save (zlib, the save's small window: a cell's are a few KB)
bool packText(const std::string& text, std::vector<u8>& out)
{
	z_stream z = {};
	if (deflateInit2(&z, 1, Z_DEFLATED, 12, 5, Z_DEFAULT_STRATEGY) != Z_OK)
		return false;
	out.resize(deflateBound(&z, text.size()));
	z.next_in = (Bytef*)text.data();
	z.avail_in = text.size();
	z.next_out = out.data();
	z.avail_out = out.size();
	int rc = deflate(&z, Z_FINISH);
	out.resize(z.total_out);
	deflateEnd(&z);
	if (rc != Z_STREAM_END)
	{
		out.clear();
		return false;
	}
	out.shrink_to_fit();
	return true;
}

bool unpackText(const u8* in, size_t inLen, u32 raw, std::string& out)
{
	out.assign(raw, '\0');
	z_stream z = {};
	if (inflateInit(&z) != Z_OK)
		return false;
	z.next_in = (Bytef*)in;
	z.avail_in = inLen;
	z.next_out = (Bytef*)&out[0];
	z.avail_out = raw;
	int rc = inflate(&z, Z_FINISH);
	bool ok = rc == Z_STREAM_END && z.total_out == raw;
	inflateEnd(&z);
	return ok;
}

// A save file: 'MWZ1', the JSON's length, then the JSON zlib-compressed (a save is mostly repetitive JSON, about a
// tenth of the size). Printed and compressed a piece at a time straight to the file: the whole text and its packed
// copy were two blocks of 150 KB and more on the main thread at every door, which an Old 3DS's heap late in a session
// didn't have (and a `new` that fails there stops the game). zlib gets a small window for the same reason.
namespace
{
// A save built in memory first: the file's exact bytes, in blocks of 32 KB (one buffer of the whole file is a block
// an Old 3DS's heap late in a session doesn't have). The door's autosave builds one behind its loading screen and the
// writer thread puts it on the card while play goes on: the write took seconds on a full card (tens at its worst),
// with the player held at the door, and it is all card waits, no work of ours
struct SaveBlock
{
	SaveBlock* next;
	u32 len;
	u8 data[32 * 1024];
};
struct SaveImage
{
	SaveBlock* head = nullptr;
	SaveBlock* tail = nullptr;
	u32 rawBytes = 0, fileBytes = 0;
	bool ok = true;                   // false: a block's malloc failed (the caller writes the old streaming way)
	// where it goes and the finished write's report (the writer thread knows no Session)
	std::string path, name, place;
	int level = 0;
	u64 builtMs = 0;
	u64 zMs = 0;                       // (of the packing, the time inside zlib)
	int keptCells = 0, changedRefs = 0;
	// A save the player made (the Saves screen's New save), not an autosave: never replaced by the next one, never
	// dropped at quitting (the writer finishes it first)
	bool keep = false;
	// Until the writer thread has packed it (a big save's JSON took the Vita's main thread a quarter of a second): the
	// JSON, and the kept cells' bytes, which follow it as they are
	cJSON* root = nullptr;
	SaveImage* kept = nullptr;

	bool append(const void* p, size_t n)
	{
		const u8* src = (const u8*)p;
		while (ok && n)
		{
			if (!tail || tail->len == sizeof(tail->data))
			{
				SaveBlock* nb = (SaveBlock*)malloc(sizeof(SaveBlock));
				if (!nb)
				{
					ok = false;
					return false;
				}
				nb->next = nullptr;
				nb->len = 0;
				(tail ? tail->next : head) = nb;
				tail = nb;
			}
			u32 room = sizeof(tail->data) - tail->len, take = n < room ? (u32)n : room;
			memcpy(tail->data + tail->len, src, take);
			tail->len += take;
			fileBytes += take;
			src += take;
			n -= take;
		}
		return ok;
	}
};
void saveImageFree(SaveImage* img)
{
	if (!img)
		return;
	for (SaveBlock* blk = img->head; blk;)
	{
		SaveBlock* next = blk->next;
		free(blk);
		blk = next;
	}
	cJSON_Delete(img->root);
	saveImageFree(img->kept);
	delete img;
}

struct SaveSink
{
	FILE* f = nullptr;
	SaveImage* mem = nullptr;          // set instead of f: the bytes go into the image
	z_stream z = {};
	uLong raw = 0;
	bool ok = true;
	u64 zTicks = 0;                    // (time inside zlib: "packed" is it and the JSON's printing)
	static u8 out[16 * 1024];

	bool emit(const void* p, size_t n)
	{
		if (mem)
			return mem->append(p, n);
		return fwrite(p, 1, n, f) == n;
	}
	void drain(int mode)
	{
		const u64 from = sysTick();
		struct Clock { u64& t; const u64 from; ~Clock() { t += sysTick() - from; } } clock{ zTicks, from };
		int rc;
		do
		{
			z.next_out = out;
			z.avail_out = sizeof(out);
			rc = deflate(&z, mode);
			size_t have = sizeof(out) - z.avail_out;
			if (rc == Z_STREAM_ERROR || (have && !emit(out, have)))
				ok = false;
		} while (ok && (mode == Z_FINISH ? rc == Z_OK : z.avail_in || !z.avail_out));
		if (mode == Z_FINISH && rc != Z_STREAM_END)
			ok = false;
	}
	// The text gathers here and goes to zlib 64 KB at a time: a call into deflate for each comma and each key's letter
	// was most of a big save's packing on the Vita
	static char stage[64 * 1024];
	size_t staged = 0;
	void flush()
	{
		if (!staged)
			return;
		z.next_in = (Bytef*)stage;
		z.avail_in = (uInt)staged;
		staged = 0;
		drain(Z_NO_FLUSH);
	}
	void finish()
	{
		flush();
		if (ok)
			drain(Z_FINISH);
	}
	void put(const char* s, size_t n)
	{
		if (!ok || !n)
			return;
		raw += n;
		while (n)
		{
			if (staged == sizeof(stage))
				flush();
			size_t take = std::min(n, sizeof(stage) - staged);
			memcpy(stage + staged, s, take);
			staged += take;
			s += take;
			n -= take;
		}
	}
	void put(const char* s) { put(s, strlen(s)); }
};
u8 SaveSink::out[16 * 1024];
char SaveSink::stage[64 * 1024];

// A key, escaped as cJSON escapes strings
void putKey(SaveSink& s, const char* k)
{
	s.put("\"", 1);
	for (const char* c = k; *c; c++)
	{
		char e[8] = {};
		switch (*c)
		{
		case '"': strcpy(e, "\\\""); break;
		case '\\': strcpy(e, "\\\\"); break;
		case '\b': strcpy(e, "\\b"); break;
		case '\f': strcpy(e, "\\f"); break;
		case '\n': strcpy(e, "\\n"); break;
		case '\r': strcpy(e, "\\r"); break;
		case '\t': strcpy(e, "\\t"); break;
		default:
			if ((unsigned char)*c < 32)
				snprintf(e, sizeof(e), "\\u%04x", (unsigned)(unsigned char)*c);
			else
				e[0] = *c;
		}
		s.put(e);
	}
	s.put("\"", 1);
}

// The top levels (the save, its sections, their entries) are walked here; below that each value is printed whole
void putNode(SaveSink& s, const cJSON* n, int depth)
{
	bool obj = cJSON_IsObject(n);
	if (depth >= 3 || !(obj || cJSON_IsArray(n)))
	{
		// (most values are small: printed into one buffer, not a malloc and a free each; a big one is printed as before)
		static char small[16 * 1024];
		if (cJSON_PrintPreallocated(const_cast<cJSON*>(n), small, sizeof(small), false))
		{
			s.put(small);
			return;
		}
		char* t = cJSON_PrintUnformatted(n);
		if (!t)
		{
			s.ok = false;
			return;
		}
		s.put(t);
		free(t);
		return;
	}
	s.put(obj ? "{" : "[", 1);
	for (const cJSON* c = n->child; c && s.ok; c = c->next)
	{
		if (c != n->child)
			s.put(",", 1);
		if (obj)
		{
			putKey(s, c->string ? c->string : "");
			s.put(":", 1);
		}
		putNode(s, c, depth + 1);
	}
	s.put(obj ? "}" : "]", 1);
}
}

// kept: the cells out of memory, written after the JSON as they are kept: 'MWC1', u32 count, then each: u16 name
// length, name, u8 flags (1 references moved to another cell), u32 unpacked length (0: plain text), u32 length, bytes
static bool putKept(SaveSink& s, const std::unordered_map<std::string, World::StoredCell>& kept)
{
	u32 count = (u32)kept.size();
	s.ok = s.emit("MWC1", 4) && s.emit(&count, 4);
	for (auto it = kept.begin(); s.ok && it != kept.end(); ++it)
	{
		u16 nameLen = (u16)it->first.size();
		u8 flags = it->second.movedRefs ? 1 : 0;
		u32 raw = it->second.raw, len = (u32)it->second.z.size();
		s.ok = s.emit(&nameLen, 2) && s.emit(it->first.data(), nameLen) && s.emit(&flags, 1)
			&& s.emit(&raw, 4) && s.emit(&len, 4) && (len == 0 || s.emit(it->second.z.data(), len));
	}
	return s.ok;
}

// The save's bytes, into the sink's file or image: header, the JSON zlib-compressed, the kept cells, then the JSON's
// length into the header (the file seeks back for it; the image patches its first block)
static bool putSaveBody(SaveSink& s, const cJSON* root,
	const std::unordered_map<std::string, World::StoredCell>* kept, u64* keptMsOut)
{
	u32 head[2];
	memcpy(head, "MWZ1", 4);
	head[1] = 0;                       // (the length, once known)
	s.ok = s.emit(head, 8) && deflateInit2(&s.z, 1, Z_DEFLATED, 12, 5, Z_DEFAULT_STRATEGY) == Z_OK;
	// (level 1: half the time of 6 for a quarter more bytes; every door's autosave pays it, and the ARM11 is slow)
	if (s.ok)
	{
		putNode(s, root, 0);
		if (s.ok)
			s.finish();
		deflateEnd(&s.z);
	}
	u64 keptStart = sysTimeMs();
	if (s.ok && kept)
		putKept(s, *kept);
	head[1] = (u32)s.raw;
	if (s.ok)
	{
		if (s.mem)
			memcpy(s.mem->head->data + 4, &head[1], 4);        // (the first emit was the 8-byte header)
		else
			s.ok = fseek(s.f, 4, SEEK_SET) == 0 && fwrite(&head[1], 4, 1, s.f) == 1;
	}
	if (keptMsOut)
		*keptMsOut = sysTimeMs() - keptStart;
	return s.ok;
}

static bool writeSaveFile(const cJSON* root, const char* path, u32* rawOut,
	const std::unordered_map<std::string, World::StoredCell>* kept, u32* fileOut, u64* keptMsOut)
{
	SaveSink s;
	s.f = fopen(path, "wb");
	if (!s.f)
		return false;
	// The card's file gets 1 KB of stdio buffer by default (sdmc's fstat gives no block size), so the kept cells, a
	// few hundred small blocks, went out as hundreds of 1 KB writes: 3.4 s for a 311 KB save on a New 3DS, at every
	// door's autosave and at Save and quit. A big buffer writes them in a handful
	static char fileBuf[32 * 1024];
	setvbuf(s.f, fileBuf, _IOFBF, sizeof(fileBuf));
	putSaveBody(s, root, kept, keptMsOut);
	if (rawOut)
		*rawOut = (u32)s.raw;
	if (fileOut)
		*fileOut = (u32)ftell(s.f);
	if (fclose(s.f) != 0)
		s.ok = false;
	return s.ok;
}

// The save as an image in memory, ready to be written as it is; null when a block's malloc failed (an Old 3DS late
// in a session: the caller writes the old streaming way, which holds no more than a block of 16 KB at once)
static SaveImage* buildSaveImage(const cJSON* root, const std::unordered_map<std::string, World::StoredCell>* kept)
{
	SaveImage* img = new (std::nothrow) SaveImage();
	if (!img)
		return nullptr;
	SaveSink s;
	s.mem = img;
	if (!putSaveBody(s, root, kept, nullptr) || !img->ok)
	{
		saveImageFree(img);
		return nullptr;
	}
	img->rawBytes = (u32)s.raw;
	img->zMs = s.zTicks * 1000 / kSysTickHz;
	return img;
}

// The same for the writer thread to pack (packSaveImage): it owns root from here on
// A big section that seldom changes (the journal, the talk heard), kept as its text between saves: rebuilt only when what
// it is made from hashes differently, else handed over as it was (the writer thread prints it as it stands). Built
// afresh at each door, the two took tens of milliseconds of a long game's autosave on the main thread
struct CachedSection
{
	u32 hash = 0;
	bool have = false;
	std::string text;
};

static void addCachedSection(cJSON* root, const char* name, CachedSection& c, u32 hash, const std::function<cJSON*()>& build)
{
	if (!c.have || c.hash != hash)
	{
		cJSON* built = build();
		char* t = built ? cJSON_PrintUnformatted(built) : nullptr;
		cJSON_Delete(built);
		if (!t)
		{
			c.have = false;
			cJSON_AddItemToObject(root, name, build());
			return;
		}
		c.text = t;
		free(t);
		c.hash = hash;
		c.have = true;
	}
	cJSON_AddRawToObject(root, name, c.text.c_str());
}

static u32 hashText(u32 h, const char* p, size_t n)
{
	for (size_t k = 0; k < n; k++)
		h = (h ^ (u8)p[k]) * 16777619u;
	return h;
}

static SaveImage* buildSaveLater(cJSON* root, const std::unordered_map<std::string, World::StoredCell>* kept)
{
	SaveImage* img = new (std::nothrow) SaveImage();
	if (!img)
		return nullptr;
	if (kept)
	{
		img->kept = new (std::nothrow) SaveImage();
		SaveSink s;
		s.mem = img->kept;
		if (!img->kept || !putKept(s, *kept) || !img->kept->ok)
		{
			saveImageFree(img);
			return nullptr;
		}
	}
	img->root = root;
	return img;
}

static bool packSaveImage(SaveImage* img)
{
	if (!img->root)
		return true;
	SaveSink s;
	s.mem = img;
	const bool ok = putSaveBody(s, img->root, nullptr, nullptr) && img->ok;
	img->rawBytes = (u32)s.raw;
	img->zMs = s.zTicks * 1000 / kSysTickHz;
	cJSON_Delete(img->root);
	img->root = nullptr;
	if (ok && img->kept)
	{
		img->tail->next = img->kept->head;
		img->tail = img->kept->tail;
		img->fileBytes += img->kept->fileBytes;
		img->kept->head = nullptr;
	}
	saveImageFree(img->kept);
	img->kept = nullptr;
	return ok;
}

// The image onto the card: into <path>.tmp, the old file removed, the new renamed into place, as the synchronous
// write always has (a write cut short never destroys the last good save). Run on the writer thread or, for a
// synchronous save, on the main one
static volatile bool s_saveAbort = false;        // quitting: stop between blocks, the last good save stays
static bool writeImageFile(const SaveImage* img, const char* path)
{
	std::string tmp = std::string(path) + ".tmp";
	FILE* f = fopen(tmp.c_str(), "wb");
	if (!f)
		return false;
	setvbuf(f, nullptr, _IONBF, 0);                  // (the blocks are 32 KB: each goes to the card as it is)
	bool ok = true;
	for (const SaveBlock* blk = img->head; ok && blk; blk = blk->next)
		ok = !s_saveAbort && fwrite(blk->data, 1, blk->len, f) == blk->len;
	if (fclose(f) != 0)
		ok = false;
	if (!ok)
	{
		remove(tmp.c_str());
		return false;
	}
	remove(path);
	return rename(tmp.c_str(), path) == 0;
}

// The save writer: one thread that puts a door autosave's image on the card while play goes on. A newer door's image
// replaces one still waiting (the autosave lags at most one door). Everything that opens the autosave file drains
// first (a synchronous save, a load, the saves screen), so there is one writer at a time and never a half-renamed
// file under a reader. The thread holds no Session or World: only its image
struct SaveReport
{
	bool ok;
	u32 fileKB;
	u64 wroteMs;
	std::string path, name, place;
	int level;
	bool keep;
};
static SysLock s_saveLock = {};                 // guards the pending image, the running flag and the reports
static SysThread* s_saveThread = nullptr;        // joined before the next write, at a drain and at exit
static volatile bool s_saveRunning = false;      // the thread has an image, or one waits
static SaveImage* s_savePending = nullptr;
static std::vector<SaveReport> s_saveReports;    // finished writes, for the main thread (meta, notify)
static volatile bool s_keepWriting = false;      // the writer has a player's save (SaveImage::keep)
static std::string s_writingPath;                // where the image the writer has goes (under s_saveLock)

static void saveWriteWorker(void*)
{
	for (;;)
	{
		sysLock(&s_saveLock);
		SaveImage* img = s_savePending;
		s_savePending = nullptr;
		if (!img)
		{
			s_saveRunning = false;
			s_keepWriting = false;
			s_writingPath.clear();
			sysUnlock(&s_saveLock);
			return;
		}
		s_keepWriting = img->keep;
		s_writingPath = img->path;
		sysUnlock(&s_saveLock);
		u64 t0 = sysTimeMs();
		bool ok = !s_saveAbort && packSaveImage(img);
		const u64 packedMs = sysTimeMs() - t0;
		ok = ok && writeImageFile(img, img->path.c_str());
		logf("save: %s %s (%s): %u KB in %llu ms on the writer thread (packed in %llu, zlib %llu of it, put together in %llu ms, "
			"file %u KB, %d cells' changes kept, %d refs changed)",
			img->path.c_str(), ok ? "written" : s_saveAbort ? "DROPPED (quitting)" : "FAILED", img->place.c_str(),
			img->rawBytes / 1024, sysTimeMs() - t0, packedMs, (unsigned long long)img->zMs, img->builtMs, img->fileBytes / 1024, img->keptCells, img->changedRefs);
		sysLock(&s_saveLock);
		s_saveReports.push_back({ ok, img->fileBytes / 1024, sysTimeMs() - t0, img->path, img->name, img->place, img->level,
			img->keep });
		sysUnlock(&s_saveLock);
		saveImageFree(img);
	}
}

// Hands the image to the writer thread; false when no thread can start (the native build: the save is then written
// on the spot). Joins a finished thread before starting the next, so at most one ever runs
static bool saveWriterEnqueue(SaveImage* img)
{
	// (one image waits at most: a player's save waiting, or one coming while another waits, is written first)
	sysLock(&s_saveLock);
	const bool clash = s_savePending && (s_savePending->keep || img->keep) && s_savePending->path != img->path;
	sysUnlock(&s_saveLock);
	if (clash)
		saveWriterDrain();
	sysLock(&s_saveLock);
	if (s_savePending)
	{
		logf("save: an unwritten autosave replaced (the next door came before the card took it)");
		saveImageFree(s_savePending);
	}
	s_savePending = img;
	bool start = !s_saveRunning;
	if (start)
		s_saveRunning = true;
	sysUnlock(&s_saveLock);
	if (!start)
		return true;
	if (s_saveThread)
	{
		sysThreadJoin(s_saveThread, -1);
		sysThreadFree(s_saveThread);
		s_saveThread = nullptr;
	}
	// (on the sound's core, below it: it took 6-9 s under the streaming thread on its core, the cells streaming in round
	// an arrival as it went; at the game's end it packs in under a second. The sound mixes in a sliver of its core; below its loader and the icons too)
	s_saveThread = sysThreadCreate(saveWriteWorker, nullptr, 64 * 1024, 5, CORE_AUDIO, "mw-save");
	if (!s_saveThread)
	{
		sysLock(&s_saveLock);
		s_savePending = nullptr;
		s_saveRunning = false;
		sysUnlock(&s_saveLock);
		return false;
	}
	return true;
}

bool saveWriterHolds(const std::string& path)
{
	SysLockGuard<SysLock> g(&s_saveLock);
	return (s_savePending && s_savePending->path == path) || (s_saveRunning && s_writingPath == path);
}

void saveWriterDrain()
{
	while (s_saveRunning)
		sysSleepNs(2 * 1000 * 1000);
	if (s_saveThread)
	{
		sysThreadJoin(s_saveThread, -1);
		sysThreadFree(s_saveThread);
		s_saveThread = nullptr;
	}
}

void saveWriterStop()
{
	// (a save the player made, waiting or being written, is finished first: only an autosave is given up)
	if (s_keepWriting || (s_savePending && s_savePending->keep))
	{
		logf("save: finishing the player's save before quitting");
		saveWriterDrain();
	}
	s_saveAbort = true;                // a write under way stops between blocks; the last good save stays
	saveWriterDrain();
}

SaveOutcome World::saveGame(const char* path, bool legacy, bool background, bool keep) const
{
	// (OpenMW's folder is only ever read)
	if (omwIs(path) || strstr(path, "data/openmw"))
	{
		logf("save: refused to write %s", path);
		return SAVE_FAILED;
	}
	// (#38) while the benchmark runs only its own copy, in ux0:data/vitawind/benchmark/, can be written: the player's saves
	// (an autosave at a door, a rest's) are left as they were
	if (g_benchmarkGuard && strncmp(path, "ux0:data/vitawind/benchmark/", 28) != 0)
	{
		logf("save: not written, the benchmark is running (%s left as it was)", path);
		return SAVE_FAILED;
	}
	// (the main thread's time in here, whichever way it returns: engine.cpp books it as "save", not as what called it)
	struct SaveClock
	{
		u64 at = sysTick();
		~SaveClock()
		{
			if (sysIsMainThread())
				g_profSaveMs += (float)(sysTick() - at) * 1000.0f / kSysTickHz;
		}
	} saveClock;
	u64 t0 = sysTimeMs();
	// (how long each part takes to put together, told when the whole is slow: it holds the game up at every door)
	u64 phaseAt = t0;
	std::string savePhases;
	auto savePhase = [&](const char* name) {
		const u64 now = sysTimeMs();
		char t[48];
		snprintf(t, sizeof(t), " %s %llu", name, (unsigned long long)(now - phaseAt));
		savePhases += t;
		phaseAt = now;
	};
	cJSON* root = cJSON_CreateObject();
	cJSON_AddNumberToObject(root, "version", legacy ? 1 : kSaveVersion);
	cJSON_AddStringToObject(root, "cell", cells[current].file.c_str());     // unique, unlike outdoor names
	// (the add-ons the game was played with: a Tribunal save won't load on data without it)
	if (!game.addons.empty())
	{
		cJSON* ad = cJSON_AddArrayToObject(root, "addons");
		for (auto& a : game.addons)
			cJSON_AddItemToArray(ad, cJSON_CreateString(a.c_str()));
	}
	cJSON_AddItemToObject(root, "feet", floats(player.feet, 3));
	cJSON_AddNumberToObject(root, "yaw", player.yaw);
	cJSON_AddNumberToObject(root, "pitch", player.pitch);
	cJSON_AddNumberToObject(root, "time", time);
	cJSON_AddNumberToObject(root, "hour", gameHour);
	cJSON_AddNumberToObject(root, "controls", controlsEnabled);
	cJSON_AddNumberToObject(root, "jumping", jumpingEnabled);
	cJSON_AddNumberToObject(root, "fighting", fightingEnabled);
	cJSON_AddNumberToObject(root, "magic", magicEnabled);
	cJSON_AddNumberToObject(root, "controlsoff", controlsOff);
	cJSON_AddNumberToObject(root, "menus", menusEnabled);

	cJSON* st = cJSON_AddObjectToObject(root, "stats");
	cJSON_AddStringToObject(st, "name", stats.name.c_str());
	cJSON_AddStringToObject(st, "race", stats.race.c_str());
	cJSON_AddStringToObject(st, "class", stats.cls.c_str());
	// a class made at character creation: the whole class, which no data file holds
	if (!stats.customClass.id.empty())
	{
		const ClassDef& c = stats.customClass;
		cJSON* cc = cJSON_AddObjectToObject(st, "custom_class");
		cJSON_AddStringToObject(cc, "name", c.name.c_str());
		cJSON_AddStringToObject(cc, "desc", c.desc.c_str());
		cJSON_AddNumberToObject(cc, "specialization", c.specialization);
		cJSON_AddItemToObject(cc, "attributes", cJSON_CreateIntArray(c.attributes, 2));
		cJSON_AddItemToObject(cc, "major", cJSON_CreateIntArray(c.major, 5));
		cJSON_AddItemToObject(cc, "minor", cJSON_CreateIntArray(c.minor, 5));
	}
	cJSON_AddStringToObject(st, "birthsign", stats.birthsign.c_str());
	cJSON_AddNumberToObject(st, "female", stats.female);
	float bars[6] = { stats.health, stats.healthMax, stats.magicka, stats.magickaMax, stats.fatigue, stats.fatigueMax };
	cJSON_AddItemToObject(st, "bars", floats(bars, 6));
	cJSON_AddNumberToObject(st, "level", stats.level);
	cJSON_AddNumberToObject(st, "level_progress", stats.levelProgress);
	cJSON_AddNumberToObject(st, "health_bonus", stats.healthBonus);
	cJSON_AddItemToObject(st, "skill_progress", floats(stats.skillProgress, 27));
	cJSON_AddItemToObject(st, "skill_bonus", cJSON_CreateIntArray(stats.skillBonus, 27));
	cJSON_AddItemToObject(st, "attr_bonus", cJSON_CreateIntArray(stats.attrBonus, 8));
	cJSON_AddItemToObject(st, "attr_ups", cJSON_CreateIntArray(stats.attrSkillUps, 8));
	if (*std::max_element(stats.attrMost, stats.attrMost + 8) > 100)
		cJSON_AddItemToObject(st, "attr_most", cJSON_CreateIntArray(stats.attrMost, 8));
	cJSON_AddItemToObject(st, "attr_damage", floats(stats.attrDamage, 8));
	cJSON_AddItemToObject(st, "skill_damage", floats(stats.skillDamage, 27));
	cJSON_AddItemToObject(root, "last_outside", floats(lastOutside, 3));    // (jail / Intervention from inside)
	if (markCell >= 0)
	{
		cJSON* mark = cJSON_AddObjectToObject(root, "mark");
		cJSON_AddStringToObject(mark, "cell", cells[markCell].file.c_str());
		cJSON_AddItemToObject(mark, "pos", floats(markPos, 3));
		cJSON_AddNumberToObject(mark, "yaw", markYaw);
	}
	cJSON* books = cJSON_AddArrayToObject(st, "books_read");
	for (auto& b : stats.booksRead)
		cJSON_AddItemToArray(books, cJSON_CreateString(b.c_str()));
	cJSON* sp = cJSON_AddArrayToObject(st, "spells");
	for (auto& s : stats.spells)
		cJSON_AddItemToArray(sp, cJSON_CreateString(s.c_str()));
	cJSON_AddStringToObject(st, "selected_spell", stats.selectedSpell.c_str());
	cJSON_AddStringToObject(st, "head", stats.head.c_str());
	cJSON_AddStringToObject(st, "hair", stats.hair.c_str());
	cJSON* qk = cJSON_AddArrayToObject(st, "quick_keys");
	for (auto& q : stats.quickKeys)
		cJSON_AddItemToArray(qk, cJSON_CreateString(q.c_str()));
	cJSON* pu = cJSON_AddObjectToObject(st, "powers_used");
	for (auto& p : stats.powerUsedDay)
		cJSON_AddNumberToObject(pu, p.first.c_str(), p.second);
	cJSON* cc = cJSON_AddObjectToObject(st, "cast_counts");
	for (auto& p : stats.castCounts)
		cJSON_AddNumberToObject(cc, p.first.c_str(), p.second);
	if (stats.werewolf || stats.werewolfKills)
	{
		cJSON_AddNumberToObject(st, "werewolf", stats.werewolf ? (stats.werewolfAcrobatics ? 2 : 1) : 0);
		cJSON_AddNumberToObject(st, "werewolf_kills", stats.werewolfKills);
	}
	if (!stats.scriptEffects.empty())
	{
		cJSON* se = cJSON_AddArrayToObject(st, "script_effects");
		for (auto& e : stats.scriptEffects)
		{
			const int pair[2] = { e.first, e.second };
			cJSON_AddItemToArray(se, cJSON_CreateIntArray(pair, 2));
		}
	}
	cJSON_AddNumberToObject(root, "bounty", bounty);
	cJSON_AddNumberToObject(root, "crime_id", crimeIdNow);
	cJSON_AddNumberToObject(root, "crime_paid", crimeIdPaid);
	cJSON_AddBoolToObject(root, "no_teleport", teleportDisabled);
	cJSON_AddBoolToObject(root, "no_levitate", levitationDisabled);
	if (moonRed)
		cJSON_AddBoolToObject(root, "moon_red", true);
	if (!waterLevels.empty())
	{
		cJSON* wl = cJSON_AddObjectToObject(root, "water_levels");
		for (auto& e : waterLevels)
			cJSON_AddNumberToObject(wl, e.first.c_str(), e.second);
	}
	cJSON* le = cJSON_AddObjectToObject(root, "lazy_enabled");
	for (auto& e : lazyEnabled)
		cJSON_AddBoolToObject(le, e.first.c_str(), e.second);
	savePhase("stats and the start");
	{
		static CachedSection cache;
		u32 h = 2166136261u;
		for (auto& t : topicLog)
		{
			h = hashText(h, t.first.data(), t.first.size() + 1);
			for (auto& l : t.second)
				h = hashText(h, l.data(), l.size() + 1);
			h = hashText(h, "\x01", 1);
		}
		addCachedSection(root, "topic_log", cache, h, [&]() {
			cJSON* tl = cJSON_CreateObject();
			for (auto& t : topicLog)
			{
				cJSON* a = cJSON_AddArrayToObject(tl, t.first.c_str());
				for (auto& l : t.second)
					cJSON_AddItemToArray(a, cJSON_CreateString(l.c_str()));
			}
			return tl;
		});
	}
	savePhase("talk");
	cJSON* ci = cJSON_AddArrayToObject(root, "cleared_infos");
	for (auto& c : clearedInfos)
		cJSON_AddItemToArray(ci, cJSON_CreateString(c.c_str()));
	cJSON* ssd = cJSON_AddArrayToObject(root, "start_scripts_done");
	for (auto& c : startScriptsDone)
		cJSON_AddItemToArray(ssd, cJSON_CreateString(c.c_str()));
	if (!mapNotes.empty())
	{
		cJSON* mn = cJSON_AddArrayToObject(root, "map_notes");
		for (auto& n : mapNotes)
		{
			cJSON* o = cJSON_CreateObject();
			cJSON_AddStringToObject(o, "cell", n.cell.c_str());
			cJSON_AddNumberToObject(o, "x", n.x);
			cJSON_AddNumberToObject(o, "y", n.y);
			cJSON_AddStringToObject(o, "text", n.text.c_str());
			cJSON_AddItemToArray(mn, o);
		}
	}
	cJSON* cr = cJSON_AddObjectToObject(root, "cell_respawn");
	for (auto& c : cellRespawnAt)
		cJSON_AddNumberToObject(cr, c.first.c_str(), c.second);
	cJSON* cl = cJSON_AddObjectToObject(root, "cell_levels");
	for (auto& c : cellLevel)
		cJSON_AddNumberToObject(cl, c.first.c_str(), c.second);
	cJSON* wx = cJSON_AddObjectToObject(root, "weather");
	cJSON_AddNumberToObject(wx, "now", weatherNow);
	cJSON_AddNumberToObject(wx, "next", weatherNext);
	cJSON_AddNumberToObject(wx, "blend", weatherBlend);
	cJSON_AddNumberToObject(wx, "queued", weatherQueued);
	cJSON_AddNumberToObject(wx, "timer", weatherTimer);
	cJSON_AddStringToObject(wx, "region", weatherRegion.c_str());
	cJSON* fw = cJSON_AddObjectToObject(wx, "forced");
	for (auto& f : forcedWeather)
		cJSON_AddNumberToObject(fw, f.first.c_str(), f.second);
	cJSON* rc = cJSON_AddObjectToObject(wx, "chances");
	for (auto& r : regionChances)
		cJSON_AddItemToObject(rc, r.first.c_str(), cJSON_CreateIntArray(r.second.data(), r.second.size()));
	// Items the player enchanted: their enchantment and what they were made from
	cJSON* madeIt = cJSON_AddArrayToObject(root, "made_items");
	for (auto& id : madeItems)
	{
		const Object* o = game.object(id);
		auto en = o ? game.spells.find(o->ench) : game.spells.end();
		if (!o || en == game.spells.end())
			continue;
		cJSON* p = cJSON_CreateObject();
		cJSON_AddStringToObject(p, "id", id.c_str());
		cJSON_AddStringToObject(p, "base", o->iconBase.c_str());
		cJSON_AddStringToObject(p, "name", o->name.c_str());
		cJSON_AddNumberToObject(p, "value", o->value);
		cJSON_AddStringToObject(p, "ench", o->ench.c_str());
		cJSON_AddNumberToObject(p, "type", en->second.type);
		cJSON_AddNumberToObject(p, "cost", en->second.cost);
		cJSON_AddNumberToObject(p, "charge", en->second.charge);
		cJSON* ef = cJSON_AddArrayToObject(p, "effects");
		for (auto& e : en->second.effects)
		{
			int v[7] = { e.effect, e.skill, e.attribute, e.min, e.max, e.duration, e.range };
			cJSON_AddItemToArray(ef, cJSON_CreateIntArray(v, 7));
		}
		cJSON_AddItemToArray(madeIt, p);
	}
	// Spells the player made
	cJSON* made = cJSON_AddArrayToObject(root, "made_spells");
	for (auto& id : madeSpells)
	{
		auto sp = game.spells.find(id);
		if (sp == game.spells.end())
			continue;
		cJSON* p = cJSON_CreateObject();
		cJSON_AddStringToObject(p, "id", id.c_str());
		cJSON_AddStringToObject(p, "name", sp->second.name.c_str());
		cJSON_AddNumberToObject(p, "cost", sp->second.cost);
		cJSON* ef = cJSON_AddArrayToObject(p, "effects");
		for (auto& e : sp->second.effects)
		{
			int v[7] = { e.effect, e.skill, e.attribute, e.min, e.max, e.duration, e.range };
			cJSON_AddItemToArray(ef, cJSON_CreateIntArray(v, 7));
		}
		cJSON_AddItemToArray(made, p);
	}
	// Potions the player made: their objects, so the inventory's ids find them again
	cJSON* potions = cJSON_AddArrayToObject(root, "potions");
	for (auto& id : brewed)
		if (const Object* o = game.object(id))
		{
			cJSON* p = cJSON_CreateObject();
			cJSON_AddStringToObject(p, "id", o->id.c_str());
			cJSON_AddStringToObject(p, "name", o->name.c_str());
			cJSON_AddNumberToObject(p, "value", o->value);
			cJSON_AddNumberToObject(p, "weight", o->weight);
			cJSON_AddStringToObject(p, "icon", o->icon.c_str());
			cJSON_AddNumberToObject(p, "icon_ix", o->iconIx);
			cJSON_AddStringToObject(p, "base", o->iconBase.c_str());
			cJSON* ef = cJSON_AddArrayToObject(p, "effects");
			for (auto& e : o->effects)
			{
				int v[5] = { e.effect, e.skill, e.attribute, e.min, e.duration };
				cJSON_AddItemToArray(ef, cJSON_CreateIntArray(v, 5));
			}
			cJSON_AddItemToArray(potions, p);
		}
	cJSON* stolenOwners = cJSON_AddObjectToObject(root, "stolen_from");
	for (auto& s : stolenFrom)
	{
		cJSON* a = cJSON_AddArrayToObject(stolenOwners, s.first.c_str());
		for (auto& o : s.second)
			cJSON_AddItemToArray(a, cJSON_CreateString(o.c_str()));
	}
	cJSON* stolenItems = cJSON_AddObjectToObject(root, "stolen");
	for (auto& s : stolen)
		cJSON_AddNumberToObject(stolenItems, s.first.c_str(), s.second);
	cJSON_AddNumberToObject(root, "reputation", pcReputation);
	cJSON* fr = cJSON_AddObjectToObject(root, "faction_ranks");
	for (auto& f : pcRank)
		cJSON_AddNumberToObject(fr, f.first.c_str(), f.second);
	cJSON* fp = cJSON_AddObjectToObject(root, "faction_rep");
	for (auto& f : pcFacRep)
		cJSON_AddNumberToObject(fp, f.first.c_str(), f.second);
	cJSON_AddNumberToObject(root, "corprus_since", corprusSince);
	cJSON_AddItemToObject(root, "corprus_kept", cJSON_CreateIntArray(corprusKept, 8));
	cJSON* mk = cJSON_AddArrayToObject(root, "map_known");
	for (auto& m : mapKnown)
		cJSON_AddItemToArray(mk, cJSON_CreateString(m.c_str()));
	cJSON* mc = cJSON_AddArrayToObject(root, "map_cells");
	for (int k : mapCells)
		cJSON_AddItemToArray(mc, cJSON_CreateNumber(k));
	// (one hex digit a square)
	cJSON* fog = cJSON_AddObjectToObject(root, "map_fog");
	for (auto& f : mapFog)
	{
		std::string hex(f.second.size(), '0');
		for (size_t k = 0; k < f.second.size(); k++)
			hex[k] = "0123456789abcdef"[f.second[k] & 15];
		cJSON_AddStringToObject(fog, f.first.c_str(), hex.c_str());
	}
	if (!mapFogOpenmw.empty())
	{
		cJSON* omw = cJSON_AddObjectToObject(root, "map_fog_openmw");
		for (auto& f : mapFogOpenmw)
			cJSON_AddItemToObject(omw, f.first.c_str(), omwFogJson(f.second));
	}
	cJSON* ex = cJSON_AddArrayToObject(root, "expelled");
	for (auto& f : pcExpelled)
		cJSON_AddItemToArray(ex, cJSON_CreateString(f.c_str()));
	cJSON* fre = cJSON_AddObjectToObject(root, "faction_reactions");
	for (auto& f : factionReactions)
		cJSON_AddNumberToObject(fre, f.first.c_str(), f.second);

	cJSON* inv = cJSON_AddArrayToObject(root, "inventory");
	for (auto& it : inventory)
	{
		cJSON* o = cJSON_CreateObject();
		cJSON_AddStringToObject(o, "id", it.id.c_str());
		cJSON_AddNumberToObject(o, "count", it.count);
		cJSON_AddNumberToObject(o, "equipped", it.equipped);
		if (it.condition >= 0)
			cJSON_AddNumberToObject(o, "condition", it.condition);
		if (!it.soul.empty())
			cJSON_AddStringToObject(o, "soul", it.soul.c_str());
		if (it.charge >= 0.0f)
			cJSON_AddNumberToObject(o, "charge", it.charge);
		if (it.roll)
			cJSON_AddNumberToObject(o, "roll", (double)it.roll);
		if (it.kept[0] >= 0)
		{
			cJSON* k = cJSON_AddArrayToObject(o, "kept");
			for (short p : it.kept)
				cJSON_AddItemToArray(k, cJSON_CreateNumber(p));
		}
		cJSON_AddItemToArray(inv, o);
	}
	savePhase("inventory and before");
	{
		static CachedSection cache;
		u32 h = 2166136261u;
		for (auto& j : journal)
		{
			h = hashText(h, j.quest.data(), j.quest.size() + 1);
			h = hashText(h, (const char*)&j.index, sizeof(j.index));
			h = hashText(h, j.text.data(), j.text.size() + 1);
		}
		addCachedSection(root, "journal", cache, h, [&]() {
			cJSON* jl = cJSON_CreateArray();
			for (auto& j : journal)
			{
				cJSON* o = cJSON_CreateObject();
				cJSON_AddStringToObject(o, "quest", j.quest.c_str());
				cJSON_AddNumberToObject(o, "index", j.index);
				cJSON_AddStringToObject(o, "text", j.text.c_str());
				cJSON_AddItemToArray(jl, o);
			}
			return jl;
		});
	}
	savePhase("journal");
	cJSON* ji = cJSON_AddObjectToObject(root, "journal_index");
	for (auto& q : journalIndex)
		cJSON_AddNumberToObject(ji, q.first.c_str(), q.second);
	cJSON* qf = cJSON_AddArrayToObject(root, "quests_finished");
	for (auto& q : questFinished)
		cJSON_AddItemToArray(qf, cJSON_CreateString(q.c_str()));
	cJSON* topics = cJSON_AddArrayToObject(root, "topics");
	for (auto& t : knownTopics)
		cJSON_AddItemToArray(topics, cJSON_CreateString(t.c_str()));
	cJSON* gl = cJSON_AddObjectToObject(root, "globals");
	for (auto& g : globals)
		cJSON_AddNumberToObject(gl, g.first.c_str(), g.second);

	// Objects are named by cell file + index within the cell: cells are read on demand, so the
	// global index differs from session to session. Only changed ones; cells out of memory: as stored
	savePhase("quests, topics, globals");
	cJSON* rs = cJSON_AddArrayToObject(root, "refs");
	cJSON* sc = cJSON_AddArrayToObject(root, "scripts");
	for (auto& lc : cells)
		if (lc.refsLoaded)
			for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
				if (refHash(i) != refs[i].baseHash)
					cJSON_AddItemToArray(rs, refState(i));
	savePhase("objects");
	for (auto& sc0 : scripts)
		cJSON_AddItemToArray(sc, scriptState(sc0));
	savePhase("scripts");
	// the cells out of memory: as their packed blocks after the JSON (version 2), or inside it (version 1)
	for (auto& stored : cellStates)
	{
		if (!legacy)
			break;
		cJSON* st = cJSON_Parse(cellStateJson(stored.second).c_str());
		cJSON* a;
		while ((a = cJSON_DetachItemFromArray(cJSON_GetObjectItem(st, "refs"), 0)))
			cJSON_AddItemToArray(rs, a);
		while ((a = cJSON_DetachItemFromArray(cJSON_GetObjectItem(st, "scripts"), 0)))
			cJSON_AddItemToArray(sc, a);
		cJSON_Delete(st);
	}
	savePhase("old cells");
	// Spell effects still running on the player (summons come back beside them on loading)
	cJSON* fx = cJSON_AddArrayToObject(root, "effects");
	for (auto& e : effects)
	{
		cJSON* o = cJSON_CreateObject();
		cJSON_AddNumberToObject(o, "e", e.effect);
		cJSON_AddNumberToObject(o, "attr", e.attribute);
		cJSON_AddNumberToObject(o, "skill", e.skill);
		cJSON_AddNumberToObject(o, "mag", e.magnitude);
		cJSON_AddNumberToObject(o, "left", e.remaining);
		cJSON_AddStringToObject(o, "src", e.source.c_str());
		if (e.ref >= 0 && e.ref < (int)refs.size())
			cJSON_AddStringToObject(o, "summon", refs[e.ref].idLower.c_str());
		if (!e.item.empty())
			cJSON_AddStringToObject(o, "item", e.item.c_str());
		if (!e.prev.empty())
			cJSON_AddStringToObject(o, "prev", e.prev.c_str());
		if (!e.spellId.empty())
			cJSON_AddStringToObject(o, "spell", e.spellId.c_str());
		cJSON_AddItemToArray(fx, o);
	}
	savePhase("effects");
	// Creatures placed by scripts (not summons): in memory, and those waiting for their cell
	cJSON* placed = cJSON_AddArrayToObject(root, "placed");
	auto addPlaced = [&](const std::string& id, const std::string& cell, const float* pos, float yaw, float health, bool dead, const std::vector<ContentItem>* contents) {
		cJSON* o = cJSON_CreateObject();
		cJSON_AddStringToObject(o, "id", id.c_str());
		cJSON_AddStringToObject(o, "c", cell.c_str());
		cJSON_AddItemToObject(o, "pos", floats(pos, 3));
		cJSON_AddNumberToObject(o, "yaw", yaw);
		cJSON_AddNumberToObject(o, "health", health);
		cJSON_AddNumberToObject(o, "dead", dead);
		if (contents)
			cJSON_AddItemToObject(o, "contents", contentsState(*contents));
		cJSON_AddItemToArray(placed, o);
	};
	for (int i : spawned)
		if (refs[i].spawnedRef && !refs[i].ally && !refs[i].dropped)
			addPlaced(refs[i].idLower, cells[refs[i].cell].file, refs[i].pos, refs[i].rot[2], refs[i].health, refs[i].dead, &refs[i].contents);
	for (auto& p : pendingSpawns)
		addPlaced(p.id, p.cell, p.pos, p.yaw, p.health, p.dead, p.hasContents ? &p.contents : nullptr);
	savePhase("placed");
	// Dropped items: in memory, and those waiting for their cell
	cJSON* dr = cJSON_AddArrayToObject(root, "dropped");
	auto addDropped = [&](const InventoryItem& it, const std::string& cell, const float* pos, float yaw, float tilt, float spin) {
		cJSON* o = cJSON_CreateObject();
		cJSON_AddStringToObject(o, "id", it.id.c_str());
		cJSON_AddNumberToObject(o, "n", it.count);
		if (it.condition >= 0)
			cJSON_AddNumberToObject(o, "cond", it.condition);
		if (!it.soul.empty())
			cJSON_AddStringToObject(o, "soul", it.soul.c_str());
		if (it.charge >= 0.0f)
			cJSON_AddNumberToObject(o, "charge", it.charge);
		cJSON_AddStringToObject(o, "c", cell.c_str());
		cJSON_AddItemToObject(o, "pos", floats(pos, 3));
		cJSON_AddNumberToObject(o, "yaw", yaw);
		if (tilt != 0.0f)
		{
			cJSON_AddNumberToObject(o, "tilt", tilt);
			cJSON_AddNumberToObject(o, "spin", spin);
		}
		cJSON_AddItemToArray(dr, o);
	};
	for (int i : spawned)
		if (refs[i].dropped && !refs[i].pickedUp && refs[i].cell >= 0)
			addDropped({ refs[i].idLower, refs[i].count, false, refs[i].dropState.condition, refs[i].dropState.soul,
				refs[i].dropState.charge }, cells[refs[i].cell].file, refs[i].pos, refs[i].rot[2], refs[i].rot[0], refs[i].rot[1]);
	for (auto& d : droppedWaiting)
		addDropped(d.item, d.cell, d.pos, d.yaw, d.tilt, d.spin);
	savePhase("dropped");
	cJSON* dc = cJSON_AddObjectToObject(root, "dead_counts");
	for (auto& d : deadCounts)
		cJSON_AddNumberToObject(dc, d.first.c_str(), d.second);

	savePhase("dead counts");
	u64 t1 = sysTimeMs();
	int changedRefs = cJSON_GetArraySize(rs);
	if (t1 - t0 >= 50)
	{
		logf("save: put together in parts (ms):%s", savePhases.c_str());
		// (#31's "the rest", 146 ms at every save of a long game, split above; how much each part had to write)
		logf("save: parts' sizes: %d effects, %d made by scripts (%d of them waiting for their cell), %d dropped waiting for "
			"their cell, %d in the list of made and dropped, %d kinds of dead counted", (int)effects.size(),
			cJSON_GetArraySize(placed), (int)pendingSpawns.size(), (int)droppedWaiting.size(), (int)spawned.size(),
			(int)deadCounts.size());
	}
	// The whole file as an image in memory first: a background save (the door's autosave) hands it to the writer
	// thread, which packs it too, and play goes on; a synchronous one writes it in one pass. No heap for the image (an
	// Old 3DS late in a session): the old streaming write, a block at a time straight to the card
	if (SaveImage* img = background ? buildSaveLater(root, legacy ? nullptr : &cellStates) : nullptr)
	{
		img->path = path;
		img->name = stats.name;
		img->place = cellName();
		img->level = stats.level;
		img->builtMs = sysTimeMs() - t0;
		img->keptCells = (int)cellStates.size();
		img->changedRefs = changedRefs;
		img->keep = keep;
		const u64 cellsMs = sysTimeMs() - t1;
		if (saveWriterEnqueue(img))
		{
			logf("save: %s queued for the writer thread (put together %llu ms, the kept cells %llu)", path, t1 - t0, cellsMs);
			return SAVE_QUEUED;
		}
		img->root = nullptr;           // (no thread: written here)
		saveImageFree(img);
	}
	saveWriterDrain();                 // one writer on the card (and on the file's .tmp) at a time
	SaveImage* img = buildSaveImage(root, legacy ? nullptr : &cellStates);
	u64 t2 = sysTimeMs();
	bool ok;
	u32 rawBytes = 0, fileBytes = 0;
	u64 keptMs = 0;
	if (img)
	{
		cJSON_Delete(root);
		rawBytes = img->rawBytes;
		fileBytes = img->fileBytes;
		const u64 zMs = img->zMs;
		ok = writeImageFile(img, path);
		saveImageFree(img);
		// (how long it took, and what makes it long: a save grows with the campaign)
		logf("save: %s %s (%s): %u KB in %llu ms (put together %llu, packed %llu, zlib %llu of it, card %llu), "
			"file %u KB, %d cells' changes kept, %d refs changed",
			path, ok ? "written" : "FAILED", cellName().c_str(), rawBytes / 1024, sysTimeMs() - t0, t1 - t0, t2 - t1,
			(unsigned long long)zMs, sysTimeMs() - t2, fileBytes / 1024, (int)cellStates.size(), changedRefs);
	}
	else
	{
		// Write to a temporary file first so a failed write never destroys the previous save
		std::string tmp = std::string(path) + ".tmp";
		ok = writeSaveFile(root, tmp.c_str(), &rawBytes, legacy ? nullptr : &cellStates, &fileBytes, &keptMs);
		cJSON_Delete(root);
		u64 t3 = sysTimeMs();
		if (ok)
		{
			remove(path);
			ok = rename(tmp.c_str(), path) == 0;
		}
		logf("save: %s %s (%s): %u KB in %llu ms (put together %llu, written %llu of which kept cells and close %llu), "
			"file %u KB, %d cells' changes kept, %d refs changed",
			path, ok ? "written" : "FAILED", cellName().c_str(), rawBytes / 1024, sysTimeMs() - t0, t1 - t0, t3 - t2, keptMs,
			fileBytes / 1024, (int)cellStates.size(), changedRefs);
	}
	if (ok)
		writeSaveMeta(path, stats.name, cellName(), stats.level, sysTimeMs());
	return ok ? SAVE_WRITTEN : SAVE_FAILED;
}

// The save's file and its unpacked JSON (two blocks of half a megabyte and more): from the heap, else the arenas' room
// (an Old 3DS late in a session, reloading, had no such block left in the heap, the cells' arena near empty: "its
// JSON won't unpack", the save refused)
static void* saveAlloc(size_t bytes)
{
	void* p = malloc(bytes);
	return p ? p : arenaOverflowAlloc(bytes);
}

static void saveFree(void* p)
{
	if (p && !arenaRelease(p))
		free(p);
}

// A save: its JSON (zlib-compressed, 'MWZ1'; older plain ones still load), version 1 or 2, and with kept the cells out
// of memory that follow a version 2's JSON. Anything that doesn't add up (a short file, a block past its end) refuses
// the whole save, never half of it
static cJSON* readSave(const char* path, std::vector<std::pair<std::string, World::StoredCell>>* kept = nullptr)
{
	saveWriterDrain();                 // an autosave still on its way to the card: whole before it is read
	FILE* f = fopen(path, "rb");
	if (!f)
		return nullptr;
	fseek(f, 0, SEEK_END);
	long fileSize = ftell(f);
	fseek(f, 0, SEEK_SET);
	u8* file = fileSize > 0 ? (u8*)saveAlloc(fileSize + 1) : nullptr;
	size_t got = file ? fread(file, 1, fileSize, f) : 0;
	fclose(f);
	if (!file || got != (size_t)fileSize)
	{
		saveFree(file);
		return nullptr;
	}
	char* text = nullptr;
	size_t end = got;                 // where the JSON's bytes end (the kept cells start there)
	if (got >= 8 && memcmp(file, "MWZ1", 4) == 0)
	{
		u32 size;
		memcpy(&size, file + 4, 4);
		text = (char*)saveAlloc(size + 1);
		z_stream z = {};
		bool ok = text && inflateInit(&z) == Z_OK;
		if (ok)
		{
			z.next_in = file + 8;
			z.avail_in = got - 8;
			z.next_out = (Bytef*)text;
			z.avail_out = size;
			ok = inflate(&z, Z_FINISH) == Z_STREAM_END && z.total_out == size;
			end = 8 + z.total_in;
			inflateEnd(&z);
		}
		if (!ok)
		{
			logf("save: %s: its JSON won't unpack", path);
			saveFree(text);
			saveFree(file);
			return nullptr;
		}
		text[size] = 0;
	}
	else
	{
		file[got] = 0;
		text = (char*)file;
		file = nullptr;
	}
	cJSON* root = cJSON_Parse(text);
	saveFree(text);
	int version = root ? (int)num(root, "version") : 0;
	if (root && version != 1 && version != kSaveVersion)
	{
		logf("save: %s has version %d, ignored", path, version);
		cJSON_Delete(root);
		root = nullptr;
	}
	// Version 2: the kept cells, checked to the last byte
	if (root && version == 2)
	{
		auto bad = [&](const char* why) {
			logf("save: %s: its kept cells are damaged (%s): the save is refused", path, why);
			cJSON_Delete(root);
			root = nullptr;
		};
		const u8* p = file ? file + end : nullptr;
		const u8* stop = file ? file + got : nullptr;
		u32 count = 0;
		if (!file)
			bad("not packed");
		else if (stop - p < 8 || memcmp(p, "MWC1", 4) != 0)
			bad("no block list");
		else
		{
			memcpy(&count, p + 4, 4);
			p += 8;
			for (u32 k = 0; root && k < count; k++)
			{
				u16 nameLen;
				u32 raw, len;
				if (stop - p < 2)
				{
					bad("cut short");
					break;
				}
				memcpy(&nameLen, p, 2);
				if (stop - p < 2 + (long)nameLen + 9)
				{
					bad("cut short");
					break;
				}
				std::string name((const char*)p + 2, nameLen);
				u8 flags = p[2 + nameLen];
				memcpy(&raw, p + 3 + nameLen, 4);
				memcpy(&len, p + 7 + nameLen, 4);
				p += 11 + nameLen;
				if ((size_t)(stop - p) < len || name.empty())
				{
					bad("a block past the end");
					break;
				}
				if (kept)
				{
					World::StoredCell st;
					st.z.assign(p, p + len);
					st.raw = raw;
					st.movedRefs = flags & 1;
					kept->emplace_back(std::move(name), std::move(st));
				}
				p += len;
			}
			if (root && p != stop)
				bad("bytes after the last block");
		}
		if (!root && kept)
			kept->clear();
	}
	saveFree(file);
	return root;
}

std::string World::savedCell(const char* path)
{
	if (omwIs(path))
		return omwCell(path);
	cJSON* root = readSave(path);
	std::string cell = root ? str(root, "cell") : "";
	cJSON_Delete(root);
	return cell;
}

// The add-on a save was made with that this data wasn't converted with ("" when none): a save made with Tribunal needs
// data converted with it, its cells and references are not in the vanilla data (the other way round loads: a vanilla
// save on Tribunal data, as OpenMW adds content to a save)
static std::string missingAddon(const cJSON* root, const std::vector<std::string>& have)
{
	const cJSON* ad;
	cJSON_ArrayForEach(ad, cJSON_GetObjectItem(root, "addons"))
		if (cJSON_IsString(ad) && std::find(have.begin(), have.end(), ad->valuestring) == have.end())
			return ad->valuestring;
	return "";
}

std::string World::saveMissingAddon(const char* path) const
{
	if (omwIs(path))
		return "";
	cJSON* root = readSave(path);
	std::string missing = root ? missingAddon(root, game.addons) : "";
	cJSON_Delete(root);
	return missing;
}

// The script-placed creatures a save brought, summed up in the log (#33: #32 found 6565 of them in a long-played save,
// 6278 waiting for their cell, and saving them took 139 ms). It only reads: nothing is changed, removed or tidied
void World::logPlacedReport(int placedNow) const
{
	const int waiting = (int)pendingSpawns.size();
	if (!waiting && !placedNow)
		return;
	int dead = 0, unknownCell = 0, noContents = 0;
	std::unordered_map<std::string, int> byId, byCell;
	for (const PendingSpawn& p : pendingSpawns)
	{
		dead += p.dead;
		noContents += !p.hasContents;
		byId[p.id]++;
		byCell[p.cell]++;
	}
	for (const auto& c : byCell)
		if (cellIndex(c.first) < 0)
			unknownCell += c.second;
	auto top = [](const std::unordered_map<std::string, int>& m, int n) {
		std::vector<std::pair<int, std::string>> v;
		for (const auto& e : m)
			v.push_back({ e.second, e.first });
		std::sort(v.begin(), v.end(), [](const std::pair<int, std::string>& a, const std::pair<int, std::string>& b) {
			return a.first != b.first ? a.first > b.first : a.second < b.second;
		});
		std::string out;
		for (int i = 0; i < (int)v.size() && i < n; i++)
			out += (i ? ", " : "") + (v[i].second.empty() ? std::string("(no name)") : v[i].second) + " " + std::to_string(v[i].first);
		return out;
	};
	logf("save: creatures placed by scripts: %d put in their cells now, %d waiting for their cell (%d of them dead), in %d "
		"cells (%d in cells this game doesn't have); %d from before their belongings were kept (report only: nothing changed)",
		placedNow, waiting, dead, (int)byCell.size(), unknownCell, noContents);
	if (waiting)
	{
		logf("save: waiting creatures, most common: %s", top(byId, 8).c_str());
		logf("save: waiting creatures, cells with the most: %s", top(byCell, 8).c_str());
	}
}

bool World::applySave(const char* path)
{
	logf("save: applying %s", path);
	std::vector<std::pair<std::string, StoredCell>> keptCells;
	// (one of OpenMW's: made into ours first, in memory)
	cJSON* root = omwIs(path) ? omwConvert(*this, path) : readSave(path, &keptCells);
	if (!root)
		return false;
	std::string missing = missingAddon(root, game.addons);
	if (!missing.empty())
	{
		logf("save: %s needs the %s add-on, which this data wasn't converted with: not loaded", path, missing.c_str());
		cJSON_Delete(root);
		return false;
	}
	const cJSON* it;
	readFloats(cJSON_GetObjectItem(root, "feet"), player.feet, 3);
	player.yaw = num(root, "yaw");
	player.pitch = num(root, "pitch");
	player.vz = 0.0f;
	player.fallTop = player.feet[2];            // a load isn't a fall (it began at 0: a drop to the floor of a deep cell)
	player.landedFall = 0.0f;
	time = num(root, "time");
	gameHour = num(root, "hour", 9.0);
	dayCounted = -1;                    // (the calendar globals come from the save: no days to move them for)
	hourWritten = -1.0f;
	controlsEnabled = num(root, "controls", 1) != 0;
	jumpingEnabled = num(root, "jumping", 1) != 0;
	// (a save without these is from before they were kept: fighting and magic on, as for controls)
	fightingEnabled = num(root, "fighting", 1) != 0;
	magicEnabled = num(root, "magic", 1) != 0;
	controlsOff = (unsigned)num(root, "controlsoff");
	moveFlags.clear();
	forceSneak = false;
	menusEnabled = (unsigned)num(root, "menus");

	const cJSON* st = cJSON_GetObjectItem(root, "stats");
	stats.name = str(st, "name");
	stats.race = str(st, "race");
	stats.cls = str(st, "class");
	stats.birthsign = str(st, "birthsign");
	stats.female = num(st, "female") != 0;
	stats.level = (int)num(st, "level", 1);
	stats.levelProgress = (int)num(st, "level_progress");
	stats.healthBonus = num(st, "health_bonus");
	readFloats(cJSON_GetObjectItem(st, "skill_progress"), stats.skillProgress, 27);
	auto readInts = [](const cJSON* a, int* out, int n) {
		for (int i = 0; i < n && i < cJSON_GetArraySize(a); i++)
			out[i] = cJSON_GetArrayItem(a, i)->valueint;
	};
	stats.customClass = ClassDef();
	if (const cJSON* cc = cJSON_GetObjectItem(st, "custom_class"))
	{
		ClassDef& c = stats.customClass;
		c.id = kCustomClassId;
		c.name = str(cc, "name");
		c.desc = str(cc, "desc");
		c.specialization = (int)num(cc, "specialization");
		readInts(cJSON_GetObjectItem(cc, "attributes"), c.attributes, 2);
		readInts(cJSON_GetObjectItem(cc, "major"), c.major, 5);
		readInts(cJSON_GetObjectItem(cc, "minor"), c.minor, 5);
		c.playable = true;
		// (saves imported from the PC by an older ess.py name the class NEWCLASSID_CHARGEN, the PC game's id: it is
		// this made class)
		if (strcasecmp(stats.cls.c_str(), "NEWCLASSID_CHARGEN") == 0)
			stats.cls = kCustomClassId;
	}
	readInts(cJSON_GetObjectItem(st, "skill_bonus"), stats.skillBonus, 27);
	readInts(cJSON_GetObjectItem(st, "attr_bonus"), stats.attrBonus, 8);
	readInts(cJSON_GetObjectItem(st, "attr_ups"), stats.attrSkillUps, 8);
	std::fill(std::begin(stats.attrMost), std::end(stats.attrMost), 100);
	readInts(cJSON_GetObjectItem(st, "attr_most"), stats.attrMost, 8);
	memset(stats.attrDamage, 0, sizeof(stats.attrDamage));
	memset(stats.skillDamage, 0, sizeof(stats.skillDamage));
	readFloats(cJSON_GetObjectItem(st, "attr_damage"), stats.attrDamage, 8);
	readFloats(cJSON_GetObjectItem(st, "skill_damage"), stats.skillDamage, 27);
	memset(lastOutside, 0, sizeof(lastOutside));
	readFloats(cJSON_GetObjectItem(root, "last_outside"), lastOutside, 3);
	markCell = -1;
	if (const cJSON* mark = cJSON_GetObjectItem(root, "mark"))
	{
		markCell = cellIndex(str(mark, "cell"));
		readFloats(cJSON_GetObjectItem(mark, "pos"), markPos, 3);
		markYaw = num(mark, "yaw");
	}
	stats.booksRead.clear();
	const cJSON* book;
	cJSON_ArrayForEach(book, cJSON_GetObjectItem(st, "books_read"))
		if (cJSON_IsString(book))
			stats.booksRead.insert(book->valuestring);
	stats.spells.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(st, "spells"))
		if (cJSON_IsString(it))
			stats.spells.push_back(it->valuestring);
	stats.selectedSpell = str(st, "selected_spell");
	stats.head = str(st, "head");
	stats.hair = str(st, "hair");
	for (int k = 0; k < PlayerStats::kQuickSlots; k++)
	{
		const cJSON* q = cJSON_GetArrayItem(cJSON_GetObjectItem(st, "quick_keys"), k);
		stats.quickKeys[k] = cJSON_IsString(q) ? q->valuestring : "";
	}
	stats.powerUsedDay.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(st, "powers_used"))
		stats.powerUsedDay[it->string] = it->valueint;
	stats.castCounts.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(st, "cast_counts"))
		stats.castCounts[it->string] = it->valueint;
	int were = (int)num(st, "werewolf");
	stats.werewolf = were != 0;
	stats.werewolfAcrobatics = were == 2;
	stats.werewolfKills = (int)num(st, "werewolf_kills");
	stats.scriptEffects.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(st, "script_effects"))
		if (cJSON_GetArraySize(it) == 2)
			stats.scriptEffects.push_back({ cJSON_GetArrayItem(it, 0)->valueint, cJSON_GetArrayItem(it, 1)->valueint });
	bounty = (int)num(root, "bounty");
	pcReputation = (int)num(root, "reputation");
	pcRank.clear();
	pcFacRep.clear();
	const cJSON* f;
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "faction_ranks"))
		pcRank[f->string] = f->valueint;
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "faction_rep"))
		pcFacRep[f->string] = f->valueint;
	corprusSince = num(root, "corprus_since", -1.0);
	for (int& k : corprusKept)
		k = 0;
	readInts(cJSON_GetObjectItem(root, "corprus_kept"), corprusKept, 8);
	mapKnown.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "map_known"))
		if (cJSON_IsString(f))
			mapKnown.insert(f->valuestring);
	mapFog.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "map_fog"))
		if (cJSON_IsString(f) && strlen(f->valuestring) == (size_t)(kMapFog * kMapFog))
		{
			std::vector<u8>& g = mapFog[f->string];
			g.resize(kMapFog * kMapFog);
			for (int k = 0; k < kMapFog * kMapFog; k++)
			{
				char c = f->valuestring[k];
				g[k] = c >= 'a' ? c - 'a' + 10 : c - '0';
			}
		}
	mapFogOpenmw.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "map_fog_openmw"))
	{
		OmwFog o;
		if (f->string && !mapFog.count(f->string) && omwFogRead(f, o))
			mapFogOpenmw[f->string] = std::move(o);
	}
	mapCells.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "map_cells"))
		if (cJSON_IsNumber(f))
			mapCells.insert(f->valueint);
	// A save from before the cells were kept: the named places it knew
	if (!cJSON_GetObjectItem(root, "map_cells"))
		for (auto& c : cells)
			if (!c.interior && !c.name.empty() && mapKnown.count(lower(c.name)))
				mapCells.insert(mapCellKey(c.gx, c.gy));
	pcExpelled.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "expelled"))
		if (cJSON_IsString(f))
			pcExpelled.insert(f->valuestring);
	factionReactions.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "faction_reactions"))
		factionReactions[f->string] = f->valueint;
	crimeIdNow = (int)num(root, "crime_id", -1);
	crimeIdPaid = (int)num(root, "crime_paid", -1);
	teleportDisabled = cJSON_IsTrue(cJSON_GetObjectItem(root, "no_teleport"));
	levitationDisabled = cJSON_IsTrue(cJSON_GetObjectItem(root, "no_levitate"));
	moonRed = cJSON_IsTrue(cJSON_GetObjectItem(root, "moon_red"));
	pcTraveling = pcInJail = 0;
	waterLevels.clear();
	if (const cJSON* wl = cJSON_GetObjectItem(root, "water_levels"))
		for (const cJSON* e = wl->child; e; e = e->next)
			waterLevels[e->string] = (float)e->valuedouble;
	for (LoadedCell* l : loaded)
		if (cells[l->index].interior)
		{
			auto wl = waterLevels.find(lower(cells[l->index].name.str()));
			moveCellWater(l->cell, wl != waterLevels.end() ? wl->second : l->cell.waterZBaked);
		}
	lazyEnabled.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "lazy_enabled"))
		lazyEnabled[f->string] = cJSON_IsTrue(f);
	// ones whose cell was read already (the player's)
	for (auto it = lazyEnabled.begin(); it != lazyEnabled.end();)
	{
		int ri = findRef(it->first);
		if (ri < 0)
		{
			++it;
			continue;
		}
		setEnabled(ri, it->second);
		it = lazyEnabled.erase(it);
	}
	topicLog.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "topic_log"))
	{
		const cJSON* l;
		cJSON_ArrayForEach(l, f)
			if (cJSON_IsString(l))
				topicLog[f->string].push_back(l->valuestring);
	}
	clearedInfos.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "cleared_infos"))
		if (cJSON_IsString(f))
			clearedInfos.insert(f->valuestring);
	startScriptsDone.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "start_scripts_done"))
		if (cJSON_IsString(f))
			startScriptsDone.insert(f->valuestring);
	mapNotes.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "map_notes"))
	{
		MapNote n;
		const cJSON* c = cJSON_GetObjectItem(f, "cell");
		const cJSON* t = cJSON_GetObjectItem(f, "text");
		n.cell = cJSON_IsString(c) ? c->valuestring : "";
		n.text = cJSON_IsString(t) ? t->valuestring : "";
		n.x = (float)cJSON_GetNumberValue(cJSON_GetObjectItem(f, "x"));
		n.y = (float)cJSON_GetNumberValue(cJSON_GetObjectItem(f, "y"));
		mapNotes.push_back(n);
	}
	cellLevel.clear();
	cellRespawnAt.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "cell_respawn"))
		cellRespawnAt[f->string] = (float)f->valuedouble;
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "cell_levels"))
		cellLevel[f->string] = f->valueint;
	if (const cJSON* wx = cJSON_GetObjectItem(root, "weather"))
	{
		weatherNow = (int)num(wx, "now");
		weatherNext = (int)num(wx, "next");
		weatherBlend = (float)num(wx, "blend", 1.0);
		weatherQueued = (int)num(wx, "queued", -1);
		weatherTimer = (float)num(wx, "timer", game.weatherHours);
		weatherSeen = -1.0f;
		weatherCell = -1;
		if (weatherNext != weatherNow && weatherBlend >= 1.0f)
			weatherBlend = 0.0f;
		weatherRegion = str(wx, "region");
		forcedWeather.clear();
		regionChances.clear();
		cJSON_ArrayForEach(f, cJSON_GetObjectItem(wx, "forced"))
			forcedWeather[f->string] = f->valueint;
		cJSON_ArrayForEach(f, cJSON_GetObjectItem(wx, "chances"))
		{
			const cJSON* v;
			cJSON_ArrayForEach(v, f)
				regionChances[f->string].push_back(v->valueint);
		}
	}
	madeItems.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "made_items"))
	{
		const Object* base = game.object(str(f, "base"));
		if (!base)
			continue;
		SpellDef en;
		en.id = str(f, "ench");
		en.type = (int)num(f, "type");
		en.cost = (int)num(f, "cost");
		en.charge = (int)num(f, "charge");
		const cJSON* e;
		cJSON_ArrayForEach(e, cJSON_GetObjectItem(f, "effects"))
		{
			int v[7] = {};
			for (int k = 0; k < 7; k++)
				v[k] = cJSON_GetArrayItem(e, k) ? cJSON_GetArrayItem(e, k)->valueint : 0;
			en.effects.push_back({ v[0], v[1], v[2], v[3], v[4], v[5], v[6] });
		}
		Object o = *base;
		o.id = str(f, "id");
		o.name = str(f, "name");
		o.value = (int)num(f, "value");
		o.ench = en.id;
		o.magic = true;
		o.iconBase = base->id;
		o.script.clear();
		game.spells[en.id] = en;
		game.objects[Atom(lower(o.id))] = o;
		madeItems.push_back(lower(o.id));
	}
	madeSpells.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "made_spells"))
	{
		SpellDef sp;
		sp.id = str(f, "id");
		sp.name = str(f, "name");
		sp.type = 0;
		sp.cost = (int)num(f, "cost");
		const cJSON* e;
		cJSON_ArrayForEach(e, cJSON_GetObjectItem(f, "effects"))
		{
			int v[7] = {};
			for (int k = 0; k < 7; k++)
				v[k] = cJSON_GetArrayItem(e, k) ? cJSON_GetArrayItem(e, k)->valueint : 0;
			sp.effects.push_back({ v[0], v[1], v[2], v[3], v[4], v[5], v[6] });
		}
		game.spells[sp.id] = sp;
		madeSpells.push_back(sp.id);
	}
	brewed.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "potions"))
	{
		Object o;
		o.id = str(f, "id");
		o.type = "ALCH"; o.recType = recTypeOf(o.type.c_str());
		o.name = str(f, "name");
		o.value = (int)num(f, "value");
		o.weight = (float)num(f, "weight");
		o.icon = str(f, "icon");
		o.iconIx = (int)num(f, "icon_ix", -1);
		if (!str(f, "base").empty())
			o.iconBase = Atom(str(f, "base"));
		else
			game.madePotionLook(o);       // (brewed before potions had looks, or brought from a PC save: none in the save)
		const cJSON* e;
		cJSON_ArrayForEach(e, cJSON_GetObjectItem(f, "effects"))
		{
			SpellEffect se = {};
			se.effect = cJSON_GetArrayItem(e, 0)->valueint;
			se.skill = cJSON_GetArrayItem(e, 1)->valueint;
			se.attribute = cJSON_GetArrayItem(e, 2)->valueint;
			se.min = se.max = cJSON_GetArrayItem(e, 3)->valueint;
			se.duration = cJSON_GetArrayItem(e, 4)->valueint;
			o.effects.push_back(se);
		}
		game.objects[Atom(lower(o.id))] = o;
		brewed.push_back(lower(o.id));
	}
	stolenFrom.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "stolen_from"))
	{
		const cJSON* o;
		cJSON_ArrayForEach(o, f)
			if (cJSON_IsString(o))
				stolenFrom[f->string].push_back(o->valuestring);
	}
	stolen.clear();
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "stolen"))
		stolen[f->string] = f->valueint;
	// Running spell effects (before the stats, which they change); summons come back at the end
	effects.clear();
	std::vector<std::pair<size_t, std::string>> summons;
	cJSON_ArrayForEach(f, cJSON_GetObjectItem(root, "effects"))
	{
		ActiveEffect e = { (int)num(f, "e"), (int)num(f, "attr", -1), (int)num(f, "skill", -1),
			(float)num(f, "mag"), (float)num(f, "left"), str(f, "src") };
		e.item = str(f, "item");
		e.prev = str(f, "prev");
		e.spellId = str(f, "spell");
		if (!str(f, "summon").empty())
			summons.emplace_back(effects.size(), str(f, "summon"));
		effects.push_back(e);
	}
	recomputeStats();
	wornResisted = 0;                // (an old save's items are worked out here: nothing just went on)
	float bars[6] = { stats.health, stats.healthMax, stats.magicka, stats.magickaMax, stats.fatigue, stats.fatigueMax };
	readFloats(cJSON_GetObjectItem(st, "bars"), bars, 6);
	stats.health = bars[0];
	stats.magicka = bars[2];
	stats.fatigue = bars[4];

	inventory.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "inventory"))
	{
		inventory.push_back({ str(it, "id"), (int)num(it, "count"), num(it, "equipped") != 0, (int)num(it, "condition", -1),
			str(it, "soul"), (float)num(it, "charge", -1.0), (unsigned)num(it, "roll", 0.0) });
		// a worn constant enchantment's resisted shares (saves from before have none: resisted again on load)
		const cJSON* k = cJSON_GetObjectItem(it, "kept");
		for (int e = 0; e < 8 && cJSON_GetArraySize(k) == 8; e++)
			inventory.back().kept[e] = (short)cJSON_GetArrayItem(k, e)->valueint;
	}
	journal.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "journal"))
		journal.push_back({ str(it, "quest"), (int)num(it, "index"), str(it, "text") });
	journalIndex.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "journal_index"))
		journalIndex[it->string] = it->valueint;
	questFinished.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "quests_finished"))
		if (cJSON_IsString(it))
			questFinished.insert(it->valuestring);
	knownTopics.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "topics"))
		if (cJSON_IsString(it))
			knownTopics.insert(it->valuestring);
	// (a short or long one as OpenMW reads it: a save made while one held a record's junk float gets the cast value)
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "globals"))
	{
		auto def = game.globals.find(it->string);
		globals[it->string] = globalStoredValue(def != game.globals.end() ? def->second.type : 'f', (float)it->valuedouble);
	}

	// Objects and their scripts, grouped by cell: applied now to cells in memory, to the rest when
	// their objects are read (so a save doesn't read every cell it mentions)
	cellStates.clear();
	std::unordered_map<std::string, cJSON*> byCell;
	auto group = [&](const std::string& file, const char* kind) {
		cJSON*& g = byCell[file];
		if (!g)
		{
			g = cJSON_CreateObject();
			cJSON_AddArrayToObject(g, "refs");
			cJSON_AddArrayToObject(g, "scripts");
		}
		return cJSON_GetObjectItem(g, kind);
	};
	deadCounts.clear();
	const cJSON* dcs = cJSON_GetObjectItem(root, "dead_counts");
	cJSON_ArrayForEach(it, dcs)
		deadCounts[it->string] = it->valueint;
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "refs"))
	{
		cJSON_AddItemToArray(group(str(it, "c"), "refs"), cJSON_Duplicate(it, true));
		if (!dcs && num(it, "dead") != 0)
			deadCounts[str(it, "id")]++;          // saves from before dead_counts
	}
	// Global scripts and carried items' replace the running ones; objects' go with their cell
	std::vector<ScriptInstance> kept;
	for (auto& s : scripts)
		if (s.ref >= 0 && s.item.empty())
			kept.push_back(std::move(s));
	scripts = std::move(kept);
	rebuildScriptIndex();
	int skipped = 0;
	std::vector<std::pair<size_t, std::pair<std::string, int>>> targets;     // global scripts' references, found below
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "scripts"))
	{
		std::string item = str(it, "item");
		if (num(it, "ref", -1) >= 0 && item.empty())
		{
			cJSON_AddItemToArray(group(str(it, "ref_c"), "scripts"), cJSON_Duplicate(it, true));
			continue;
		}
		const Script* s = game.script(lower(str(it, "name")));
		if (!s)
		{
			skipped++;
			continue;
		}
		ScriptInstance inst;
		inst.script = s;
		inst.item = item;
		inst.running = num(it, "running", 1) != 0;
		inst.locals.assign(s->localNames.size(), 0.0f);
		readFloats(cJSON_GetObjectItem(it, "locals"), inst.locals.data(), inst.locals.size());
		if (item.empty() && cJSON_GetObjectItem(it, "tgt_c"))
			targets.emplace_back(scripts.size(), std::make_pair(str(it, "tgt_c"), (int)num(it, "tgt_i")));
		scripts.push_back(std::move(inst));
	}
	for (auto& g : byCell)
	{
		char* t = cJSON_PrintUnformatted(g.second);
		storeCellState(g.first, t ? t : "");
		free(t);
		cJSON_Delete(g.second);
	}
	// (version 2: the cells out of memory, as they were kept)
	for (auto& k : keptCells)
	{
		if (cellStates.count(k.first))
		{
			logf("save: %s is in the save twice: its kept block skipped", k.first.c_str());
			continue;
		}
		cellStates[k.first] = std::move(k.second);
	}
	keptCells.clear();
	for (size_t c = 0; c < cells.size(); c++)
		if (cells[c].refsLoaded)
			applyCellState(c);
	// Placed creatures: at once where their cell's objects are in memory, else when it is read
	pendingSpawns.clear();
	int placedNow = 0;
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "placed"))
	{
		PendingSpawn p = { str(it, "id"), str(it, "c"), {}, (float)num(it, "yaw"), (float)num(it, "health"),
			num(it, "dead") != 0, false, {} };
		readFloats(cJSON_GetObjectItem(it, "pos"), p.pos, 3);
		// (a save from before these were kept has none: its people roll their lists again, as they did)
		if (const cJSON* held = cJSON_GetObjectItem(it, "contents"))
		{
			readContentsState(held, p.contents);
			p.hasContents = true;
		}
		int c = cellIndex(p.cell);
		if (c >= 0 && cells[c].refsLoaded)
		{
			int ri = placeObject(p.id, c, p.pos, p.yaw, p.hasContents ? &p.contents : nullptr);
			if (ri >= 0 && refs[ri].actor >= 0)
			{
				refs[ri].health = p.health;
				refs[ri].dead = p.dead;
			}
			placedNow++;
		}
		else
			pendingSpawns.push_back(p);
	}
	logPlacedReport(placedNow);
	droppedWaiting.clear();
	cJSON_ArrayForEach(it, cJSON_GetObjectItem(root, "dropped"))
	{
		DroppedItem d;
		d.item = { str(it, "id"), (int)num(it, "n", 1), false, (int)num(it, "cond", -1), str(it, "soul"),
			(float)num(it, "charge", -1.0) };
		d.cell = str(it, "c");
		d.yaw = (float)num(it, "yaw");
		d.tilt = (float)num(it, "tilt");
		d.spin = (float)num(it, "spin");
		readFloats(cJSON_GetObjectItem(it, "pos"), d.pos, 3);
		int c = cellIndex(d.cell);
		if (c >= 0 && cells[c].refsLoaded)
			dropItem(d.item, d.pos, d.yaw, c, d.tilt, d.spin);
		else
			droppedWaiting.push_back(d);
	}
	// Cells with references moved into a place loaded now are read, so those stand where they were moved to (the rest
	// as their place loads, World::readMovedIn: read whole here, thirteen far cells filled an Old 3DS's heap)
	for (size_t c = 0; c < cells.size(); c++)
		if (cells[c].live)
			readMovedIn((int)c);
	// Global scripts started on an object: it is read if need be
	for (auto& t : targets)
	{
		int c = cellIndex(t.second.first);
		if (c >= 0 && ensureRefs(c) && t.second.second >= 0 && t.second.second < cells[c].refCount)
			scripts[t.first].target = cells[c].refBase + t.second.second;
	}
	cJSON_Delete(root);

	streamExterior(true);          // outdoors: the cells around the saved position
	if (current >= 0 && !cells[current].interior && cells[current].live)
		loadCellsNear(player.feet, kExteriorFogStart);    // (as World::enterCell)
	refreshHidden();
	// Summoned creatures of running spells appear beside the player again
	for (size_t k = 0; k < summons.size(); k++)
	{
		ActiveEffect& e = effects[summons[k].first];
		float a = player.yaw + 0.6f * (k % 2 ? 1.0f : -1.0f);
		float pos[3] = { player.feet[0] + sinf(a) * 128.0f, player.feet[1] + cosf(a) * 128.0f, player.feet[2] };
		e.ref = spawnActor(summons[k].second, pos, player.yaw);
		if (e.ref < 0)
		{
			e.remaining = 0.0f;       // ends at once
			continue;
		}
		refs[e.ref].ally = true;
		refs[e.ref].aiPackage = AIPKG_FOLLOW;
		refs[e.ref].aiTarget = "player";
	}
	refreshStats();                // worn constant enchantments (the inventory came after the stats)
	for (size_t i = 0; i < refs.size(); i++)
		if (active(i))
			syncActor(i);
	terrainWatchLoaded();
	logf("save: loaded %s, %s at %.0f %.0f %.0f%s", path, cellName().c_str(), player.feet[0], player.feet[1],
		player.feet[2], skipped ? " (some entries no longer match the data)" : "");
	return true;
}

bool Session::start(const char* dataDir, const std::string& startCell, const char* savePathIn)
{
	savePath = savePathIn;
	MARK("load settings");
	loadSettings();
	w.memoryLowHook = [this](bool force) { relieveMemory(force); };
	MARK("sound volumes");
	audioSetScales(effectsVolume / 100.0f, musicVolume / 100.0f);
	MARK("shimmer frames");
	rendererLoadCaustics(dataDir);
	rendererLoadWaterFrames(dataDir, 0.0f);
	MARK("game data");
	// A save asked for that is there but won't read (damaged, or a newer version): nothing starts, the caller goes back
	// to the title. A new game in its place autosaved over the player's save at the first door
	bool asked = savePath && startCell.empty();
	std::string savedCell = asked ? World::savedCell(savePath) : "";
	struct stat st;
	if (asked && savedCell.empty() && stat(savePath, &st) == 0)
	{
		logf("save: %s won't read: not started", savePath);
		saveUnreadable = true;
		return false;
	}
	if (!savedCell.empty())
	{
		if (!w.load(dataDir, savedCell))
			return false;
		rendererLoadWaterFrames(dataDir, w.game.waterFps);
		if (w.cellIndex(savedCell) == w.current && w.applySave(savePath))
		{
			// An Old 3DS: the far places read only to put the save's changes in (people moved elsewhere, objects global
			// scripts run on) go again before play, as at a far trip. Kept, thirteen of them, 2,800 objects, took the
			// heap from 27 MB to 37 MB, and the next cells had no room
			if (g_profile.cleanAtDoors)
				cleanForLoad();
			startGameScripts();          // saves from before Main ran get it now
			playMusic(false);
			notify("Game loaded.");
			fromOpenmw = omwIs(savePath);
			return true;
		}
		logf("save: could not continue in %s: not started", savedCell.c_str());
		saveNeeds = w.saveMissingAddon(savePath);
		w.freeAll();
		saveUnreadable = true;
		return false;
	}
	if (!w.load(dataDir, startCell))
		return false;
	rendererLoadWaterFrames(dataDir, w.game.waterFps);
	giveItems(w.game.startItems);
	startGameScripts();
	if (!w.isStartCell() || !w.game.chargen)
	{
		skipChargen();
		playMusic(false);
		return true;
	}
	if (!autotest)
		playMovie("mw_intro");
	w.menusEnabled = 0;
	Scene scene = w.scene();
	playerSpawn(w.player, scene, w.here().spawn, w.here().yaw, 0.0f);
	// A new game as OpenMW starts one (World::startNewGame): CharGenState 1, then the global scripts run five times
	// before the first frame. Main starts Startup, VampireCheck and CharGen; CharGen turns the controls off (the
	// player lies still in the hold until the walking guard's script, CharGenWalkNPC, gives them back), puts the
	// player in the prison ship's hold, makes the Bitter Coast cloudy, sets CharGenState to 10 and stops
	w.globals["chargenstate"] = 1.0f;
	for (int i = 0; i < 5; i++)
		scriptsRun(w, *this, 0.0f, true);
	// Waking in the prison ship's hold (the level's start cell, where CharGen's PositionCell puts the
	// player): Jiub's script asks the name, the guards' scripts bring the race menu and the way out.
	// A level built before the ship was in (start cell: the census office) still opens both menus. The ship is
	// known by Jiub ("chargen name") being there: a translated Morrowind.esm renames the cell, not its people
	bool ship = false;
	for (auto& r : w.refs)
		if (r.cell == w.current && r.idLower == std::string("chargen name"))
			ship = true;
	if (!ship)
	{
		pendingMenus.push_back(SMENU_NAME);
		pendingMenus.push_back(SMENU_RACE);
	}
	// the intro movie's sound plays on the music channel; the music starts when it ends (stopMovie)
	if (!moviePlaying())
		playMusic(false);
	return true;
}

// The game's own global scripts, as Morrowind starts them for a new game: Main always runs (it
// re-rolls Random100 every frame); at New Game it starts Startup (disables some hundred quest people
// and things until their quests bring them in) and VampireCheck (the blood diseases' third night).
// Main's CharGen start is left out: character creation here is the menus'. A save without Main
// (made before it ran) gets all three once.
void Session::startGameScripts()
{
	// The data's start scripts (Tribunal's: TribunalMain, MarkTRStartScript, TribFabAttackCheck), each once a game:
	// at New Game as OpenMW's addStartup, and in a save made before the add-on was there when it is first loaded with it
	for (auto& name : w.game.startScripts)
		if (!w.startScriptsDone.count(name))
		{
			logf("script: starting %s (a start script)", name.c_str());
			w.startGlobalScript(name);
			w.startScriptsDone.insert(name);
		}
	for (auto& s : w.scripts)
		if (s.ref < 0 && s.item.empty() && s.script && lower(s.script->name) == "main")
			return;
	logf("script: starting Main, Startup, VampireCheck");
	w.startGlobalScript("Main");
	w.startGlobalScript("Startup");
	auto pv = w.globals.find("pcvampire");
	if (pv == w.globals.end() || pv->second == 0.0f)
		w.startGlobalScript("VampireCheck");
}

void Session::giveItems(const std::vector<std::pair<int, std::string>>& items)
{
	for (auto& it : items)
	{
		const Object* o = w.game.object(it.second);
		if (!o)
			continue;
		w.addItem(it.second, it.first);
		bool wear = o->recType == REC_CLOT || o->recType == REC_ARMO;
		if (o->recType == REC_WEAP)
		{
			wear = true;
			for (auto& inv : w.inventory)
				if (inv.equipped && w.game.object(inv.id) && w.game.object(inv.id)->recType == REC_WEAP)
					wear = false;
		}
		if (wear)
			for (auto& inv : w.inventory)
				if (inv.id == it.second)
					inv.equipped = true;
	}
}

// A new character's own spells: the PC Start spells their class and race make castable (autocalc)
void Session::givePlayerStartSpells()
{
	w.recomputeStats();
	int attrs[8], skills[27];
	for (int k = 0; k < 8; k++)
		attrs[k] = w.stats.attributes[k];
	for (int k = 0; k < 27; k++)
		skills[k] = w.stats.skills[k];
	int n = 0;
	for (auto& id : w.game.autoCalcSpells(attrs, skills, true, w.race()))
	{
		std::string l = lower(id);
		if (std::find(w.stats.spells.begin(), w.stats.spells.end(), l) == w.stats.spells.end())
		{
			w.stats.spells.push_back(l);
			n++;
		}
	}
	logf("chargen: %d starting spells", n);
}

void Session::skipChargen()
{
	giveItems(w.game.skipChargenItems);
	w.globals["chargenstate"] = -1.0f;
	w.controlsEnabled = w.jumpingEnabled = w.fightingEnabled = w.magicEnabled = true;
	w.controlsOff = 0;
	w.menusEnabled = MENU_STATS | MENU_INVENTORY | MENU_MAGIC | MENU_MAP | MENU_REST;
	for (auto& c : w.game.classes)
		if (c.playable)
		{
			w.stats.cls = c.id;
			break;
		}
	if (!w.game.birthsigns.empty())
		w.stats.birthsign = w.game.birthsigns[0].id;
	w.recomputeStats();
	givePlayerStartSpells();

	// A level without character creation has its own starting spot; otherwise stand outside a door
	int door = -1;
	for (size_t i = 0; i < w.refs.size() && w.game.chargen; i++)
	{
		const Ref& r = w.refs[i];
		if (!r.hasDest || lower(r.destCell) != lower(w.cellName()) || r.cell == w.current)
			continue;
		if (door < 0 || r.idLower == "chargen exit door")
			door = i;
	}
	auto town = w.game.townSpawns.find(lower(w.cellName()));
	if (door < 0 && town != w.game.townSpawns.end())
	{
		// A town's street, in front of one of its doors (the converter picked it)
		const std::vector<float>& t = town->second;
		float eye[3] = { t[0], t[1], t[2] + PLAYER_EYE_HEIGHT };
		w.player.feet[0] = eye[0];
		w.player.feet[1] = eye[1];
		w.streamExterior(true);
		Scene scene = w.scene();
		playerSpawn(w.player, scene, eye, t[3], 0.0f);
	}
	else if (door >= 0)
	{
		const Ref& r = w.refs[door];
		float eye[3] = { r.destPos[0], r.destPos[1], r.destPos[2] + PLAYER_EYE_HEIGHT };
		w.player.feet[0] = eye[0];
		w.player.feet[1] = eye[1];
		w.streamExterior(true);
		Scene scene = w.scene();
		playerSpawn(w.player, scene, eye, r.destRot[2], 0.0f);
	}
	else
	{
		Scene scene = w.scene();
		playerSpawn(w.player, scene, w.here().spawn, w.here().yaw, 0.0f);
	}
	// What character creation's scripts leave behind, set on each object as its cell is read in (reading the Census Office's
	// references in here made its exit door the start, in the walled yard behind it): see World::postChargenRef
	w.postChargen = true;
	for (Ref& r : w.refs)
		w.postChargenRef(r);
	logf("start: %s, chargen skipped, feet %.0f %.0f %.0f", w.cellName().c_str(),
		w.player.feet[0], w.player.feet[1], w.player.feet[2]);
}

bool Session::save()
{
	if (!savePath)
		return false;
	bool ok = w.saveGame(savePath) == SAVE_WRITTEN;
	lastSaveMs = sysTimeMs();
	notify(ok ? "Game saved." : "Saving failed.");
	return ok;
}

// The door's autosave: built now, behind the door's loading screen, and written by the writer thread while play goes
// on (the write took seconds on a full card, tens at its worst, with the player held at the door). The finished write
// reports through pollSaveWriter; where no thread runs (the native build) it is written on the spot instead
void Session::adoptOpenmw()
{
	if (!fromOpenmw)
		return;
	fromOpenmw = false;
	if (g_omwLeftOut)
		notify("What mods had added was left out.");
	if (keepAutosave(dataDir))
	{
		autosaveIsImport();
		autosave();
	}
	else
		notify("The last autosave couldn't be kept. Save this game before going on.");
}

void Session::autosave()
{
	if (!savePath)
		return;
	SaveOutcome out = w.saveGame(savePath, false, true);
	lastSaveMs = sysTimeMs();
	if (out == SAVE_WRITTEN)
		notify("Game saved.");
	else if (out == SAVE_FAILED)
		notify("Saving failed.");
}

// Finished background writes, on the main thread: the save's meta line and the notice
void Session::pollSaveWriter()
{
	std::vector<SaveReport> done;
	sysLock(&s_saveLock);
	done.swap(s_saveReports);
	sysUnlock(&s_saveLock);
	for (const SaveReport& r : done)
	{
		if (r.ok)
			writeSaveMeta(r.path.c_str(), r.name, r.place, r.level, sysTimeMs());
		notify(r.ok ? "Game saved." : "Saving failed.");
		// (a New save made on the Saves screen: in its list once it is on the card, as makeSave put it when it waited)
		if (r.ok && r.keep)
		{
			addSaveToList(saveList);
			if (!saveFilter.name.empty() && saveFilter.name != g_lastSaveInfo.name)
				saveFilter.name = g_lastSaveInfo.name;
		}
	}
}

// (#39) An OpenMW map waiting for its interior (World::mapFogOpenmw): {"b": its bounds, "a": its north angle, "c": the centre
// it turns round, "r": a picture's width, "t": [[x, y, one hex digit a square], ...]}
cJSON* World::omwFogJson(const OmwFog& f)
{
	cJSON* j = cJSON_CreateObject();
	cJSON_AddItemToObject(j, "b", cJSON_CreateFloatArray(f.bounds, 4));
	cJSON_AddNumberToObject(j, "a", f.angle);
	cJSON_AddItemToObject(j, "c", cJSON_CreateFloatArray(f.center, 2));
	cJSON_AddNumberToObject(j, "r", f.res);
	cJSON* t = cJSON_AddArrayToObject(j, "t");
	for (size_t k = 0; k < f.tex.size() && 2 * k + 1 < f.at.size(); k++)
	{
		std::string hex(f.tex[k].size(), '0');
		for (size_t q = 0; q < hex.size(); q++)
			hex[q] = "0123456789abcdef"[f.tex[k][q] & 15];
		cJSON* e = cJSON_CreateArray();
		cJSON_AddItemToArray(e, cJSON_CreateNumber(f.at[2 * k]));
		cJSON_AddItemToArray(e, cJSON_CreateNumber(f.at[2 * k + 1]));
		cJSON_AddItemToArray(e, cJSON_CreateString(hex.c_str()));
		cJSON_AddItemToArray(t, e);
	}
	return j;
}

bool World::omwFogRead(const cJSON* j, OmwFog& f)
{
	const cJSON *b = cJSON_GetObjectItem(j, "b"), *c = cJSON_GetObjectItem(j, "c"), *a = cJSON_GetObjectItem(j, "a"),
		*r = cJSON_GetObjectItem(j, "r");
	if (cJSON_GetArraySize(b) != 4 || cJSON_GetArraySize(c) != 2 || !cJSON_IsNumber(a) || !cJSON_IsNumber(r))
		return false;
	for (int k = 0; k < 4; k++)
		f.bounds[k] = (float)cJSON_GetArrayItem(b, k)->valuedouble;
	for (int k = 0; k < 2; k++)
		f.center[k] = (float)cJSON_GetArrayItem(c, k)->valuedouble;
	f.angle = (float)a->valuedouble;
	f.res = r->valueint;
	if (f.res < 2 || f.res > 256 || !std::isfinite(f.angle) || !std::isfinite(f.bounds[0] + f.bounds[1] + f.center[0] + f.center[1]))
		return false;
	const cJSON* e;
	cJSON_ArrayForEach(e, cJSON_GetObjectItem(j, "t"))
	{
		const cJSON* hex = cJSON_GetArrayItem(e, 2);
		if (cJSON_GetArraySize(e) != 3 || !cJSON_IsString(hex) || strlen(hex->valuestring) != (size_t)(f.res * f.res))
			continue;
		std::vector<u8> squares(f.res * f.res);
		for (size_t q = 0; q < squares.size(); q++)
		{
			char ch = hex->valuestring[q];
			squares[q] = ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= '0' && ch <= '9' ? ch - '0' : 15;
		}
		f.at.push_back(cJSON_GetArrayItem(e, 0)->valueint);
		f.at.push_back(cJSON_GetArrayItem(e, 1)->valueint);
		f.tex.push_back(std::move(squares));
	}
	return !f.tex.empty();
}
