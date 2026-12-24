#ifndef _XR_ARENA_H
#define _XR_ARENA_H

/* The chunk map behind XR_MMAP / XR_DESTROY, without anything from Windows in it,
** so that tests/xr_arena can build it with gcc.
**
** There are two arenas: the game's script state takes from the main one, script
** worker threads (lua_workers) take from a small second one, so that workers can
** never use up the memory mods need. Several threads are inside Lua at once when
** workers run, hence the lock. LuaJIT asks once per 128K of growth, so the lock
** is almost never contended.
**
** The includer defines XR_ARENA_LOCK() and XR_ARENA_UNLOCK() before the include.
*/

#include <stddef.h>

#define XR_CHUNK_SIZE (64 * 1024)
#define XR_CHUNKS_FROM_SIZE(x) (((x) + XR_CHUNK_SIZE - 1) / XR_CHUNK_SIZE)

typedef struct xr_arena {
	char* base;       /* first byte of the block, NULL = this arena does not exist */
	char* map;        /* count + 1 chars: 'x' free, 'a' taken, 0 at the end */
	int count;        /* chunks in the block */
	char* first_free; /* no free chunk lies before this one; NULL = none free */
} xr_arena;

static void xr_arena_init(xr_arena* a, void* base, char* map, int count)
{
	int i;
	for (i = 0; i < count; i++)
		map[i] = 'x';
	map[count] = 0;
	a->base = (char*)base;
	a->map = map;
	a->count = count;
	a->first_free = map;
}

/* Finds "size" free chunks in a row, starting at the first free one.
** Returns their place in the map or NULL. */
static char* xr_arena_find_free(xr_arena* a, int size)
{
	char* p = a->first_free;
	int count = 0;
	if (!p) return NULL;

	while (*p != '\0') {
		if (*p == 'x')
			count++;
		else
			count = 0;
		p++;
		if (count >= size)
			return p - count;
	}
	return NULL;
}

/* Not locked: the callers below lock */
static void* xr_arena_take_unlocked(xr_arena* a, size_t size)
{
	int chunks = (int)XR_CHUNKS_FROM_SIZE(size);
	char* s;
	int i;
	if (!a->base || chunks <= 0 || chunks > a->count)
		return NULL;
	s = xr_arena_find_free(a, chunks);
	if (!s)
		return NULL;
	for (i = 0; i < chunks; i++)
		s[i] = 'a';
	if (s == a->first_free)
		a->first_free = xr_arena_find_free(a, 1);
	return a->base + (size_t)XR_CHUNK_SIZE * (size_t)(s - a->map);
}

/* Frees the part of [ptr, ptr + size) that lies in this arena. LuaJIT may free
** several neighbouring blocks as one, and two arenas may be neighbours. */
static void xr_arena_give_unlocked(xr_arena* a, void* ptr, size_t size)
{
	char* from = (char*)ptr;
	char* to = from + (size_t)XR_CHUNKS_FROM_SIZE(size) * XR_CHUNK_SIZE;
	char* end;
	char* s;
	char* e;
	if (!a->base)
		return;
	end = a->base + (size_t)a->count * XR_CHUNK_SIZE;
	if (from < a->base) from = a->base;
	if (to > end) to = end;
	if (from >= to)
		return;
	s = a->map + (from - a->base) / XR_CHUNK_SIZE;
	e = a->map + (to - a->base) / XR_CHUNK_SIZE;
	if (s < a->first_free || !a->first_free)
		a->first_free = s;
	for (; s < e; s++)
		*s = 'x';
}

static void* xr_arena_take(xr_arena* a, size_t size)
{
	void* ptr;
	XR_ARENA_LOCK();
	ptr = xr_arena_take_unlocked(a, size);
	XR_ARENA_UNLOCK();
	return ptr;
}

/* The owner is found by address, not by thread: a worker's state may be closed
** by a thread other than the one that filled it. */
static void xr_arena_give(xr_arena* first, xr_arena* second, void* ptr, size_t size)
{
	XR_ARENA_LOCK();
	xr_arena_give_unlocked(first, ptr, size);
	xr_arena_give_unlocked(second, ptr, size);
	XR_ARENA_UNLOCK();
}

/* Chunks taken at the moment */
static int xr_arena_used(xr_arena* a)
{
	int used = 0, i;
	XR_ARENA_LOCK();
	if (a->base)
		for (i = 0; i < a->count; i++)
			used += (a->map[i] == 'a');
	XR_ARENA_UNLOCK();
	return used;
}

#endif
