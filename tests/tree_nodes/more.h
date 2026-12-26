// In front of tests/gpu_rays/stubs/stdafx.h: what the rest of xrCDB needs, and memory at a chosen place
#pragma once
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// The engine's memory begins at a multiple of 16. Where a block lies in its cache line of 64 bytes is chosen here
extern unsigned g_place;
inline void* test_alloc(size_t size)
{
	char* block = (char*)calloc(size + 192, 1);
	char* p = (char*)((uintptr_t(block) + 127) & ~uintptr_t(63)) + g_place;
	((void**)p)[-1] = block;
	return p;
}
inline void test_free(void* p) { if (p) free(((void**)p)[-1]); }
template <class T> T* xr_alloc_raw(size_t n) { return (T*)test_alloc(n * sizeof(T)); }
#define CALLOC_RAW(type, count) xr_alloc_raw<type>(count)
#define xr_sprintf snprintf
inline unsigned GetCurrentProcessId() { return 1; }
#ifndef _WIN32
#define _fileno fileno
inline int _commit(int) { return 0; }
#endif
namespace load_times { struct step { step(const char*) {} }; }
#define OPC_NO_WINDOWS
