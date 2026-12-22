#include "components/vfs/iostats.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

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

void ioLogSummary()
{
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
