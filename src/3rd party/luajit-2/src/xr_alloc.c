#include "xr_alloc.h"
#include "lj_def.h"
#include "lj_arch.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef long (*PNTAVM)(HANDLE handle, void **addr, ULONG zbits,
		       size_t *size, ULONG alloctype, ULONG prot);
extern PNTAVM ntavm;
/* Number of top bits of the lower 32 bits of an address that must be zero.
** Apparently 0 gives us full 64 bit addresses and 1 gives us the lower 2GB.
*/
#define NTAVM_ZEROBITS		1

#define MAX_SIZE_T		(~(size_t)0)
#define MFAIL			((void *)(MAX_SIZE_T))

/* One lock for both arenas: script workers are inside Lua while the game's state is */
static SRWLOCK g_arenaLock = SRWLOCK_INIT;
#define XR_ARENA_LOCK() AcquireSRWLockExclusive(&g_arenaLock)
#define XR_ARENA_UNLOCK() ReleaseSRWLockExclusive(&g_arenaLock)
#include "xr_arena.h"

// Луаджит выделяет память кусками, кратными 128К
// Поэтому сделаю два пула по эти размеры
#define CHUNK_COUNT 8192
/* Script workers: 64 MB. Reserved at start, committed when the first worker asks */
#define WORKER_CHUNK_COUNT 1024

static int inited = 0;
static xr_arena g_mainArena;
static char g_heapMap[CHUNK_COUNT + 1];
static xr_arena g_workerArena;
static char g_workerMap[WORKER_CHUNK_COUNT + 1];
static int g_workerCommitted = 0;
/* Set on script worker threads only */
static __declspec(thread) int t_workerThread = 0;

void XR_INIT()
{
	if (inited)
		return;
	void* heap = NULL;
	size_t size = (size_t)XR_CHUNK_SIZE * CHUNK_COUNT;
	long st = ntavm(INVALID_HANDLE_VALUE, &heap, NTAVM_ZEROBITS, &size,
	                MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
	xr_arena_init(&g_mainArena, st >= 0 ? heap : NULL, g_heapMap, CHUNK_COUNT);

	/* Address space only, so that nothing is paid while script workers are off.
	** If there is none left the arena does not exist and workers cannot start. */
	void* worker = NULL;
	size = (size_t)XR_CHUNK_SIZE * WORKER_CHUNK_COUNT;
	st = ntavm(INVALID_HANDLE_VALUE, &worker, NTAVM_ZEROBITS, &size,
	           MEM_RESERVE, PAGE_READWRITE);
	xr_arena_init(&g_workerArena, st >= 0 ? worker : NULL, g_workerMap, WORKER_CHUNK_COUNT);

	inited = 1;
}

static int commit_worker_arena()
{
	int ok;
	XR_ARENA_LOCK();
	if (!g_workerCommitted && g_workerArena.base) {
		if (VirtualAlloc(g_workerArena.base, (size_t)XR_CHUNK_SIZE * WORKER_CHUNK_COUNT,
		                 MEM_COMMIT, PAGE_READWRITE))
			g_workerCommitted = 1;
	}
	ok = g_workerCommitted;
	XR_ARENA_UNLOCK();
	return ok;
}

void* XR_MMAP(size_t size)
{
	void* ptr;
	if (t_workerThread) {
		/* Never from the main arena, even when the worker arena is full:
		** the worker's state then gets "not enough memory", which it survives */
		if (!commit_worker_arena())
			return MFAIL;
		ptr = xr_arena_take(&g_workerArena, size);
	} else {
		ptr = xr_arena_take(&g_mainArena, size);
	}
	return ptr ? ptr : MFAIL;
}

// Судя по комментарию к CALL_MUNMAP, луаджит может объединять выделенные ему чанки
// и освобождать их как один. Надеюсь он не слепит вместе чанки из разных пулов
void XR_DESTROY(void* ptr, size_t size)
{
	xr_arena_give(&g_mainArena, &g_workerArena, ptr, size);
}

void XR_WORKER_THREAD(int on)
{
	t_workerThread = on;
}

int XR_WORKER_ARENA_KB(int* used_kb)
{
	if (!g_workerArena.base)
		return 0;
	if (used_kb)
		*used_kb = xr_arena_used(&g_workerArena) * (XR_CHUNK_SIZE / 1024);
	return WORKER_CHUNK_COUNT * (XR_CHUNK_SIZE / 1024);
}

void XR_EARLY_INIT()
{
	ntavm = (PNTAVM)GetProcAddress(GetModuleHandleA("ntdll.dll"),
	                               "NtAllocateVirtualMemory");
	XR_INIT();
}
