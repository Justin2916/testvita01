#include "components/vfs/manager.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>

#include "components/debug/debuglog.hpp"
#include "components/vfs/iostats.hpp"
#include "version.hpp"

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

// Where a file lives: loose at its full path (loose not empty), else an archive (index) and its place there. A loose file
// over an archive's keeps the archive's place: taken off again (the background check found it gone), the archive's is read
struct Entry
{
	int archive = -1;
	u32 offset = 0, size = 0;
	std::string loose;
};

std::vector<std::unique_ptr<Archive>> s_archives;
std::unordered_map<std::string, Entry> s_files;
SysLock s_filesLock = {};        // (the list may change while play reads: the background check below)
std::string s_root;
bool s_ready = false;

// ---- The loose files' list, kept between starts
//
// Listing Data Files' 9,568 loose files took 4.8-14.1 s at every start (#28, #29), the same answer each time: the
// archives index in 61 ms, the rest is the card listing folders. The list is kept in a file beside Data Files and used
// at the next start while Data Files' own entries (each archive's name, size and date, the folders' and files' at the
// top) are as they were. A folder's date on the card's file system doesn't reliably change when a file is added deeper
// down, so no key that cheap can prove the list is still right: every start lists the folders again on the third core
// (mw-vfscheck, low priority) and puts any difference into the live list under s_filesLock, then keeps the new list.
// A change is always picked up in the session it's made in, the moment the check ends; what was read before that came
// from the old list (a file gone: not found, as any missing file; a file added: the archive's until then)
struct RootItem
{
	std::string name;
	bool isDir;
	u64 size, mtime;
	bool operator==(const RootItem& o) const { return name == o.name && isDir == o.isDir && size == o.size && mtime == o.mtime; }
};
std::vector<RootItem> s_rootItems;
std::vector<std::string> s_looseRels;     // the loose files under Data Files, as listed (their paths below it, as cased)
std::string s_listPath;
SysThread* s_check = nullptr;
std::atomic<bool> s_checkStop{ false };
// (true from before the thread starts until checkList's last step: what stopCheck waits on beside the thread's end, so the
// check is known to be out of everything it reads before any of it is destroyed)
std::atomic<bool> s_checkRunning{ false };

const u32 kListVersion = 1;

u64 fnv(const std::string& s, u64 h)
{
	for (unsigned char c : s)
		h = (h ^ c) * 1099511628211ULL;
	return h;
}

// Every file below dir (not dir's own: the root's are the archives and the game files), its path below the root
bool listLoose(const std::string& dir, const std::string& key, int depth, std::vector<std::string>& out)
{
	if (depth > 12 || s_checkStop.load(std::memory_order_relaxed))
		return false;
	std::vector<std::pair<std::string, bool>> entries;
	if (!sysListDir(dir.c_str(), [&](const char* name, bool isDir) { entries.emplace_back(name, isDir); }))
		return depth > 0;
	for (auto& [name, isDir] : entries)
	{
		std::string k = key.empty() ? name : key + "/" + name;
		if (isDir)
			listLoose(dir + "/" + name, k, depth + 1, out);
		else if (!key.empty())
			out.push_back(k);
	}
	return !s_checkStop.load(std::memory_order_relaxed);
}

std::string listKey(const std::vector<RootItem>& items)
{
	std::string k = "root " + s_root + "\n";
	for (auto& r : items)
	{
		char t[96];
		snprintf(t, sizeof(t), "%c %llu %llu ", r.isDir ? 'd' : 'f', (unsigned long long)r.size, (unsigned long long)r.mtime);
		k += t + r.name + "\n";
	}
	return k;
}

// The kept list: "VFL1", version, the key's length and text, the count, each path's length (u16) and bytes, a check
// of everything before it (FNV-1a). Written to a .tmp and renamed over the old one
bool writeList(const std::vector<RootItem>& items, const std::vector<std::string>& rels)
{
	std::string body = "VFL1";
	auto u32le = [&](u32 v) { for (int i = 0; i < 4; i++) body += (char)(v >> (i * 8)); };
	u32le(kListVersion);
	const std::string key = listKey(items);
	u32le((u32)key.size());
	body += key;
	u32le((u32)rels.size());
	for (auto& r : rels)
	{
		if (r.size() > 0xffff)
			return false;
		body += (char)(r.size() & 0xff);
		body += (char)(r.size() >> 8);
		body += r;
	}
	const u64 sum = fnv(body, 1469598103934665603ULL);
	for (int i = 0; i < 8; i++)
		body += (char)(sum >> (i * 8));
	const std::string tmp = s_listPath + ".tmp";
	FILE* f = fopen(tmp.c_str(), "wb");
	if (!f)
		return false;
	bool ok = fwrite(body.data(), 1, body.size(), f) == body.size();
	ok = fclose(f) == 0 && ok;
	if (ok)
	{
		remove(s_listPath.c_str());
		ok = rename(tmp.c_str(), s_listPath.c_str()) == 0;
	}
	if (!ok)
		remove(tmp.c_str());
	return ok;
}

// The kept list, if it's whole and its key is the root's as it is now. why: what didn't match, for the log
bool readList(const std::vector<RootItem>& items, std::vector<std::string>& rels, const char*& why)
{
	why = "no list kept yet";
	FILE* f = fopen(s_listPath.c_str(), "rb");
	if (!f)
		return false;
	std::string body;
	char buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		body.append(buf, n);
	fclose(f);
	why = "the kept list is damaged";
	if (body.size() < 24 || body.compare(0, 4, "VFL1") != 0)
		return false;
	u64 sum = 0;
	for (int i = 0; i < 8; i++)
		sum |= (u64)(unsigned char)body[body.size() - 8 + i] << (i * 8);
	body.resize(body.size() - 8);
	if (fnv(body, 1469598103934665603ULL) != sum)
		return false;
	size_t at = 4;
	auto u32at = [&]() { u32 v = 0; for (int i = 0; i < 4; i++) v |= (u32)(unsigned char)body[at + i] << (i * 8); at += 4; return v; };
	if (u32at() != kListVersion)
	{
		why = "the kept list is from another version";
		return false;
	}
	const u32 keyLen = u32at();
	if (at + keyLen + 4 > body.size())
		return false;
	if (body.compare(at, keyLen, listKey(items)) != 0)
	{
		why = "Data Files' archives or top folders changed";
		return false;
	}
	at += keyLen;
	const u32 count = u32at();
	rels.clear();
	rels.reserve(count);
	for (u32 i = 0; i < count; i++)
	{
		if (at + 2 > body.size())
			return false;
		const size_t len = (unsigned char)body[at] | ((size_t)(unsigned char)body[at + 1] << 8);
		at += 2;
		if (at + len > body.size())
			return false;
		rels.emplace_back(body, at, len);
		at += len;
	}
	return at == body.size();
}

void addLooseRel(const std::string& rel)
{
	s_files[Vfs::normalize(rel)].loose = s_root + "/" + rel;
}

// The background check: the folders listed again, the difference put into the live list (s_filesLock held), the new
// list kept. A loose file that came from the laid-over folder (addLooseRoot) is left as it is
void checkList(void*)
{
	struct Ended
	{
		~Ended() { s_checkRunning.store(false, std::memory_order_release); }
	} ended;
	const u64 from = sysTimeMs();
	logf("vfs: checking the kept list of loose files against the card in the background");
	std::vector<std::string> now;
	if (!listLoose(s_root, "", 0, now))
	{
		if (!s_checkStop)
			logf("vfs: the loose files' check couldn't list %s", s_root.c_str());
		return;
	}
	std::vector<std::string> was = s_looseRels, is = now;
	std::sort(was.begin(), was.end());
	std::sort(is.begin(), is.end());
	if (was == is)
	{
		logf("vfs: the kept list of loose files checked against the card in the background: the same (%u files, %llu ms)",
			(unsigned)now.size(), (unsigned long long)(sysTimeMs() - from));
		return;
	}
	if (s_checkStop.load(std::memory_order_relaxed))
		return;                            // (stopping: nothing applied, the old list kept)
	std::vector<std::string> gone, added;
	std::set_difference(was.begin(), was.end(), is.begin(), is.end(), std::back_inserter(gone));
	std::set_difference(is.begin(), is.end(), was.begin(), was.end(), std::back_inserter(added));
	const std::string under = s_root + "/";
	{
		SysLockGuard<SysLock> g(&s_filesLock);
		for (auto& rel : gone)
		{
			auto it = s_files.find(Vfs::normalize(rel));
			if (it == s_files.end() || it->second.loose != under + rel)
				continue;
			if (it->second.archive >= 0)
				it->second.loose.clear();      // (the archive's copy again)
			else
				s_files.erase(it);
		}
		for (auto& rel : added)
		{
			Entry& e = s_files[Vfs::normalize(rel)];
			if (e.loose.empty() || e.loose.compare(0, under.size(), under) == 0)
				e.loose = under + rel;
		}
		s_looseRels = now;
	}
	const bool kept = writeList(s_rootItems, now);
	logf("vfs: Data Files changed since the list was kept: %u loose files added, %u gone (the first: %s), now in use; "
		"checked in %llu ms in the background, the new list %s", (unsigned)added.size(), (unsigned)gone.size(),
		(added.empty() ? gone : added)[0].c_str(), (unsigned long long)(sysTimeMs() - from), kept ? "kept" : "not kept (couldn't write it)");
}

void stopCheck()
{
	if (!s_check)
		return;
	const bool wasRunning = s_checkRunning.load(std::memory_order_acquire);
	const u64 from = sysTimeMs();
	s_checkStop = true;
	// The thread's end waited for (it stops at the next folder it lists), then the check's own word that it is out: a
	// wait the kernel cut short is not taken for its end. The thread is deleted only once both say it has ended
	const bool joined = sysThreadJoin(s_check, -1);
	for (int waited = 0; s_checkRunning.load(std::memory_order_acquire); waited++)
	{
		if (waited % 1000 == 999)
			logf("vfs: still waiting for the background check to stop (%d s)", (waited + 1) / 1000);
		sysSleepNs(1000000LL);
	}
	bool ended = joined;
	for (int tries = 0; !ended && tries < 50; tries++)
		ended = sysThreadJoin(s_check, 100000000LL);
	// (its work is over either way: past checkList's last step. A thread the kernel won't say has ended is left as it is,
	// not deleted under itself)
	if (ended)
		sysThreadFree(s_check);
	else
		logf("vfs: the background check's thread didn't report its end; left, not deleted");
	s_check = nullptr;
	s_checkStop = false;
	if (wasRunning)
		logf("vfs: the background check stopped before its end, in %llu ms", (unsigned long long)(sysTimeMs() - from));
}

// The converter's archives of Data Files' loose pictures (tools/convert/picturepack.py): vitawind-pictures.bsa, -2.bsa...
bool isPicturePack(const std::string& lowerName)
{
	return lowerName.compare(0, 17, "vitawind-pictures") == 0 && lowerName.size() >= 21 &&
		lowerName.compare(lowerName.size() - 4, 4, ".bsa") == 0;
}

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
		Entry& e = s_files[Vfs::normalize(name)];
		e.archive = index;
		e.offset = dataStart + le32(records + i * 8 + 4);
		e.size = le32(records + i * 8);
	}
	logf("vfs: %s, %u files", path.c_str(), (unsigned)count);
	return true;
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
	{
		const size_t slash = dataFilesDir.find_last_of('/');
		s_listPath = slash == std::string::npos ? dataFilesDir + ".list" : dataFilesDir.substr(0, slash) + "/datafiles-list.bin";
	}
	// The archives in Morrowind's own order, then the rest by name (the root's entries, dates and sizes: the kept list's key)
	std::vector<std::string> bsas;
	s_rootItems.clear();
	bool any = sysListDirStat(dataFilesDir.c_str(), [&](const SysDirEntry& e) {
		s_rootItems.push_back(RootItem{ e.name, e.isDir, e.isDir ? 0 : e.size, e.mtime });
		if (!e.isDir && lowerExt(e.name) == ".bsa")
			bsas.push_back(e.name);
	});
	std::sort(s_rootItems.begin(), s_rootItems.end(), [](const RootItem& a, const RootItem& b) { return a.name < b.name; });
	if (!any)
	{
		logf("vfs: no Data Files at %s", dataFilesDir.c_str());
		return false;
	}
	// (the converter's archives of Data Files' loose pictures last, over every other: they hold what was loose)
	auto rank = [](const std::string& n) {
		std::string l = normalize(n);
		return l == "morrowind.bsa" ? 0 : l == "tribunal.bsa" ? 1 : l == "bloodmoon.bsa" ? 2 : isPicturePack(l) ? 4 : 3;
	};
	std::sort(bsas.begin(), bsas.end(), [&](const std::string& a, const std::string& b) {
		int ra = rank(a), rb = rank(b);
		return ra != rb ? ra < rb : normalize(a) < normalize(b);
	});
	std::vector<int> packs;
	for (auto& b : bsas)
		if (addArchive(dataFilesDir + "/" + b) && isPicturePack(normalize(b)))
			packs.push_back((int)s_archives.size() - 1);
	size_t inArchives = s_files.size();
	const u64 archivesMs = sysTimeMs() - t0;
	const char* why = nullptr;
	const bool kept = readList(s_rootItems, s_looseRels, why);
	if (!kept)
	{
		s_looseRels.clear();
		listLoose(dataFilesDir, "", 0, s_looseRels);
	}
	for (auto& rel : s_looseRels)
		addLooseRel(rel);
	// The pictures' archives over the loose copies of the same files that a conversion before them left in Data Files:
	// a file opened in a folder of thousands took 178 ms on the Vita's card (#38). A loose file put there later (the
	// background check's "added") and data/files (addLooseRoot) still go over them
	size_t packed = 0, shadowed = 0;
	for (auto& f : s_files)
		if (std::find(packs.begin(), packs.end(), f.second.archive) != packs.end())
		{
			packed++;
			if (!f.second.loose.empty())
			{
				f.second.loose.clear();
				shadowed++;
			}
		}
	if (!packs.empty())
		logf("vfs: %u pictures read from the converter's picture archive%s%s", (unsigned)packed, packs.size() > 1 ? "s" : "",
			shadowed ? (", over " + std::to_string(shadowed) + " loose copies an older conversion left in Data Files (they can be deleted)").c_str() : "");
	s_ready = !s_files.empty();
	const u64 listedMs = sysTimeMs() - t0 - archivesMs;
	bool wrote = false;
	if (!kept && s_ready)
		wrote = writeList(s_rootItems, s_looseRels);
	logf("vfs: %s: %u files (%u in %u archives, the rest loose) in %llu ms: archives %llu, loose files %llu (%s)",
		dataFilesDir.c_str(), (unsigned)s_files.size(), (unsigned)inArchives, (unsigned)s_archives.size(),
		(unsigned long long)(sysTimeMs() - t0), (unsigned long long)archivesMs, (unsigned long long)listedMs,
		kept ? "the kept list, checked in the background" : wrote ? "listed from the card and kept" : "listed from the card");
	if (!kept)
		logf("vfs: the loose files listed from the card: %s", why);
	// (checked every start the list is used: the PC build has no threads and checks here)
	if (kept && s_ready)
	{
		s_checkRunning = true;
		s_check = sysThreadCreate(checkList, nullptr, 32 * 1024, 8, CORE_AUDIO, "mw-vfscheck");
		if (!s_check)
			checkList(nullptr);
	}
	return s_ready;
}

bool addLooseRoot(const std::string& dir)
{
	size_t before = fileCount();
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
				SysLockGuard<SysLock> g(&s_filesLock);
				s_files[normalize(k)].loose = full;
				added++;
			}
		});
	}
	const size_t now = fileCount();
	s_ready = now != 0;
	logf("vfs: %s laid over Data Files: %u files (%u new)", dir.c_str(), (unsigned)added, (unsigned)(now - before));
	return true;
}

void stopBackground()
{
	stopCheck();
}

void shutdown()
{
	stopCheck();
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
	{
		SysLockGuard<SysLock> g(&s_filesLock);
		s_files.clear();
	}
	s_looseRels.clear();
	s_ready = false;
}

bool ready()
{
	return s_ready;
}

// A file's entry, copied out under the lock (the background check may change the list)
static bool entryOf(const std::string& path, Entry& out)
{
	const std::string k = normalize(path);
	SysLockGuard<SysLock> g(&s_filesLock);
	auto it = s_files.find(k);
	if (it == s_files.end())
		return false;
	out = it->second;
	return true;
}

bool exists(const std::string& path)
{
	const std::string k = normalize(path);
	SysLockGuard<SysLock> g(&s_filesLock);
	return s_files.count(k) != 0;
}

u32 size(const std::string& path)
{
	Entry e;
	if (!entryOf(path, e))
		return 0;
	if (e.loose.empty())
		return e.size;
	FILE* f = fopen(e.loose.c_str(), "rb");
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fclose(f);
	return n > 0 ? (u32)n : 0;
}

bool read(const std::string& path, std::vector<u8>& out)
{
	Entry e;
	if (!entryOf(path, e))
		return false;
	IoCost cost;
	if (!e.loose.empty())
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
		ioNoteLoose(e.loose.c_str(), cost.open, cost.read);
		return ok;
	}
	Archive& a = *s_archives[e.archive];
	out.resize(e.size);
	return readArchive(a, e.offset, out.data(), e.size);
}

bool readHead(const std::string& path, std::vector<u8>& out, size_t n)
{
	Entry e;
	if (!entryOf(path, e))
		return false;
	if (!e.loose.empty())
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
	SysLockGuard<SysLock> g(&s_filesLock);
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
#ifdef __vita__
// (#42) The way this build's first launch measured kept on the card, and taken from it on the next launches: the
// measuring was half a second of every launch, and every launch of #38 to #41 (34) came to the same (sceIoPread). A new
// build, a missing or unreadable file: measured again
static const char* const kCardChoice = "ux0:data/vitawind/card.txt";
#endif

void probeCard()
{
	if (s_archives.empty())
		return;
	Archive& a = *s_archives[0];
#ifdef __vita__
	if (a.fd >= 0)
		if (FILE* f = fopen(kCardChoice, "r"))
		{
			char line[64] = {}, way[16] = {};
			int build = 0;
			const bool read = fgets(line, sizeof(line), f) && sscanf(line, "%d %15s", &build, way) == 2;
			fclose(f);
			if (read && build == kVitaWindBuild && (strcmp(way, "pread") == 0 || strcmp(way, "stdio") == 0))
			{
				s_pread = strcmp(way, "pread") == 0;
				logf("vfs: archives read %s this session (as this build's first launch measured the card: card.txt)",
					s_pread ? "by sceIoPread" : "through stdio (seek and read)");
				return;
			}
		}
#endif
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
	std::vector<std::string> loose;
	{
		SysLockGuard<SysLock> g(&s_filesLock);
		for (auto& kv : s_files)
			if (!kv.second.loose.empty() && loose.size() < 8)
				loose.push_back(kv.second.loose);
	}
	for (auto& path : loose)
	{
		if (sysTicksToMs(sysTick() - began) > 6000.0f)
			continue;
		const u64 t0 = sysTick();
		if (FILE* f = fopen(path.c_str(), "rb"))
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
#ifdef __vita__
	if (canPread)
		if (FILE* f = fopen(kCardChoice, "w"))
		{
			fprintf(f, "%d %s\n", kVitaWindBuild, s_pread ? "pread" : "stdio");
			fclose(f);
		}
#endif
}

size_t fileCount()
{
	SysLockGuard<SysLock> g(&s_filesLock);
	return s_files.size();
}

size_t archiveCount()
{
	return s_archives.size();
}
}
