#include "components/debug/logpack.hpp"
#include "components/debug/debuglog.hpp"
#include "components/debug/logkeep.hpp"
#include "platform/sys.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <set>
#include <sys/stat.h>
#include <vector>
#include <zlib.h>

static const char* const kZip = "ux0:data/vitawind/vitawind-logs.zip";
static const char* const kZipOld = "ux0:data/vitawind/vitawind-logs-previous.zip";
static const char* const kNotesDir = "ux0:data/vitawind/notes";
static const char* const kNotesPacked = "ux0:data/vitawind/notes/packed.txt";

static std::set<std::string> readList(const char* path)
{
	std::set<std::string> out;
	if (FILE* f = fopen(path, "r"))
	{
		char line[160];
		while (fgets(line, sizeof(line), f))
		{
			std::string s(line);
			while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
				s.pop_back();
			out.insert(s);
		}
		fclose(f);
	}
	return out;
}

static std::vector<std::string> notesWaiting()
{
	std::vector<std::string> out;
	const std::set<std::string> packed = readList(kNotesPacked);
	if (DIR* d = opendir(kNotesDir))
	{
		while (dirent* e = readdir(d))
		{
			const std::string n = e->d_name;
			if (n == "." || n == ".." || n == "packed.txt" || packed.count(n))
				continue;
			out.push_back(n);
		}
		closedir(d);
	}
	return out;
}

int logPackWaiting()
{
	int n = 0;
	for (const KeptLog& k : logKeptList())
		n += !k.packed;
	return n + (int)notesWaiting().size();
}

// ---- a zip file, written as it goes: each file deflated (raw, level 6), the central directory at the end
namespace
{
struct Entry { std::string name; u32 crc, packed, size, offset; u16 method; };

struct ZipOut
{
	FILE* f = nullptr;
	std::vector<Entry> entries;
	u32 at = 0;
	bool ok = true;

	void put16(u16 v) { u8 b[2] = { (u8)v, (u8)(v >> 8) }; write(b, 2); }
	void put32(u32 v) { u8 b[4] = { (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24) }; write(b, 4); }
	void write(const void* p, size_t n)
	{
		if (ok && fwrite(p, 1, n, f) != n)
			ok = false;
		at += (u32)n;
	}
	void local(const Entry& e)
	{
		put32(0x04034b50); put16(20); put16(0); put16(e.method); put16(0); put16(0x21);   // (time 0:00, 1 Jan 1980)
		put32(e.crc); put32(e.packed); put32(e.size); put16((u16)e.name.size()); put16(0);
		write(e.name.data(), e.name.size());
	}
	// One file from the card into the zip (whole in memory: the logs are a few MB at most; past 24 MB it's left out)
	bool add(const std::string& path, const std::string& name)
	{
		FILE* in = fopen(path.c_str(), "rb");
		if (!in)
			return false;
		fseek(in, 0, SEEK_END);
		const long n = ftell(in);
		fseek(in, 0, SEEK_SET);
		if (n < 0 || n > 24L * 1024 * 1024)
		{
			fclose(in);
			logf("pack: %s left out (%ld bytes)", name.c_str(), n);
			return false;
		}
		std::vector<u8> raw((size_t)n);
		const bool read = n == 0 || fread(raw.data(), 1, (size_t)n, in) == (size_t)n;
		fclose(in);
		if (!read)
			return false;
		Entry e;
		e.name = name;
		e.size = (u32)n;
		e.crc = (u32)crc32(0L, raw.data(), (uInt)raw.size());
		e.offset = at;
		std::vector<u8> out(compressBound((uLong)raw.size()) + 64);
		z_stream z = {};
		bool packedOk = deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK;
		if (packedOk)
		{
			z.next_in = raw.data();
			z.avail_in = (uInt)raw.size();
			z.next_out = out.data();
			z.avail_out = (uInt)out.size();
			packedOk = deflate(&z, Z_FINISH) == Z_STREAM_END;
			e.packed = (u32)z.total_out;
			deflateEnd(&z);
		}
		e.method = packedOk && e.packed < e.size ? 8 : 0;
		if (e.method == 0)
			e.packed = e.size;
		local(e);
		write(e.method ? out.data() : raw.data(), e.packed);
		entries.push_back(e);
		return ok;
	}
	void finish()
	{
		const u32 dirAt = at;
		for (const Entry& e : entries)
		{
			put32(0x02014b50); put16(20); put16(20); put16(0); put16(e.method); put16(0); put16(0x21);
			put32(e.crc); put32(e.packed); put32(e.size); put16((u16)e.name.size()); put16(0); put16(0); put16(0); put16(0);
			put32(0); put32(e.offset);
			write(e.name.data(), e.name.size());
		}
		const u32 dirSize = at - dirAt;
		put32(0x06054b50); put16(0); put16(0); put16((u16)entries.size()); put16((u16)entries.size());
		put32(dirSize); put32(dirAt); put16(0);
	}
};
}

PackResult logPack()
{
	PackResult r;
	const u64 t0 = sysTimeMs();
	logf("pack: packing the logs");
	logFlush();                          // (this launch's lines so far, on the card first)
	const std::string tmp = std::string(kZip) + ".tmp";
	ZipOut z;
	z.f = fopen(tmp.c_str(), "wb");
	if (!z.f)
	{
		r.why = "The file couldn't be made on the memory card.";
		return r;
	}
	std::vector<std::string> logsIn, notesIn;
	for (const KeptLog& k : logKeptList())
		if (!k.packed && z.add(std::string(VITAWIND_LOG_DIR "/") + k.name, "logs/" + k.name))
			logsIn.push_back(k.name);
	// (this launch's log as it is now: the next start keeps it whole in logs/, and the next pack takes it again; the report
	// keeps the longer of the two)
	z.add("ux0:data/vitawind/log.txt", std::string("logs/") + (logLaunchName()[0] ? logLaunchName() : "this-launch") + "_so-far.txt");
	for (const std::string& n : notesWaiting())
		if (z.add(std::string(kNotesDir) + "/" + n, "notes/" + n))
			notesIn.push_back(n);
	if (DIR* d = opendir("ux0:data/vitawind/benchmark"))
	{
		while (dirent* e = readdir(d))
			if (strncmp(e->d_name, "results-", 8) == 0 || strcmp(e->d_name, "route.txt") == 0)   // (#38 fix: the route too)
				z.add(std::string("ux0:data/vitawind/benchmark/") + e->d_name, std::string("benchmark/") + e->d_name);
		closedir(d);
	}
	for (const char* n : { "crash.txt", "watchdog.txt", "settings.txt" })
		z.add(std::string("ux0:data/vitawind/") + n, n);
	z.finish();
	const bool ok = z.ok;
	fclose(z.f);
	if (!ok)
	{
		remove(tmp.c_str());
		r.why = "Writing the file failed (the memory card may be full).";
		logf("pack: FAILED writing %s", tmp.c_str());
		return r;
	}
	remove(kZipOld);
	rename(kZip, kZipOld);
	if (rename(tmp.c_str(), kZip) != 0)
	{
		r.why = "The file couldn't be put in place.";
		return r;
	}
	logMarkPacked(logsIn);
	if (!notesIn.empty())
		if (FILE* f = fopen(kNotesPacked, "a"))
		{
			for (const std::string& n : notesIn)
				fprintf(f, "%s\n", n.c_str());
			fclose(f);
		}
	r.ok = true;
	r.files = (int)z.entries.size();
	r.bytes = z.at;
	logf("pack: %s, %d files (%d launches' logs, %d notes), %llu KB, in %llu ms", kZip, r.files, (int)logsIn.size(),
		(int)notesIn.size(), r.bytes / 1024, (unsigned long long)(sysTimeMs() - t0));
	return r;
}
