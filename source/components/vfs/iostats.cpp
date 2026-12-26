#include "components/vfs/iostats.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <strings.h>
#include <cctype>

#include "components/debug/debuglog.hpp"

namespace
{
// One thread's (by name: the stream jobs come and go under one name and share a row)
struct Row
{
	const char* name = nullptr;
	std::atomic<u32> reads[IO_KINDS] = {}, kb[IO_KINDS] = {};
	std::atomic<u32> waitUs{ 0 }, seekUs{ 0 }, readUs{ 0 }, openUs{ 0 }, overlapped{ 0 }, slowestUs{ 0 };
};

const int kRows = 12;
Row s_rows[kRows];
std::atomic<int> s_rowCount{ 0 };
SysLock s_rowLock = {};
std::atomic<int> s_inFlight{ 0 };

Row* rowOf()
{
	ThreadSlot& slot = sysThreadSlot();
	if (slot.ioRow)
		return (Row*)slot.ioRow;
	const char* name = sysIsMainThread() ? "main" : slot.name ? slot.name : "other";
	SysLockGuard<SysLock> g(&s_rowLock);
	int n = s_rowCount.load();
	Row* row = nullptr;
	for (int i = 0; i < n && !row; i++)
		if (strcmp(s_rows[i].name, name) == 0)
			row = &s_rows[i];
	if (!row && n >= kRows)
		row = &s_rows[kRows - 1];      // (the last row takes any past the table)
	if (!row)
	{
		s_rows[n].name = name;
		s_rowCount.store(n + 1);
		row = &s_rows[n];
	}
	slot.ioRow = row;
	return row;
}

u32 us(u64 ticks)
{
	return (u32)(ticks * 1000000ULL / kSysTickHz);
}

// What was logged last for each row, to log the difference
struct Seen
{
	u32 reads[IO_KINDS] = {}, kb[IO_KINDS] = {}, waitUs = 0, seekUs = 0, readUs = 0, openUs = 0, overlapped = 0;
};
Seen s_seen[kRows];
}

bool ioBegin()
{
	return s_inFlight.fetch_add(1) > 0;
}

void ioEnd(IoKind kind, u32 bytes, const IoCost& c, bool overlapped)
{
	s_inFlight.fetch_sub(1);
	Row* r = rowOf();
	r->reads[kind].fetch_add(1);
	r->kb[kind].fetch_add((bytes + 1023) >> 10);
	r->waitUs.fetch_add(us(c.wait));
	r->seekUs.fetch_add(us(c.seek));
	r->readUs.fetch_add(us(c.read));
	r->openUs.fetch_add(us(c.open));
	if (overlapped)
		r->overlapped.fetch_add(1);
	const u32 all = us(c.wait + c.seek + c.read + c.open);
	u32 was = r->slowestUs.load();
	while (all > was && !r->slowestUs.compare_exchange_weak(was, all))
	{
	}
	ThreadSlot& slot = sysThreadSlot();
	slot.ioTicks += c.wait + c.seek + c.read + c.open;
	LoadSplit& s = slot.split;
	s.ioWait += c.wait;
	s.ioSeek += c.seek;
	s.ioRead += c.read;
	s.ioOpen += c.open;
	s.ioBytes += bytes;
	s.ioReads++;
	s.ioOverlapped += overlapped;
}

u64 ioThreadTicks()
{
	return sysThreadSlot().ioTicks;
}

namespace
{
struct Folder { char name[24] = {}; u32 opens = 0, slow = 0; u64 openTicks = 0, readTicks = 0, worst = 0; };
const int kFolders = 16;
Folder s_folders[kFolders];
int s_folderCount = 0;
SysLock s_folderLock = {};
// (#37) the converted files' opens, the same way
Folder s_conv[kFolders];
int s_convCount = 0;
}

void ioNoteConverted(const char* path, u64 openTicks)
{
	// the converter's data folder's first folder under it ("cells", "fp"), else the file's own folder's name
	char name[24] = "other";
	const char* at = strstr(path, "/data/");
	at = at ? at + 6 : nullptr;
	if (at)
	{
		const char* end = strchr(at, '/');
		if (!end)
			snprintf(name, sizeof(name), "folder itself");
		else
			snprintf(name, sizeof(name), "%.*s", (int)(end - at) < 23 ? (int)(end - at) : 23, at);
	}
	SysLockGuard<SysLock> g(&s_folderLock);
	int i = 0;
	while (i < s_convCount && strcmp(s_conv[i].name, name) != 0)
		i++;
	if (i == s_convCount)
	{
		if (s_convCount == kFolders)
			i = kFolders - 1;
		else
			snprintf(s_conv[s_convCount++].name, sizeof(Folder::name), "%s", name);
	}
	Folder& f = s_conv[i];
	f.opens++;
	f.openTicks += openTicks;
	f.worst = openTicks > f.worst ? openTicks : f.worst;
	if (sysTicksToMs(openTicks) > 50.0f)
		f.slow++;
}

void ioNoteLoose(const char* path, u64 openTicks, u64 readTicks)
{
	// (the folder under Data Files, or the converter's "files/" folder and its first under it)
	char name[24] = "other";
	const char* at = nullptr;
	const char* prefix = "";
	for (const char* p = path; *p; p++)
		if (strncasecmp(p, "Data Files/", 11) == 0)
			at = p + 11, prefix = "";
		else if (strncmp(p, "/files/", 7) == 0)
			at = p + 7, prefix = "converter ";
	if (at)
	{
		const char* end = strchr(at, '/');
		if (!end)
			snprintf(name, sizeof(name), "%sfolder itself", prefix);
		else
		{
			int len = (int)(end - at);
			snprintf(name, sizeof(name), "%s%.*s", prefix, len, at);
			for (char* c = name; *c; c++)
				*c = (char)tolower((unsigned char)*c);
		}
	}
	SysLockGuard<SysLock> g(&s_folderLock);
	int i = 0;
	while (i < s_folderCount && strcmp(s_folders[i].name, name) != 0)
		i++;
	if (i == s_folderCount)
	{
		if (s_folderCount == kFolders)
			i = kFolders - 1;                     // (the last stands for the rest)
		else
			snprintf(s_folders[s_folderCount++].name, sizeof(Folder::name), "%s", name);
	}
	Folder& f = s_folders[i];
	f.opens++;
	f.openTicks += openTicks;
	f.readTicks += readTicks;
	f.worst = openTicks > f.worst ? openTicks : f.worst;
	if (sysTicksToMs(openTicks) > 50.0f)
		f.slow++;
}

static void logFolders()
{
	std::string line;
	SysLockGuard<SysLock> g(&s_folderLock);
	for (int i = 0; i < s_folderCount; i++)
	{
		Folder& f = s_folders[i];
		if (!f.opens)
			continue;
		char b[160];
		snprintf(b, sizeof(b), "%s%s %u (open %.1f ms each, worst %.0f, %u over 50 ms; read %.0f ms)", line.empty() ? "" : "; ",
			f.name, f.opens, sysTicksToMs(f.openTicks) / f.opens, sysTicksToMs(f.worst), f.slow, sysTicksToMs(f.readTicks));
		line += b;
		f.opens = f.slow = 0;
		f.openTicks = f.readTicks = f.worst = 0;
	}
	if (!line.empty())
		logf("io: loose files by folder: %s", line.c_str());
	line.clear();
	for (int i = 0; i < s_convCount; i++)
	{
		Folder& f = s_conv[i];
		if (!f.opens)
			continue;
		char b[160];
		snprintf(b, sizeof(b), "%s%s %u (open %.1f ms each, worst %.0f, %u over 50 ms)", line.empty() ? "" : "; ", f.name, f.opens,
			sysTicksToMs(f.openTicks) / f.opens, sysTicksToMs(f.worst), f.slow);
		line += b;
		f.opens = f.slow = 0;
		f.openTicks = f.worst = 0;
	}
	if (!line.empty())
		logf("io: converted files by folder: %s", line.c_str());
}

void ioLogSummary()
{
	logFolders();
	static const char* const kKinds[IO_KINDS] = { "archive", "loose", "cell" };
	const int n = s_rowCount.load();
	for (int i = 0; i < n; i++)
	{
		Row& r = s_rows[i];
		Seen& was = s_seen[i];
		Seen now;
		for (int k = 0; k < IO_KINDS; k++)
			now.reads[k] = r.reads[k].load(), now.kb[k] = r.kb[k].load();
		now.waitUs = r.waitUs.load(), now.seekUs = r.seekUs.load(), now.readUs = r.readUs.load(), now.openUs = r.openUs.load();
		now.overlapped = r.overlapped.load();
		u32 reads = 0;
		std::string kinds;
		for (int k = 0; k < IO_KINDS; k++)
		{
			const u32 dr = now.reads[k] - was.reads[k], dk = now.kb[k] - was.kb[k];
			reads += dr;
			if (dr)
				kinds += std::string(kinds.empty() ? "" : ", ") + kKinds[k] + " " + std::to_string(dr) + " (" + std::to_string(dk)
					+ " KB)";
		}
		if (reads)
		{
			const float wait = (now.waitUs - was.waitUs) / 1000.0f, seek = (now.seekUs - was.seekUs) / 1000.0f;
			const float read = (now.readUs - was.readUs) / 1000.0f, open = (now.openUs - was.openUs) / 1000.0f;
			u32 kb = 0;
			for (int k = 0; k < IO_KINDS; k++)
				kb += now.kb[k] - was.kb[k];
			const float ms = wait + seek + read + open;
			logf("io: %s %u reads: %s; %.0f ms (queue %.0f, seek %.0f, read %.0f, open %.0f), %.2f MB/s, %u while another read "
				"ran, slowest %.0f ms", r.name, reads, kinds.c_str(), ms, wait, seek, read, open,
				ms > 0.0f ? kb / 1024.0f / (ms / 1000.0f) : 0.0f, now.overlapped - was.overlapped, r.slowestUs.load() / 1000.0f);
		}
		r.slowestUs.store(0);
		was = now;
	}
	// How busy each thread was since the last (a share of the time between: 100% is a whole core)
	static SysThreadBusy seen[24];
	static int seenCount = 0;
	static u64 seenAt = 0;
	SysThreadBusy busy[24];
	const int got = sysThreadBusy(busy, 24);
	const u64 at = sysTick();
	if (got > 0 && seenAt)
	{
		const float span = (float)(at - seenAt) * 1000000.0f / kSysTickHz;
		std::string line;
		for (int i = 0; i < got; i++)
		{
			u64 before = 0;
			for (int j = 0; j < seenCount; j++)
				if (strcmp(seen[j].name, busy[i].name) == 0)
					before = seen[j].us;
			const u64 d = busy[i].us > before ? busy[i].us - before : 0;
			if (d * 200 >= (u64)span)          // (0.5% and more)
			{
				char part[64];
				snprintf(part, sizeof(part), "%s%s %.0f%%", line.empty() ? "" : ", ", busy[i].name, d * 100.0f / span);
				line += part;
			}
		}
		if (!line.empty())
			logf("threads busy: %s", line.c_str());
	}
	for (int i = 0; i < got; i++)
		seen[i] = busy[i];
	seenCount = got;
	seenAt = at;
}
