// VirtualAlloc and VirtualFree for the tests that build the sound cache, without windows.h
#pragma once
#include <cstddef>
#ifndef MEM_COMMIT
#define MEM_COMMIT 0x1000
#define MEM_RESERVE 0x2000
#define MEM_RELEASE 0x8000
#define PAGE_READWRITE 4
#endif
#ifdef _WIN32
extern "C" __declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, unsigned long, unsigned long);
extern "C" __declspec(dllimport) int __stdcall VirtualFree(void*, size_t, unsigned long);
#else
#include <map>
#include <sys/mman.h>
inline std::map<void*, size_t> vm_blocks;
inline void* VirtualAlloc(void* at, size_t bytes, unsigned what, unsigned)
{
	if (what == MEM_RESERVE)
	{
		void* p = mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
		if (p == MAP_FAILED) return nullptr;
		vm_blocks[p] = bytes;
		return p;
	}
	// whole pages, as Windows does
	const size_t from = size_t(at) & ~size_t(4095), to = (size_t(at) + bytes + 4095) & ~size_t(4095);
	return mprotect((void*)from, to - from, PROT_READ | PROT_WRITE) ? nullptr : at;
}
inline int VirtualFree(void* p, size_t, unsigned) { munmap(p, vm_blocks[p]); vm_blocks.erase(p); return 1; }
#endif
