#include "mwrender/objects.hpp"
#include "components/vfs/manager.hpp"
#include "platform/gpumem.hpp"
#include <sys/stat.h>
#include "components/misc/planes.hpp"
#include "components/files/datapath.hpp"

#include <algorithm>
#include <list>
#include <unordered_map>
#include <cstdio>
#include <cstring>
#include <tex3ds.h>

#include "platform/console.hpp"
#include "platform/linear.hpp"
#include "components/debug/debuglog.hpp"
#include "platform/memstat.hpp"
#include "components/files/zfile.hpp"

struct __attribute__((packed)) CellHeader
{
	char magic[4];
	u32 version, flags;
	float spawn[3], yaw, pitch;
	u8 ambient[4], fog[4];
	float fogDensity;
};

struct __attribute__((packed)) CellHeaderV4
{
	float fogStart, fogEnd, waterZ;
	float bounds[4];
};

struct __attribute__((packed)) BatchHeader
{
	s32 tex;
	u8 flags, alphaRef;
	u16 pad;              // v4: maximum draw distance / 8
	u32 numVerts, numIndices;
};

// The converter's own pictures are DDS files laid over Data Files (tools/convert/vita.py): <data>/art/water/water00.t3x is
// vitawind/art/water/water00.dds there. Its Data Files key, else "" (a 3DS .t3x in the data folder)
static std::string madePictureKey(const char* path)
{
	size_t n = strlen(path);
	if (!Vfs::ready() || n < 4 || strcasecmp(path + n - 4, ".t3x") != 0)
		return "";
	// (the data folder's own path may hold any number of folders: the picture's name is what is left after it)
	for (const char* p = path; p; p = strchr(p, '/'))
	{
		if (*p == '/')
			p++;
		std::string key = "vitawind/" + std::string(p, path + n - 4 - p) + ".dds";
		if (Vfs::exists(key))
			return key;
	}
	return "";
}

bool texImportFile(C3D_Tex* tex, const char* path)
{
	MarkScope mark("texture read");
	std::string made = madePictureKey(path);
	if (!made.empty())
		return C3D_TexFromPicture(tex, made.c_str());
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(f, tex, nullptr, false);
	fclose(f);
	if (!t3x)
		return false;
	Tex3DS_TextureFree(t3x);
	return true;
}

static bool loadTexture(C3D_Tex* tex, const char* path)
{
	if (!texImportFile(tex, path))
		return false;
	C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetFilterMipmap(tex, GPU_LINEAR);
	return true;
}

// A blended batch's triangles whose three corners are fully see-through add nothing to the picture but cost the GPU
// their fill: the sky dome's rings below the horizon (its share of the sky's colour is 0 there) cover half the screen.
// They are left out of the index list (the colour's alpha is a vertex's last byte)
static void trimClearTriangles(CellBatch& b)
{
	if (!(b.flags & BATCH_BLEND) || !b.verts || !b.indices)
		return;
	const u8* v = (const u8*)b.verts;
	auto clear = [&](u16 i) { return i >= b.numVerts || v[i * b.stride + b.stride - 1] == 0; };
	u32 kept = 0;
	for (u32 t = 0; t + 2 < b.numIndices; t += 3)
	{
		if (clear(b.indices[t]) && clear(b.indices[t + 1]) && clear(b.indices[t + 2]))
			continue;
		for (int k = 0; k < 3; k++)
			b.indices[kept + k] = b.indices[t + k];
		kept += 3;
	}
	if (kept == b.numIndices)
		return;
	b.numIndices = kept;
	gpuMemFlush(b.indices, kept * 2);
}

// shared: a shared model's batches (format 11), 12-byte vertices without colour
static bool readBatches(FILE* f, std::vector<CellBatch>& out, Cell& cell, u32 version, bool shared = false)
{
	u32 count = 0;
	if (fread(&count, 4, 1, f) != 1)
		return false;
	// (a big interior's are one 160 KB block: if the heap has none, the load fails and waits, rather than `new` stopping the game)
	if (!tryReserve(out, out.size() + count))
		return false;
	GpuStage stage;
	for (u32 i = 0; i < count; i++)
	{
		BatchHeader bh;
		if (fread(&bh, sizeof(bh), 1, f) != 1)
		{
			logf("cell: truncated at batch %lu", i);
			return false;
		}
		CellBatch b = { bh.tex, bh.flags, bh.alphaRef, bh.numVerts, bh.numIndices, nullptr, nullptr, {}, {},
			version >= 4 ? bh.pad * 8.0f : 0.0f };
		if (version >= 4)
		{
			fread(b.bmin, 4, 3, f);
			fread(b.bmax, 4, 3, f);
		}
		if (version >= 5)
		{
			// Quantized vertices: pos = offset + s16 * scale, uv = s16 * uvScale
			fread(b.posOffset, 4, 3, f);
			fread(b.posScale, 4, 3, f);
			fread(b.uvScale, 4, 2, f);
			b.stride = shared ? CELL_VERTEX_SIZE_SHARED : CELL_VERTEX_SIZE_PACKED;
			if (version >= 8)
			{
				fread(&b.flipFrames, 1, 1, f);
				fread(&b.flipCols, 1, 1, f);
				fread(&b.flipRows, 1, 1, f);
				fread(&b.flipFps, 1, 1, f);
			}
			if (version >= 9)
			{
				s16 su = 0, sv = 0;
				fread(&su, 2, 1, f);
				fread(&sv, 2, 1, f);
				b.scrollU = su / 256.0f;
				b.scrollV = sv / 256.0f;
			}
			if (version >= 10)
			{
				// The lamp light's colour; the vertices' w is its brightness (convert_cell.py lamp_channel)
				u8 lamp[4] = { 0, 0, 0, 0 };
				fread(lamp, 1, 4, f);
				for (int k = 0; k < 3; k++)
					b.lamp[k] = lamp[k] / 255.0f;
				b.side = lamp[3] != 0;     // (the colours' alpha is the side light's facing: convert_cell.py side_facing)
			}
		}
		else
		{
			// Older files have no bounds: never culled
			b.bmin[0] = b.bmin[1] = b.bmin[2] = -1e9f;
			b.bmax[0] = b.bmax[1] = b.bmax[2] = 1e9f;
		}
		u32 vbytes = bh.numVerts * b.stride, ibytes = bh.numIndices * 2;
		if (bh.numIndices < 3 || bh.numVerts == 0)
		{
			// Nothing to draw (a draw of no triangles would hang the GPU): kept without buffers, so
			// references' batch numbers still match, and never drawn
			fseek(f, vbytes + ibytes + ((bh.numIndices & 1) ? 2 : 0), SEEK_CUR);
			logf("cell: empty batch %lu", i);
			b.numIndices = 0;
			out.push_back(b);
			continue;
		}
		b.verts = lockedLinearAlloc(vbytes);
		b.indices = (u16*)lockedLinearAlloc(ibytes);
		if (!b.verts || !b.indices)
		{
			logf("cell: out of linear memory at batch %lu (%lu KB free)", i, gpuMemAvail() / 1024);
			lockedLinearFree(b.verts);
			lockedLinearFree(b.indices);
			return false;
		}
		// (read and decoded in cached memory, then copied to the GPU's in one pass: GpuStage)
		u8* sv = stage.get(vbytes + ibytes);
		u8* vd = sv ? sv : (u8*)b.verts;
		u8* id = sv ? sv + vbytes : (u8*)b.indices;
		fread(vd, vbytes, 1, f);
		fread(id, ibytes, 1, f);
		if (version >= 7)
		{
			// Planes, positions and indices as differences (components/misc/planes.hpp)
			unplane(vd, bh.numVerts, b.stride);
			for (int k = 0; k < 3; k++)
				undelta16(vd, bh.numVerts, b.stride, k * 2);
			unpackInts(id, bh.numIndices, 2);
		}
		if (sv)
		{
			memcpy(b.verts, vd, vbytes);
			memcpy(b.indices, id, ibytes);
		}
		// The CPU wrote them through its data cache: the GPU reads memory, so write it back first
		// (without this a real 3DS draws from stale memory and can hang; emulators have no cache)
		gpuMemFlush(b.verts, vbytes);
		gpuMemFlush(b.indices, ibytes);
		if (bh.numIndices & 1)
			fseek(f, 2, SEEK_CUR);
		cell.geometryBytes += vbytes + ibytes;
		cell.numTris += bh.numIndices / 3;
		out.push_back(b);
	}
	return true;
}

// Format 11's shared models (objects.hpp SharedModel): each one's batches, its placements, then their colours
static bool readShared(FILE* f, Cell& cell, u32 version)
{
	u32 count = 0;
	if (fread(&count, 4, 1, f) != 1 || !tryReserve(cell.models, count))
		return false;
	for (u32 k = 0; k < count; k++)
	{
		SharedModel sm;
		sm.firstBatch = cell.shared.size();
		if (!readBatches(f, cell.shared, cell, version, true))
			return false;
		sm.numBatches = cell.shared.size() - sm.firstBatch;
		for (u32 j = sm.firstBatch; j < cell.shared.size(); j++)
		{
			cell.shared[j].colorAt = sm.numVerts;
			sm.numVerts += cell.shared[j].numVerts;
		}
		u32 n = 0;
		fread(&n, 4, 1, f);
		if (!tryReserve(cell.places, cell.places.size() + n))
			return false;
		sm.firstPlace = cell.places.size();
		sm.numPlaces = n;
		for (u32 i = 0; i < n; i++)
		{
			SharedPlace p;
			fread(p.m, 4, 12, f);
			fread(p.bmin, 4, 3, f);
			fread(p.bmax, 4, 3, f);
			fread(&p.maxDist, 4, 1, f);
			u32 ref = 0;
			fread(&ref, 4, 1, f);
			p.ref = (int)ref;
			p.model = k;
			cell.places.push_back(p);
		}
		fread(&sm.sets, 4, 1, f);
		if (sm.sets != 1 && sm.sets != n)
		{
			logf("cell: shared model %lu has %lu colour sets for %lu placements", k, sm.sets, n);
			return false;
		}
		u32 bytes = sm.sets * sm.numVerts * 4;
		if (bytes)
		{
			sm.colors = (u8*)lockedLinearAlloc(bytes);
			if (!sm.colors)
			{
				logf("cell: out of linear memory at shared model %lu (%lu KB free)", k, gpuMemAvail() / 1024);
				return false;
			}
			GpuStage stage;
			u8* sc = stage.get(bytes);
			fread(sc ? sc : sm.colors, bytes, 1, f);
			unplane(sc ? sc : sm.colors, sm.sets * sm.numVerts, 4);
			if (sc)
				memcpy(sm.colors, sc, bytes);
			gpuMemFlush(sm.colors, bytes);
			cell.geometryBytes += bytes;
		}
		cell.models.push_back(sm);
	}
	return true;
}

volatile bool g_streamCancel = false;

// Holds a TextureCache's own lock for a scope (the map and the entries are shared between the
// main and the streaming thread). Taken before any linear-heap lock, never after one.
struct CacheGuard
{
	SysLock* l;
	CacheGuard(SysLock* lock) : l(lock) { sysLock(l); }
	~CacheGuard() { sysUnlock(l); }
};

// A failed texture is tried again up to 3 times: the first failure is often linear memory full at that
// moment, and a cached failure kept the weapon or hair white for good.
// Called with the cache's lock held; the SD read runs without it (the main thread takes it for
// first-person pieces, the sky and the retries, and waited out the streaming thread's reads). The
// texture loads into a copy that goes in under the lock. The caller holds a reference, so the entry
// outlives the read; when both threads loaded it meanwhile, the second copy is dropped
// The Vita converter's texture names (tools/convert/vita.py): Morrowind's own picture by its Data Files path
// ("textures/tx_wood.dds"), or a picture the converter made, which keeps its 3DS name ("vfx_bolt_w.t3x") and lives in
// <data>/files/vitawind/tex/<stem>.dds. The Data Files key, else "" (a 3DS .t3x in tex/)
static std::string vitaTextureKey(const std::string& name)
{
	size_t n = name.size();
	auto ends = [&](const char* x) { size_t k = strlen(x); return n >= k && strcasecmp(name.c_str() + n - k, x) == 0; };
	if (ends(".dds") || ends(".tga") || ends(".bmp"))
		return name;
	if (ends(".t3x") && Vfs::ready())
	{
		std::string made = "vitawind/tex/" + name.substr(0, n - 4) + ".dds";
		if (Vfs::exists(made))
			return made;
	}
	return "";
}

// Textures read again after being let go (the measurement a kept-textures cache would be judged by): each texture
// freed is remembered by name with when and its size; one loaded again later is counted with how long it had been gone
// and what the reload cost. Logged every 10 s (textureRereadLog). Under the cache's lock, as acquire and release are
namespace
{
struct Freed { u64 at; u32 bytes; };
std::unordered_map<std::string, Freed> s_freed;
struct TexCounts
{
	u32 loads = 0, loadKB = 0, loadUs = 0;
	u32 again = 0, againKB = 0, againUs = 0, within[4] = {};      // (within 10 s, 1 min, 5 min, later)
	u32 freed = 0, freedKB = 0;
};
TexCounts s_tex, s_texAll;

void noteFreed(const std::string& name, u32 bytes)
{
	if (s_freed.size() >= 8192)
	{
		// (the older half forgotten: a texture gone that long would be counted "later" anyway)
		std::vector<u64> ats;
		ats.reserve(s_freed.size());
		for (auto& f : s_freed)
			ats.push_back(f.second.at);
		std::nth_element(ats.begin(), ats.begin() + ats.size() / 2, ats.end());
		const u64 cut = ats[ats.size() / 2];
		for (auto it = s_freed.begin(); it != s_freed.end();)
			it = it->second.at < cut ? s_freed.erase(it) : std::next(it);
	}
	s_freed[name] = Freed{ sysTimeMs(), bytes };
	s_tex.freed++;
	s_tex.freedKB += bytes >> 10;
}

void noteLoaded(const std::string& name, u32 bytes, u64 ticks)
{
	const u32 us = (u32)(ticks * 1000000ULL / kSysTickHz);
	s_tex.loads++;
	s_tex.loadKB += bytes >> 10;
	s_tex.loadUs += us;
	auto it = s_freed.find(name);
	if (it == s_freed.end())
		return;
	const u64 gone = sysTimeMs() - it->second.at;
	s_tex.again++;
	s_tex.againKB += bytes >> 10;
	s_tex.againUs += us;
	s_tex.within[gone < 10000 ? 0 : gone < 60000 ? 1 : gone < 300000 ? 2 : 3]++;
	s_freed.erase(it);
}
}

// (#36) Textures kept after the last cell let them go, to be taken again without a read: a cell walked away from and
// back to, the ring past the loaded cells turning over, and above all a reload, whose old session lets every texture go
// and whose new one reads most of them again (the long #35 session: 2059 of its 3267 texture loads were ones let go
// before, 39 MB and 11.6 s of reading). Graphics memory is 128 MB and the game kept 42 MB of it free at its fullest, so
// up to kKeptMax are kept, the oldest given back first whenever free graphics memory would fall under kKeptFloor (when a
// texture is taken or let go, and every 3 s: World::retryMissingTextures). They outlive the session, as the distant land
// does: the cache takes from them before it reads. Not on a 3DS (its memory is spoken for). ux0:data/vitawind/
// nokeeptextures present: let go at once, as before #36. Under the kept list's own lock, taken inside the cache's. (A
// kept texture is a copy of the entry's C3D_Tex: nothing holds a cell texture's address, only the interface's, the map's
// and the water's are on platform/linear.cpp's list to move to CDRAM)
namespace
{
const u32 kKeptMax = 32u << 20, kKeptFloor = 40u << 20;
struct Kept { std::string name; C3D_Tex tex; u32 bytes; };
std::list<Kept> s_kept;                                   // oldest first
std::unordered_map<std::string, std::list<Kept>::iterator> s_keptAt;
u32 s_keptBytes = 0;
SysLock s_keptLock = {};
struct KeptCounts { u32 hits = 0, hitKB = 0, given = 0, givenKB = 0; };
KeptCounts s_keptCounts, s_keptAll;
}
bool g_keepTextures = true;

// Gives back the oldest until there is room (want: bytes about to be kept); returns the bytes given back. Caller holds
// s_keptLock
static u32 keptTrimLocked(u32 want)
{
	const u32 avail = (u32)gpuMemAvail();
	// (given back memory comes back once the GPU is done with it: what is given now is counted as back already)
	u32 back = 0;
	while (!s_kept.empty() && (s_keptBytes + want > kKeptMax || avail + back < kKeptFloor + want))
	{
		Kept& k = s_kept.front();
		back += k.bytes;
		s_keptBytes -= k.bytes;
		s_keptCounts.given++;
		s_keptCounts.givenKB += k.bytes >> 10;
		noteFreed(k.name, k.bytes);           // (from now on, read again if wanted: the re-read count's)
		deferredTexDelete(&k.tex);
		s_keptAt.erase(k.name);
		s_kept.pop_front();
	}
	return back;
}

void keptTexturesTrim()
{
	SysLockGuard<SysLock> g(&s_keptLock);
	keptTrimLocked(0);
}

// A texture let go by its last cell: kept, or false (not kept: the caller frees it)
static bool keptPut(const std::string& name, const C3D_Tex& tex, u32 bytes)
{
	if (!g_keepTextures || g_profile.smallHeap || bytes > kKeptMax / 4)
		return false;
	CellScopeOff heap;            // (the list outlives any cell being read: never in a cell's arena)
	SysLockGuard<SysLock> g(&s_keptLock);
	const u32 back = keptTrimLocked(bytes);
	if (s_keptBytes + bytes > kKeptMax || gpuMemAvail() + back < kKeptFloor + bytes || s_keptAt.count(name))
		return false;
	s_kept.push_back(Kept{ name, tex, bytes });
	s_keptAt[name] = std::prev(s_kept.end());
	s_keptBytes += bytes;
	return true;
}

// A kept texture by that name, taken out of the list (true), to be drawn again
static bool keptTake(const std::string& name, C3D_Tex* tex)
{
	SysLockGuard<SysLock> g(&s_keptLock);
	auto it = s_keptAt.find(name);
	if (it == s_keptAt.end())
		return false;
	*tex = it->second->tex;
	s_keptBytes -= it->second->bytes;
	s_keptCounts.hits++;
	s_keptCounts.hitKB += it->second->bytes >> 10;
	s_kept.erase(it->second);
	s_keptAt.erase(it);
	return true;
}

void textureRereadLog(TextureCache& c)
{
	TexCounts t;
	u32 heldKB, remembered;
	{
		CacheGuard guard(&c.lock);
		t = s_tex;
		s_tex = TexCounts();
		heldKB = c.bytes >> 10;
		remembered = (u32)s_freed.size();
	}
	TexCounts& a = s_texAll;
	a.loads += t.loads, a.loadKB += t.loadKB, a.loadUs += t.loadUs, a.again += t.again, a.againKB += t.againKB;
	a.againUs += t.againUs, a.freed += t.freed, a.freedKB += t.freedKB;
	for (int i = 0; i < 4; i++)
		a.within[i] += t.within[i];
	KeptCounts k;
	u32 keptKB, keptN;
	{
		SysLockGuard<SysLock> g(&s_keptLock);
		k = s_keptCounts;
		s_keptCounts = KeptCounts();
		keptKB = s_keptBytes >> 10;
		keptN = (u32)s_kept.size();
	}
	s_keptAll.hits += k.hits, s_keptAll.hitKB += k.hitKB, s_keptAll.given += k.given, s_keptAll.givenKB += k.givenKB;
	if (k.hits || k.given)
		logf("textures kept: %u taken again without a read (%u KB), %u given back (%u KB); %u kept (%u KB), graphics memory "
			"%lu KB free. Session: %u taken again (%u KB), %u given back", k.hits, k.hitKB, k.given, k.givenKB, keptN, keptKB,
			(unsigned long)(gpuMemAvail() / 1024), s_keptAll.hits, s_keptAll.hitKB, s_keptAll.given);
	if (!t.loads && !t.freed)
		return;
	logf("textures: %u loaded (%u KB, %u ms), %u of them read again after being let go (%u KB, %u ms: within 10 s %u, "
		"a minute %u, 5 minutes %u, later %u); %u let go (%u KB); %u KB held. Session: %u loaded (%u KB), %u again (%u KB, "
		"%u ms), %u remembered as let go", t.loads, t.loadKB, t.loadUs / 1000, t.again, t.againKB, t.againUs / 1000,
		t.within[0], t.within[1], t.within[2], t.within[3], t.freed, t.freedKB, heldKB, a.loads, a.loadKB, a.again, a.againKB,
		a.againUs / 1000, remembered);
}

static void tryLoad(TextureCache& c, TextureCache::Entry* e, const char* dataDir, const std::string& name)
{
	// (the quit waited for the streaming thread to read every texture of a cell it then threw away: up to 5 s on
	// hardware after the save, on a screen that looked frozen)
	if (g_streamCancel && !sysIsMainThread())
		return;
	// (#36: one kept since its last cell let it go, as it was read)
	if (keptTake(name, &e->tex))
	{
		e->ok = true;
		c.bytes += C3D_TexCalcTotalSize(e->tex.size, e->tex.maxLevel);
		return;
	}
	// A Data Files picture, by its path there (components/vfs, resource/image)
	std::string key = vitaTextureKey(name);
	if (!key.empty() && !Vfs::exists(key))
	{
		e->missing = true;
		if (e->fails++ == 0)
			logf("cell: texture not in Data Files: %s", key.c_str());
		return;
	}
	char path[256];
	snprintf(path, sizeof(path), "%s", shardedPath(dataDir, "tex", name).c_str());
	C3D_Tex tex = {};
	sysUnlock(&c.lock);
	const u64 loadFrom = sysTick();
	bool ok = key.empty() ? loadTexture(&tex, path) : C3D_TexFromPicture(&tex, key.c_str());
	const u64 loadTicks = sysTick() - loadFrom;
	sysLock(&c.lock);
	if (e->ok)
	{
		if (ok)
			C3D_TexDelete(&tex);      // never drawn
		return;
	}
	if (ok)
	{
		e->tex = tex;
		e->ok = true;
		c.bytes += C3D_TexCalcTotalSize(e->tex.size, e->tex.maxLevel);
		noteLoaded(name, C3D_TexCalcTotalSize(e->tex.size, e->tex.maxLevel), loadTicks);
	}
	else
	{
		// (no such file, the converter wrote none: not worth a read every few seconds while a cell holds it)
		struct stat st;
		e->missing = key.empty() && stat(path, &st) != 0;
		if (e->fails++ == 0)
			logf("cell: texture failed: %s%s", key.empty() ? path : key.c_str(), e->missing ? " (no such file)" : "");
	}
}

C3D_Tex* TextureCache::acquire(const char* dataDir, const std::string& name)
{
	CacheGuard guard(&lock);      // not the linear heap's lock: every allocation in the game waited on it
	CellScopeOff heap;            // (the cache outlives the cell reading it)
	Entry*& slot = entries[name];
	if (!slot)
		slot = new Entry();       // (zeroed: not loaded, no references, no failures)
	Entry* e = slot;
	// The reference first: the load lets go of the lock, and the other thread may release the name meanwhile
	e->refs++;
	if (!e->ok && !e->missing && e->fails < 3)
		tryLoad(*this, e, dataDir, name);
	return e->ok ? &e->tex : nullptr;
}

C3D_Tex* TextureCache::recheck(const char* dataDir, const std::string& name)
{
	CacheGuard guard(&lock);
	auto it = entries.find(name);
	if (it == entries.end())
		return nullptr;
	if (!it->second->ok && !it->second->missing && it->second->fails < 3)
		tryLoad(*this, it->second, dataDir, name);
	return it->second->ok ? &it->second->tex : nullptr;
}

C3D_Tex* TextureCache::retry(const char* dataDir, const std::string& name)
{
	static const u32 kRoom = 2 * 1024 * 1024;     // free linear memory to try with
	CacheGuard guard(&lock);
	auto it = entries.find(name);
	if (it == entries.end())
		return nullptr;
	if (!it->second->ok && !it->second->missing && (it->second->fails < 3 || gpuMemAvail() > kRoom))
		tryLoad(*this, it->second, dataDir, name);
	return it->second->ok ? &it->second->tex : nullptr;
}

void TextureCache::release(const std::string& name)
{
	CacheGuard guard(&lock);
	auto it = entries.find(name);
	if (it == entries.end() || --it->second->refs > 0)
		return;
	if (it->second->ok)
	{
		const u32 size = C3D_TexCalcTotalSize(it->second->tex.size, it->second->tex.maxLevel);
		bytes -= size;
		if (!keptPut(name, it->second->tex, size))       // (#36: kept while there is room, else let go as before)
		{
			noteFreed(name, size);
			deferredTexDelete(&it->second->tex);
		}
	}
	delete it->second;
	entries.erase(it);
}

bool cellLoad(Cell& cell, const char* dataDir, const char* cellFile, TextureCache& cache)
{
	std::string name = cellFile, ext;
	size_t dot = name.rfind('.');
	if (dot != std::string::npos)
	{
		ext = name.substr(dot);
		name.resize(dot);
	}
	std::string p = cellPath(dataDir, name, ext.c_str());
	const char* path = p.c_str();
	MarkScope mark("cell read");
	FILE* f = zopen(path);
	if (!f)
	{
		logf("cell: cannot open %s", path);
		return false;
	}

	CellHeader h;
	if (fread(&h, sizeof(h), 1, f) != 1 || memcmp(h.magic, "MWC1", 4) != 0 || h.version < 1 || h.version > 11)
	{
		logf("cell: bad header in %s", path);
		zclose(f);
		return false;
	}
	cell.flags = h.version >= 4 ? h.flags : CELL_INTERIOR;
	if (h.version >= 4)
	{
		CellHeaderV4 h4;
		fread(&h4, sizeof(h4), 1, f);
		cell.fogStart = h4.fogStart;
		cell.fogEnd = h4.fogEnd;
		// Outdoors the view reaches past the loaded cells now (distant land): the converter's
		// 1800 / 6000 was the loaded cells' edge. An interior under the sky (Mournhold) has the weather's fog over the
		// same view, as OpenMW's quasi-exteriors
		if (cell.fogEnd > 0.0f && (!(cell.flags & CELL_INTERIOR) || (cell.flags & CELL_SKY)))
		{
			cell.fogStart = kExteriorFogStart;
			cell.fogEnd = kExteriorFogEnd;
		}
		cell.waterZ = cell.waterZBaked = h4.waterZ;
		memcpy(cell.bounds, h4.bounds, sizeof(cell.bounds));
	}
	memcpy(cell.spawn, h.spawn, sizeof(cell.spawn));
	cell.yaw = h.yaw;
	cell.pitch = h.pitch;
	memcpy(cell.ambient, h.ambient, 4);
	memcpy(cell.fog, h.fog, 4);
	cell.fogDensity = h.fogDensity;
	// Indoors the cell's fog density sets how near its fog colour closes in (OpenMW: viewing distance x (1 - density)
	// to the viewing distance; density 0, none). Shurdan-Raplay's red haze and the shrines' green-grey come from it
	if ((cell.flags & CELL_INTERIOR) && cell.fogEnd <= 0.0f && cell.fogDensity != 0.0f)
	{
		cell.fogStart = kInteriorFogView * (1.0f - cell.fogDensity);
		cell.fogEnd = kInteriorFogView;
	}

	u32 numTextures = 0;
	fread(&numTextures, 4, 1, f);
	cell.textures.resize(numTextures);
	cell.textureNames.resize(numTextures);
	int missing = 0;
	u32 before = cache.bytes;
	for (u32 i = 0; i < numTextures; i++)
	{
		char name[65] = {};
		fread(name, 64, 1, f);
		cell.textureNames[i] = name;
		cell.textures[i] = cache.acquire(dataDir, name);
		missing += cell.textures[i] == nullptr;
		if (!cell.textures[i] && !(g_streamCancel && !sysIsMainThread()))     // (a cancelled read skips them: not missing)
		{
			CellScopeOff heap;        // (the warnings' list outlives the cell)
			monitorOnce((std::string("tex:") + name).c_str(), "missing texture %s (first seen in %s)", name, cellFile);
		}
	}
	// newly loaded; the rest was shared (textures freed meanwhile by the main thread can make it negative)
	cell.textureBytes = cache.bytes > before ? cache.bytes - before : 0;

	bool ok = readBatches(f, cell.batches, cell, h.version);
	if (ok && h.version >= 2)
	{
		if (!collisionRead(cell.collision, f, h.version))
		{
			// No block of heap for it: the cell fails (a cell without its collision would let the player fall through the
			// floor) and waits for room; a short file is only logged, as ever
			if (g_heapProbeFailed)
			{
				logf("cell: %s: no free block of heap for its collision, it waits for room", cellFile);
				ok = false;
			}
			else
				logf("cell: collision data truncated");
		}
		u32 numActors = 0;
		if (ok)
		{
			fread(&numActors, 4, 1, f);
			std::vector<CellActorFile> file(numActors);
			fread(file.data(), sizeof(CellActorFile), numActors, f);
			cell.actors.resize(numActors);
			for (u32 k = 0; k < numActors; k++)
			{
				CellActor& a = cell.actors[k];
				memcpy(a.id, file[k].id, sizeof(a.id));
				memcpy(a.name, file[k].name, sizeof(a.name));
				memcpy(a.pos, file[k].pos, sizeof(a.pos));
				a.yaw = file[k].yaw;
				a.radius = file[k].radius;
				a.height = file[k].height;
			}
		}
	}
	if (ok && h.version >= 3)
	{
		u32 numDoors = 0;
		fread(&numDoors, 4, 1, f);
		for (u32 i = 0; i < numDoors && ok; i++)
		{
			DoorMesh d;
			u32 ref = 0;
			fread(&ref, 4, 1, f);
			d.ref = ref;
			ok = readBatches(f, d.batches, cell, h.version);
			cell.doors.push_back(std::move(d));
		}
	}
	if (ok && h.version >= 4)
		ok = readBatches(f, cell.sky, cell, h.version);
	if (ok && h.version >= 11)
		ok = readShared(f, cell, h.version);
	if (ok)
		for (CellBatch& b : cell.sky)
			trimClearTriangles(b);
	zclose(f);
	int lamps = 0;
	for (auto& b : cell.batches)
		lamps += b.lamp[0] > 0.0f || b.lamp[1] > 0.0f || b.lamp[2] > 0.0f;
	logf("cell: %s: %d batches (%d lamp lit), %lu tris, %d doors, %d sky, %d actors, collision %d tris, geometry %lu KB, textures %lu KB (%d missing)",
		cellFile, (int)cell.batches.size(), lamps, cell.numTris, (int)cell.doors.size(), (int)cell.sky.size(), (int)cell.actors.size(),
		(int)cell.collision.tris.size() / 3, cell.geometryBytes / 1024, cell.textureBytes / 1024, missing);
	if (!cell.models.empty())
		logf("cell: %s: %d shared models, %d placements", cellFile, (int)cell.models.size(), (int)cell.places.size());
	return ok;
}

static void freeBatches(std::vector<CellBatch>& batches)
{
	for (auto& b : batches)
	{
		lockedLinearFree(b.verts);
		lockedLinearFree(b.indices);
	}
	batches.clear();
}

void cellMerge(Cell& cell, float from, float detailScale, std::vector<MergedAt>& where)
{
	std::vector<CellBatch>& in = cell.batches;
	where.assign(in.size(), MergedAt());
	std::vector<CellBatch> out;
	std::vector<std::vector<size_t>> groups;
	auto same = [](const CellBatch& a, const CellBatch& b) {
		return a.tex == b.tex && a.flags == b.flags && a.alphaRef == b.alphaRef && a.side == b.side
			&& memcmp(a.lamp, b.lamp, sizeof(a.lamp)) == 0 && a.scrollU == b.scrollU && a.scrollV == b.scrollV
			&& a.flipFrames == b.flipFrames && a.flipCols == b.flipCols && a.flipRows == b.flipRows && a.flipFps == b.flipFps
			&& memcmp(a.posOffset, b.posOffset, sizeof(a.posOffset)) == 0 && memcmp(a.posScale, b.posScale, sizeof(a.posScale)) == 0;
	};
	std::vector<u32> verts;
	for (size_t i = 0; i < in.size(); i++)
	{
		const CellBatch& b = in[i];
		if (b.numIndices < 3 || !b.verts || (b.maxDist > 0.0f && b.maxDist * detailScale < from))
			continue;
		size_t g = 0;
		if (b.stride != CELL_VERTEX_SIZE_PACKED)
			g = groups.size();
		for (; g < groups.size(); g++)
			if (in[groups[g][0]].stride == CELL_VERTEX_SIZE_PACKED && same(in[groups[g][0]], b) && verts[g] + b.numVerts <= 65535)
				break;
		if (g == groups.size())
			groups.emplace_back(), verts.push_back(0);
		groups[g].push_back(i);
		verts[g] += b.numVerts;
	}
	for (size_t g = 0; g < groups.size(); g++)
	{
		const std::vector<size_t>& from_ = groups[g];
		CellBatch m = in[from_[0]];
		if (from_.size() > 1)
		{
			u32 ni = 0;
			m.maxDist = 0.0f;
			for (size_t i : from_)
			{
				ni += in[i].numIndices;
				for (int k = 0; k < 2; k++)
					m.uvScale[k] = fmaxf(m.uvScale[k], in[i].uvScale[k]);
				for (int k = 0; k < 3; k++)
					m.bmin[k] = fminf(m.bmin[k], in[i].bmin[k]), m.bmax[k] = fmaxf(m.bmax[k], in[i].bmax[k]);
			}
			m.verts = lockedLinearAlloc(verts[g] * CELL_VERTEX_SIZE_PACKED);
			m.indices = (u16*)lockedLinearAlloc(ni * 2);
			if (!m.verts || !m.indices)
			{
				// (no room to join them: each as it is)
				lockedLinearFree(m.verts);
				lockedLinearFree(m.indices);
				for (size_t i : from_)
				{
					where[i] = { (int)out.size(), 0 };
					out.push_back(in[i]);
				}
				continue;
			}
			// (merged in cached memory, GpuStage: the batches copied out of GPU memory in one pass each, the texture
			// coordinates rescaled and the indices moved there, the result copied back in one)
			GpuStage stageV, stageI, stageB;
			u8* sv = stageV.get((size_t)verts[g] * CELL_VERTEX_SIZE_PACKED);
			u16* si = (u16*)stageI.get((size_t)ni * 2);
			u32 nv = 0;
			ni = 0;
			for (size_t i : from_)
			{
				const CellBatch& b = in[i];
				u8* to = (sv ? sv : (u8*)m.verts) + nv * CELL_VERTEX_SIZE_PACKED;
				memcpy(to, b.verts, b.numVerts * CELL_VERTEX_SIZE_PACKED);
				// (each batch has its texture coordinates in a scale of its own: all in the coarsest)
				const float k0 = b.uvScale[0] / m.uvScale[0], k1 = b.uvScale[1] / m.uvScale[1];
				if (k0 != 1.0f || k1 != 1.0f)
					for (u32 v = 0; v < b.numVerts; v++)
					{
						s16 uv[2];
						memcpy(uv, to + v * CELL_VERTEX_SIZE_PACKED + 8, 4);
						uv[0] = (s16)lroundf(uv[0] * k0), uv[1] = (s16)lroundf(uv[1] * k1);
						memcpy(to + v * CELL_VERTEX_SIZE_PACKED + 8, uv, 4);
					}
				where[i] = { (int)out.size(), ni };
				const u16* bi = b.indices;
				if (u16* got = (u16*)stageB.get(b.numIndices * 2))
					memcpy(got, b.indices, b.numIndices * 2), bi = got;
				u16* io = si ? si : m.indices;
				for (u32 n = 0; n < b.numIndices; n++)
					io[ni + n] = (u16)(bi[n] + nv);
				nv += b.numVerts;
				ni += b.numIndices;
			}
			if (sv)
				memcpy(m.verts, sv, nv * CELL_VERTEX_SIZE_PACKED);
			if (si)
				memcpy(m.indices, si, ni * 2);
			m.numVerts = nv;
			m.numIndices = ni;
			gpuMemFlush(m.verts, nv * CELL_VERTEX_SIZE_PACKED);
			gpuMemFlush(m.indices, ni * 2);
			for (size_t i : from_)
			{
				lockedLinearFree(in[i].verts);
				lockedLinearFree(in[i].indices);
			}
		}
		else
			where[from_[0]] = { (int)out.size(), 0 };
		out.push_back(m);
	}
	for (size_t i = 0; i < in.size(); i++)
		if (where[i].batch < 0)
		{
			lockedLinearFree(in[i].verts);
			lockedLinearFree(in[i].indices);
		}
	in.swap(out);
	cell.batchBoundsOf = 0;
}

void cellFree(Cell& cell, TextureCache& cache)
{
	freeBatches(cell.batches);
	cell.batchBoundsOf = 0;
	freeBatches(cell.sky);
	freeBatches(cell.shared);
	for (auto& m : cell.models)
		lockedLinearFree(m.colors);
	for (auto& d : cell.doors)
		freeBatches(d.batches);
	for (auto& name : cell.textureNames)
		cache.release(name);
	cell = Cell();
}
