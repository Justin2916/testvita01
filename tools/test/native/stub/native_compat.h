// Force-included into every file of the native test build (tools/test/native). Lets the game's own source run
// headless on the PC: the console's "ux0:" paths land in a folder, the POSIX bits Windows lacks are filled in, the
// heap's numbers are stand-ins.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include "malloc.h"          // (the host's, else nothing: stub/malloc.h)
#include <algorithm>
#include <vector>
#include <string>
#include <map>
#include <set>
#include <list>
#include <deque>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>

// ---- paths: ux0:data/vitawind/... is NATIVE_SD's data/vitawind (default build/native/sd); .../data is VITAWIND_DATA (out/world ...)
const char* nativePath(const char* path);
FILE* native_fopen(const char* path, const char* mode);
int native_stat(const char* path, struct stat* st);
int native_remove(const char* path);
int native_rename(const char* from, const char* to);
int native_mkdir(const char* path, int mode);
int native_rmdir(const char* path);
DIR* native_opendir(const char* path);
FILE* native_fmemopen(void* buf, size_t size, const char* mode);
// remove() is also std::remove(first, last, value): the helpers below sort the two apart
namespace std { template<class I, class T> I native_remove_dispatch(I a, I b, const T& v) { return std::remove(a, b, v); }
	inline int native_remove_dispatch(const char* p) { return native_remove(p); } }
template<class I, class T> I native_remove_dispatch(I a, I b, const T& v) { return std::remove(a, b, v); }
inline int native_remove_dispatch(const char* p) { return native_remove(p); }
// (the system headers that declare these come first: a macro in front of their declarations breaks them)
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#undef F_LOCK        // (glibc's lockf constants; the script functions F_LOCK / F_UNLOCK are enumerators)
#undef F_ULOCK
#undef F_TLOCK
#undef F_TEST
#define fopen(p, m) native_fopen(p, m)
#define stat(p, s) native_stat(p, s)
#define remove(...) native_remove_dispatch(__VA_ARGS__)
#define rename(a, b) native_rename(a, b)
#define mkdir(p, m) native_mkdir(p, m)
#define rmdir(p) native_rmdir(p)
#define opendir(p) native_opendir(p)
#define fmemopen(b, n, m) native_fmemopen(b, n, m)

// ---- heap
#ifdef NATIVE_MEMCAP
// the memory checker's arena (native_heap.cpp): newlib's numbers
struct NativeMallinfo { int uordblks, fordblks; };
extern "C" NativeMallinfo nativeMallinfo();
#define mallinfo() nativeMallinfo()
#else
struct mallinfo_t { int uordblks, fordblks; };
#define mallinfo() mallinfo_t{ 0, 0 }
#endif

// ---- the error screen, the crash handler: nothing to install
#define WRITE_DATA_TO_HANDLER_STACK 0

// ---- rand(): devkitARM's newlib generator (64-bit LCG, starts at seed 1), so a run draws the same numbers as the
// 3DS does; the PC's libc has another sequence and (on Windows) RAND_MAX 32767
inline uint64_t& newlib_rand_state() { static uint64_t s = 1; return s; }
inline int newlib_rand() { uint64_t& s = newlib_rand_state(); s = s * 6364136223846793005ULL + 1; return (int)((s >> 32) & 0x7fffffff); }
inline void newlib_srand(unsigned seed) { newlib_rand_state() = seed; }
#undef RAND_MAX
#define RAND_MAX 0x7fffffff
#ifdef NATIVE_NEWLIB_RAND
#define rand() newlib_rand()
#define srand(seed) newlib_srand(seed)
#endif
