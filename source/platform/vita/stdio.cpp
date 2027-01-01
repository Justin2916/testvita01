// The C library's missing lock. VitaSDK's newlib is built with its stdio locks empty: __sfp, which finds a free FILE for
// fopen, ran unguarded, so two threads opening a file at the same moment could be given the same FILE. One of them then read
// from, and closed, the other's file: the sound thread stopped the game in fseek (a file descriptor nobody had any more).
// Linked with --wrap=__sfp (CMakeLists.txt), every fopen comes here for its FILE. It is taken (its flags set) when __sfp
// returns, and fclose gives it back with its last write, so nothing else needs the lock; the open itself stays outside it.
#include "platform/sys.hpp"

#include <cstdio>
#include <cstring>

extern "C"
{
__FILE* __real___sfp(struct _reent* r);
__FILE* __wrap___sfp(struct _reent* r);
FILE* __real_fopen(const char* path, const char* mode);
FILE* __wrap_fopen(const char* path, const char* mode);
}

static SysLock s_filesLock = {};

__FILE* __wrap___sfp(struct _reent* r)
{
	SysLockGuard<SysLock> g(&s_filesLock);
	__FILE* f = __real___sfp(r);
	__sync_synchronize();
	return f;
}

// (#36) A file opened to be read gets a 64 KB buffer. newlib buffers a file with what fstat says its block is, and the
// SDK's answers none, so it falls back to BUFSIZ, 1 KB: fread then asks the card for 1 KB at a time however much it was
// asked for (fread.c refills the buffer in a loop; only an unbuffered stream reads straight into the caller's memory).
// The card probe at every start measured it: 1 MB in 64 KB freads, 1.96 MB/s through stdio against 10.4 by sceIoPread,
// the same card, the same file (every #31 to #35 log). The cells' files, the converter's pictures, the icon pages, the
// sounds and the world map's picture were all read that way; only the archives went by sceIoPread. 64 KB is where the
// card's curve flattens (vitasdk/newlib's own measurement on hardware: 1 KB 2.64 MB/s, 16 KB 9.93, 64 KB 11.12) and what
// Sony's own C library uses. The buffer is the C library's, given back by fclose; writing streams (saves, the log) keep
// theirs. ux0:data/vitawind/smallreads present: the C library's own buffer as before #36, for comparison runs
bool g_bigReads = true;
static const size_t kReadBuffer = 64 * 1024;

FILE* __wrap_fopen(const char* path, const char* mode)
{
	FILE* f = __real_fopen(path, mode);
	if (f && g_bigReads && mode && mode[0] == 'r' && !strchr(mode, '+'))
		setvbuf(f, nullptr, _IOFBF, kReadBuffer);          // (no room for it: newlib leaves the stream as it was)
	return f;
}
