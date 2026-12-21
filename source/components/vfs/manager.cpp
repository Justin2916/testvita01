#include "components/vfs/manager.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>

#include "components/debug/debuglog.hpp"

namespace
{
// One archive: its file open for reads (one at a time: a seek and a read under its lock)
struct Archive
{
	std::string path;
	FILE* f = nullptr;
	SysLock lock = {};
};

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
		if (a->f)
			fclose(a->f);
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
	if (e.archive < 0)
	{
		FILE* f = fopen(e.loose.c_str(), "rb");
		if (!f)
			return false;
		fseek(f, 0, SEEK_END);
		long n = ftell(f);
		fseek(f, 0, SEEK_SET);
		bool ok = n >= 0;
		if (ok)
		{
			out.resize((size_t)n);
			ok = n == 0 || fread(out.data(), 1, (size_t)n, f) == (size_t)n;
		}
		fclose(f);
		return ok;
	}
	Archive& a = *s_archives[e.archive];
	out.resize(e.size);
	SysLockGuard<SysLock> g(&a.lock);
	return fseek(a.f, (long)e.offset, SEEK_SET) == 0 && (e.size == 0 || fread(out.data(), 1, e.size, a.f) == e.size);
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
	SysLockGuard<SysLock> g(&a.lock);
	return fseek(a.f, (long)e.offset, SEEK_SET) == 0 && fread(out.data(), 1, out.size(), a.f) == out.size();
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

size_t fileCount()
{
	return s_files.size();
}

size_t archiveCount()
{
	return s_archives.size();
}
}
