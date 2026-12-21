// <malloc.h> where the host has one (Windows' MinGW, Linux); macOS has none (its allocator's header is
// <malloc/malloc.h>): there nothing else is wanted from it, mallinfo being native_compat.h's
#pragma once
#if __has_include_next(<malloc.h>)
#include_next <malloc.h>
#else
#include <stdlib.h>
#endif
