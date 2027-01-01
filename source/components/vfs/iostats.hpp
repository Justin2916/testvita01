#pragma once

#include "platform/sys.hpp"

// What reading the card costs, to tell apart where a slow read's time goes (BUILD_PERFORMANCE_HISTORY.md, #28: textures
// arrived at 0.3-1.8 MB/s against the card's ~11.8): the wait for an archive's lock (another thread reading it), the
// seek, the read itself, opening a loose file, and whether another read was under way at the same moment (the card
// serves one at a time). Counted by thread (its sysThreadCreate name: mw-stream, mw-sounds ...; "main"), summed into the
// reading thread's load split (sys.hpp's ThreadSlot) (a cell's read line), and logged every 10 s for the threads that read anything.

enum IoKind
{
	IO_ARCHIVE,      // a file inside a .bsa
	IO_LOOSE,        // a loose file under Data Files or the converter's folder
	IO_CEL,          // a converted cell's own files (.cel / .act), read as they inflate
	IO_KINDS
};

struct IoCost
{
	u64 wait = 0, seek = 0, read = 0, open = 0;     // ticks (sysTick)
};

// Around each read: true when another thread's read was already under way (the read then shares the card)
bool ioBegin();
void ioEnd(IoKind kind, u32 bytes, const IoCost& cost, bool overlapped);

// The card time this thread has spent so far (wait, seek, read, open), in ticks: before and after a piece of work, how
// much of it was the card (the "ai: ... took" and "distant: ..." lines)
u64 ioThreadTicks();

// (#36) A loose file read, by the folder it is in (Data Files' own top folder, textures, icons, sound ..., or the
// converter's): how often each is opened and what the opens cost, to see whether a folder of thousands of files is slow
// to open in (logged with the 10 s summary, "io: loose files by folder")
void ioNoteLoose(const char* path, u64 openTicks, u64 readTicks);
// (#37) A converted file opened (zopen: a cell's files, a piece of clothing or body, a skeleton ...), by its folder in the
// converter's (cells, fp ...; cells' 64 subfolders as one): its opens' times, "io: converted files by folder", with how many
// opened while another file was being opened or read
void ioNoteConverted(const char* path, u64 openTicks);

// Every 10 s from the main loop: "io: <thread> ..." for each thread that read since the last
void ioLogSummary();
