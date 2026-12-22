#include "components/vfs/manager.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>

#include "components/debug/debuglog.hpp"
#include "components/vfs/iostats.hpp"

#ifdef __vita__
#include <psp2/io/fcntl.h>
#endif

namespace
{
// One archive: its file open for reads (one at a time: a seek and a read under its lock), and on the Vita a second handle
// for positional reads (sceIoPread: an offset and a length in one call, no lock, nothing buffered in between), used
// when the card measurement at startup found it faster (Vfs::probeCard)
struct Archive
{
	std::string path;
	FILE* f = nullptr;
	SysLock lock = {};
	int fd = -1;
};

bool s_pread = false;            // archive reads by sceIoPread this session (probeCard)

// Where a file lives: an archive (index) and its place there, or loose (archive -1) at its full path
struct Entry
{
	int archive;
	u32 offset, size;
	std::string loose;
};

std::vector<std::unique_ptr<Archive>> s_archives;
std::unordered_map<std::string, Entry> s_files;
std::string s_root;
bool s_ready = false;

u32 le32(const u8* p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
}

// Morrowind's .bsa (version 0x100): a 12-byte header (version, the hash table's offset from the header's end, the file
// count), then each file's size and offset, each name's offset, the names, the hashes, and the files' data after them
bool addArchive(const std::string& path)
{
	FILE* f = fopen(path.c_str(), "rb");
	if (!f)
		return false;
	u8 head[12];
	if (fread(head, 1, 12, f) != 12 || le32(head) != 0x100)
	{
		logf("vfs: %s is not a Morrowind archive", path.c_str());
		fclose(f);
		return false;
	}
	u32 hashOffset = le32(head + 4), count = le32(head + 8);
	if (count > 1000000 || hashOffset < count * 12)
	{
		logf("vfs: %s: a broken header (%u files)", path.c_str(), (unsigned)count);
		fclose(f);
		return false;
	}
	std::vector<u8> table(hashOffset);
	if (fread(table.data(), 1, hashOffset, f) != hashOffset)
	{
		fclose(f);
		return false;
	}
	u32 dataStart = 12 + hashOffset + count * 8;
	const u8* records = table.data();
	const u8* nameOffsets = table.data() + count * 8;
	const char* names = (const char*)table.data() + count * 12;
	size_t namesSize = hashOffset - count * 12;
	int index = (int)s_archives.size();
	auto a = std::make_unique<Archive>();
	a->path = path;
	a->f = f;
#ifdef __vita__
	a->fd = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
#endif
	s_archives.push_back(std::move(a));
	for (u32 i = 0; i < count; i++)
	{
		u32 at = le32(nameOffsets + i * 4);
		if (at >= namesSize)
			continue;
		std::string name(names + at, strnlen(names + at, namesSize - at));
		s_files[Vfs::normalize(name)] = Entry{ index, dataStart + le32(records + i * 8 + 4), le32(records + i * 8), {} };
	}
	logf("vfs: %s, %u files", path.c_str(), (unsigned)count);
	return true;
}

// Every file under dir (key: its path below the root), over whatever the archives hold
void addLoose(const std::string& dir, const std::string& key, int depth)
{
	if (depth > 12)
		return;
	std::vector<std::pair<std::string, bool>> entries;
	sysListDir(dir.c_str(), [&](const char* name, bool isDir) { entries.emplace_back(name, isDir); });
	for (auto& [name, isDir] : entries)
	{
		std::string full = dir + "/" + name;
		std::string k = key.empty() ? name : key + "/" + name;
		if (isDir)
			addLoose(full, k, depth + 1);
		else if (!key.empty())                  // (the root's own files are the archives and the .esm: not game files)
			s_files[Vfs::normalize(k)] = Entry{ -1, 0, 0, full };
	}
}

// size bytes at offset of an archive, timed (iostats): by sceIoPread when the probe chose it, else a seek and a read under
// the archive's lock (the wait for the lock counted apart: another thread reading the same archive)
bool readArchive(Archive& a, u32 offset, u8* to, u32 size, bool forcePread = false, bool forceFile = false)
{
	IoCost cost;
	const bool overlapped = ioBegin();
	bool ok;
#ifdef __vita__
	if (a.fd >= 0 && !forceFile && (s_pread || forcePread))
	{
		const u64 t0 = sysTick();
		ok = size == 0 || sceIoPread(a.fd, to, size, (SceOff)offset) == (int)size;
		cost.read = sysTick() - t0;
		ioEnd(IO_ARCHIVE, size, cost, overlapped);
		return ok;
	}
#else
	(void)forcePread;
	(void)forceFile;
#endif
	const u64 t0 = sysTick();
	{
		SysLockGuard<SysLock> g(&a.lock);
		const u64 t1 = sysTick();
		ok = fseek(a.f, (long)offset, SEEK_SET) == 0;
		const u64 t2 = sysTick();
		ok = ok && (size == 0 || fread(to, 1, size, a.f) == size);
		cost.wait = t1 - t0;
		cost.seek = t2 - t1;
		cost.read = sysTick() - t2;
	}
	ioEnd(IO_ARCHIVE, size, cost, overlapped);
	return ok;
}

std::string lowerExt(const std::string& name)
{
	size_t dot = name.rfind('.');
	std::string e = dot == std::string::npos ? "" : name.substr(dot);
	for (char& c : e)
		c = (char)tolower((unsigned char)c);
	return e;
}
}

namespace Vfs
{
std::string normalize(const std::string& path)
{
	std::string k;
	k.reserve(path.size());
	for (char c : path)
	{
		if (c == '\\')
			c = '/';
		else if (c >= 'A' && c <= 'Z')
			c = (char)(c - 'A' + 'a');
		if (c == '/' && (k.empty() || k.back() == '/'))
			continue;
		k += c;
	}
	return k;
}

bool init(const std::string& dataFilesDir)
{
	shutdown();
	s_root = dataFilesDir;
	u64 t0 = sysTimeMs();
	// The archives in Morrowind's own order, then the rest by name
	std::vector<std::string> bsas;
	bool any = sysListDir(dataFilesDir.c_str(), [&](const char* name, bool isDir) {
		if (!isDir && lowerExt(name) == ".bsa")
			bsas.push_back(name);
	});
	if (!any)
	{
		logf("vfs: no Data Files at %s", dataFilesDir.c_str());
		return false;
	}
	auto rank = [](const std::string& n) {
		std::string l = normalize(n);
		return l == "morrowind.bsa" ? 0 : l == "tribunal.bsa" ? 1 : l == "bloodmoon.bsa" ? 2 : 3;
	};
	std::sort(bsas.begin(), bsas.end(), [&](const std::string& a, const std::string& b) {
		int ra = rank(a), rb = rank(b);
		return ra != rb ? ra < rb : normalize(a) < normalize(b);
	});
	for (auto& b : bsas)
		addArchive(dataFilesDir + "/" + b);
	size_t inArchives = s_files.size();
	addLoose(dataFilesDir, "", 0);
	s_ready = !s_files.empty();
	logf("vfs: %s: %u files (%u in %u archives, the rest loose) in %llu ms", dataFilesDir.c_str(), (unsigned)s_files.size(),
		(unsigned)inArchives, (unsigned)s_archives.size(), (unsigned long long)(sysTimeMs() - t0));
	return s_ready;
}

bool addLooseRoot(const std::string& dir)
{
	size_t before = s_files.size();
	bool any = sysListDir(dir.c_str(), [](const char*, bool) {});
	if (!any)
		return false;
	// (every file under it, its key its path below dir: a root file counts here, unlike Data Files' own root)
	std::vector<std::pair<std::string, std::string>> stack = { { dir, "" } };
	size_t added = 0;
	while (!stack.empty())
	{
		auto [path, key] = stack.back();
		stack.pop_back();
		sysListDir(path.c_str(), [&](const char* name, bool isDir) {
			std::string full = path + "/" + name, k = key.empty() ? name : key + "/" + name;
			if (isDir)
				stack.emplace_back(full, k);
			else
			{
				s_files[normalize(k)] = Entry{ -1, 0, 0, full };
				added++;
			}
		});
	}
	s_ready = !s_files.empty();
	logf("vfs: %s laid over Data Files: %u files (%u new)", dir.c_str(), (unsigned)added, (unsigned)(s_files.size() - before));
	return true;
}

void shutdown()
{
	for (auto& a : s_archives)
	{
		if (a->f)
			fclose(a->f);
#ifdef __vita__
		if (a->fd >= 0)
			sceIoClose(a->fd);
#endif
	}
	s_archives.clear();
	s_files.clear();
	s_ready = false;
}

bool ready()
{
	return s_ready;
}

bool exists(const std::string& path)
{
	return s_files.count(normalize(path)) != 0;
}

u32 size(const std::string& path)
{
	auto it = s_files.find(normalize(path));
	if (it == s_files.end())
		return 0;
	if (it->second.archive >= 0)
		return it->second.size;
	FILE* f = fopen(it->second.loose.c_str(), "rb");
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fclose(f);
	return n > 0 ? (u32)n : 0;
}

bool read(const std::string& path, std::vector<u8>& out)
{
	auto it = s_files.find(normalize(path));
	if (it == s_files.end())
		return false;
	const Entry& e = it->second;
	IoCost cost;
	if (e.archive < 0)
	{
		const bool overlapped = ioBegin();
		const u64 t0 = sysTick();
		FILE* f = fopen(e.loose.c_str(), "rb");
		if (!f)
		{
			ioEnd(IO_LOOSE, 0, cost, overlapped);
			return false;
		}
		fseek(f, 0, SEEK_END);
		long n = ftell(f);
		fseek(f, 0, SEEK_SET);
		const u64 t1 = sysTick();
		bool ok = n >= 0;
		if (ok)
		{
			out.resize((size_t)n);
			ok = n == 0 || fread(out.data(), 1, (size_t)n, f) == (size_t)n;
		}
		fclose(f);
		cost.open = t1 - t0;
		cost.read = sysTick() - t1;
		ioEnd(IO_LOOSE, ok ? (u32)n : 0, cost, overlapped);
		return ok;
	}
	Archive& a = *s_archives[e.archive];
	out.resize(e.size);
	return readArchive(a, e.offset, out.data(), e.size);
}

bool readHead(const std::string& path, std::vector<u8>& out, size_t n)
{
	auto it = s_files.find(normalize(path));
	if (it == s_files.end())
		return false;
	const Entry& e = it->second;
	if (e.archive < 0)
	{
		FILE* f = fopen(e.loose.c_str(), "rb");
		if (!f)
			return false;
		out.resize(n);
		out.resize(fread(out.data(), 1, n, f));
		fclose(f);
		return true;
	}
	Archive& a = *s_archives[e.archive];
	out.resize(n < e.size ? n : e.size);
	return readArchive(a, e.offset, out.data(), (u32)out.size());
}

std::vector<std::string> list(const std::string& prefix, const std::string& suffix, size_t max)
{
	std::string p = normalize(prefix), x = normalize(suffix);
	std::vector<std::string> out;
	for (auto& kv : s_files)
	{
		const std::string& k = kv.first;
		if (k.size() >= p.size() + x.size() && k.compare(0, p.size(), p) == 0 && k.compare(k.size() - x.size(), x.size(), x) == 0)
			out.push_back(k);
	}
	std::sort(out.begin(), out.end());
	if (out.size() > max)
		out.resize(max);
	return out;
}

// The card measured once at startup, on the first archive (Morrowind.bsa, 300 MB and more): reads of 32 KB spread over
// the whole file and a stretch of 1 MB read in 64 KB pieces, each the way the game reads (a seek and a read through stdio)
// and, on the Vita, by sceIoPread, the two taking turns so that neither has the other's places; then the opening of
// loose files. What it says decides the way archives are read this session: sceIoPread when it was clearly faster.
// About 3 MB in all (a second or two on a slow card; it stops after 5 s)
void probeCard()
{
	if (s_archives.empty())
		return;
	Archive& a = *s_archives[0];
	if (!a.f || fseek(a.f, 0, SEEK_END) != 0)
		return;
	const long end = ftell(a.f);
	const u32 piece = 32 * 1024;
	if (end < (long)(64 * 1024 * 1024))
		return;                                     // (a small archive says little about seeks)
	std::vector<u8> buf(1024 * 1024);
	const u64 began = sysTick();
	const int kSpread = 24;
	u64 spread[2] = { 0, 0 }, worst[2] = { 0, 0 };
	int count[2] = { 0, 0 };
	bool canPread = a.fd >= 0;
	for (int k = 0; k < kSpread && sysTicksToMs(sysTick() - began) < 5000.0f; k++)
	{
		const int way = canPread ? k & 1 : 0;      // 0: stdio, 1: sceIoPread
		const u32 at = (u32)((u64)(end - 2 * piece) * (k * 2 + 1) / (kSpread * 2)) & ~4095u;
		const u64 t0 = sysTick();
		readArchive(a, at, buf.data(), piece, way == 1, way == 0);
		const u64 took = sysTick() - t0;
		spread[way] += took;
		worst[way] = took > worst[way] ? took : worst[way];
		count[way]++;
	}
	u64 run[2] = { 0, 0 };
	for (int way = 0; way < (canPread ? 2 : 1) && sysTicksToMs(sysTick() - began) < 5000.0f; way++)
	{
		const u32 from = (u32)((u64)end * (way + 1) / 3) & ~4095u;
		const u64 t0 = sysTick();
		for (u32 off = 0; off < buf.size(); off += 64 * 1024)
			readArchive(a, from + off, buf.data() + off, 64 * 1024, way == 1, way == 0);
		run[way] = sysTick() - t0;
	}
	// Loose files: an open, a read of the first 4 KB, a close (the converter's folder and Data Files' own)
	int opened = 0;
	u64 openTicks = 0;
	for (auto& kv : s_files)
	{
		if (kv.second.archive >= 0 || opened >= 8 || sysTicksToMs(sysTick() - began) > 6000.0f)
			continue;
		const u64 t0 = sysTick();
		if (FILE* f = fopen(kv.second.loose.c_str(), "rb"))
		{
			(void)!fread(buf.data(), 1, 4096, f);
			fclose(f);
			openTicks += sysTick() - t0;
			opened++;
		}
	}
	auto ms = [](u64 t, int n) { return n ? sysTicksToMs(t) / n : 0.0f; };
	auto mbs = [](u64 bytes, u64 t) { return t ? bytes / 1048576.0f / (t / (float)kSysTickHz) : 0.0f; };
	logf("vfs: card measured on %s (%ld MB): 32 KB spread over the file, stdio %.1f ms each (worst %.1f, %.2f MB/s), "
		"sceIoPread %.1f ms each (worst %.1f, %.2f MB/s); 1 MB in 64 KB pieces, stdio %.2f MB/s, sceIoPread %.2f MB/s; "
		"opening a loose file %.1f ms (%d); %.0f ms in all", a.path.c_str(), end >> 20, ms(spread[0], count[0]),
		sysTicksToMs(worst[0]), mbs((u64)piece * count[0], spread[0]), ms(spread[1], count[1]), sysTicksToMs(worst[1]),
		mbs((u64)piece * count[1], spread[1]), mbs(buf.size(), run[0]), mbs(buf.size(), run[1]), ms(openTicks, opened),
		opened, sysTicksToMs(sysTick() - began));
	// sceIoPread when it was clearly faster at both: a quarter less time spread, and no slower in a run
	s_pread = canPread && count[1] > 0 && count[0] > 0 && spread[1] * count[0] * 4 < spread[0] * count[1] * 3
		&& run[1] <= run[0] * 11 / 10;
	logf("vfs: archives read %s this session", s_pread ? "by sceIoPread" : "through stdio (seek and read)");
}

size_t fileCount()
{
	return s_files.size();
}

size_t archiveCount()
{
	return s_archives.size();
}
}
