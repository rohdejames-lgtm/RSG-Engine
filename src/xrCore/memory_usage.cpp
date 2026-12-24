#include "stdafx.h"
#include <malloc.h>
#include <errno.h>
#include <psapi.h>

XRCORE_API void vminfo(size_t* _free, size_t* reserved, size_t* committed)
{
	MEMORY_BASIC_INFORMATION memory_info;
	memory_info.BaseAddress = 0;
	*_free = *reserved = *committed = 0;
	while (VirtualQuery(memory_info.BaseAddress, &memory_info, sizeof(memory_info)))
	{
		switch (memory_info.State)
		{
		case MEM_FREE:
			*_free += memory_info.RegionSize;
			break;
		case MEM_RESERVE:
			*reserved += memory_info.RegionSize;
			break;
		case MEM_COMMIT:
			*committed += memory_info.RegionSize;
			break;
		}
		memory_info.BaseAddress = (char*)memory_info.BaseAddress + memory_info.RegionSize;
	}
}

xrCriticalSection mem_lock;
XRCORE_API void log_vminfo()
{
    xrCriticalSectionGuard g(mem_lock);
	PROF_EVENT("log_vminfo", PROF_CAT(Debug));
	size_t w_free, w_reserved, w_committed;
	vminfo(&w_free, &w_reserved, &w_committed);
	Msg(
		"* [win32]: free[%lld K], reserved[%lld K], committed[%lld K]",
		w_free / 1024,
		w_reserved / 1024,
		w_committed / 1024
	);
}

size_t xrMemory::mem_usage(bool assert)
{
	if (!assert)
	{
		// From NextRay Engine
		PROCESS_MEMORY_COUNTERS_EX counters = {};
		counters.cb = sizeof(counters);
		if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&counters, sizeof(counters)))
			return counters.PrivateUsage;
		return 0;
	}

    xrCriticalSectionGuard g(mem_lock);
	PROF_EVENT("mem_usage", PROF_CAT(Debug));
	_HEAPINFO hinfo = {};
	int status;
	size_t bytesUsed = 0;
	// Other threads allocate and free while a level loads. Without the lock over the whole walk the entry it goes on
	// from can be gone, which reads as a bad node in a healthy heap (upstream pull request 966)
	const HANDLE crt_heap = (HANDLE)_get_heap_handle();
	const BOOL heap_locked = HeapLock(crt_heap);
	while ((status = _heapwalk(&hinfo)) == _HEAPOK)
	{
		if (hinfo._useflag == _USEDENTRY)
			bytesUsed += hinfo._size;
	}
	if (heap_locked)
		HeapUnlock(crt_heap);
	switch (status)
	{
	case _HEAPEMPTY:
		break;
	case _HEAPEND:
		break;
	case _HEAPBADPTR:
		if (assert) FATAL("bad pointer to heap");
		break;
	case _HEAPBADBEGIN:
        if (assert) FATAL("bad start of heap");
		break;
	case _HEAPBADNODE:
        if (assert) FATAL("bad node in heap");
		break;
	}
	return bytesUsed;
}
