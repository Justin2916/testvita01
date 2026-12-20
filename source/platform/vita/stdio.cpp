// The C library's missing lock. VitaSDK's newlib is built with its stdio locks empty: __sfp, which finds a free FILE for
// fopen, ran unguarded, so two threads opening a file at the same moment could be given the same FILE. One of them then read
// from, and closed, the other's file: the sound thread stopped the game in fseek (a file descriptor nobody had any more).
// Linked with --wrap=__sfp (CMakeLists.txt), every fopen comes here for its FILE. It is taken (its flags set) when __sfp
// returns, and fclose gives it back with its last write, so nothing else needs the lock; the open itself stays outside it.
#include "platform/sys.hpp"

#include <cstdio>

extern "C"
{
__FILE* __real___sfp(struct _reent* r);
__FILE* __wrap___sfp(struct _reent* r);
}

static SysLock s_filesLock = {};

__FILE* __wrap___sfp(struct _reent* r)
{
	SysLockGuard<SysLock> g(&s_filesLock);
	__FILE* f = __real___sfp(r);
	__sync_synchronize();
	return f;
}
