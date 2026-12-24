/* Checks the script memory chunk map (src/3rd party/luajit-2/src/xr_arena.h):
** same answers as the code it replaces, no block handed out twice when eight
** threads take and give at once, frees that span two neighbouring arenas. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define XR_ARENA_LOCK() pthread_mutex_lock(&g_lock)
#define XR_ARENA_UNLOCK() pthread_mutex_unlock(&g_lock)
#include "xr_arena.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* ---- the map as it was before the change, for comparison ---- */
#define OLD_COUNT 256
static char* old_heap;
static char old_map[OLD_COUNT + 1];
static char* old_first;

static char* old_find_free(int size)
{
	char* p = old_first;
	if (!p) return NULL;
	int count = 0;
	while (*p != '\0') {
		if (*p == 'x') count++; else count = 0;
		p++;
		if (count >= size) return p - count;
	}
	return NULL;
}

static void* old_mmap(size_t size)
{
	int chunks = XR_CHUNKS_FROM_SIZE(size);
	char* s = old_find_free(chunks);
	void* ptr = NULL;
	if (s != NULL) {
		ptr = old_heap + XR_CHUNK_SIZE * (s - old_map);
		for (int i = 0; i < chunks; i++) s[i] = 'a';
		if (s == old_first) old_first = old_find_free(1);
	}
	return ptr;
}

static void old_destroy(void* ptr, size_t size)
{
	char* s = old_map + ((char*)ptr - old_heap) / XR_CHUNK_SIZE;
	int count = XR_CHUNKS_FROM_SIZE(size);
	for (int i = 0; i < count; i++) s[i] = 'x';
	if (s < old_first || !old_first) old_first = s;
}

static unsigned rnd_state = 2026;
static unsigned rnd(void) { rnd_state = rnd_state * 1664525u + 1013904223u; return rnd_state >> 8; }

static void same_as_before(void)
{
	static char map[OLD_COUNT + 1];
	static char fake_heap[16]; /* addresses only, never written */
	xr_arena a, none;
	struct { void* p; void* q; size_t size; } held[64];
	int count = 0;

	old_heap = fake_heap;
	for (int i = 0; i < OLD_COUNT; i++) old_map[i] = 'x';
	old_map[OLD_COUNT] = 0;
	old_first = old_map;
	xr_arena_init(&a, fake_heap, map, OLD_COUNT);
	memset(&none, 0, sizeof(none));

	for (int step = 0; step < 200000; step++) {
		if (count < 64 && (rnd() % 3 || !count)) {
			size_t size = (size_t)(1 + rnd() % 12) * XR_CHUNK_SIZE - rnd() % 1000;
			void* p = old_mmap(size);
			void* q = xr_arena_take(&a, size);
			CHECK((p == NULL) == (q == NULL));
			CHECK(!p || ((char*)p - old_heap) == ((char*)q - fake_heap));
			if (p) { held[count].p = p; held[count].q = q; held[count].size = size; count++; }
		} else {
			int i = rnd() % count;
			old_destroy(held[i].p, held[i].size);
			xr_arena_give(&a, &none, held[i].q, held[i].size);
			held[i] = held[--count];
		}
		CHECK(!memcmp(old_map, map, OLD_COUNT + 1));
		CHECK((old_first == NULL) == (a.first_free == NULL));
		CHECK(!old_first || (old_first - old_map) == (a.first_free - map));
	}
}

/* ---- two arenas, eight threads ---- */
#define MAIN_COUNT 512
#define WORKER_COUNT 64
static xr_arena g_main, g_worker;
static char g_main_map[MAIN_COUNT + 1], g_worker_map[WORKER_COUNT + 1];

static void* thread_body(void* arg)
{
	const int index = (int)(size_t)arg;
	xr_arena* mine = (index & 1) ? &g_worker : &g_main;
	unsigned state = 77u * (unsigned)(index + 1);
	struct { unsigned char* p; size_t size; unsigned char mark; } held[8];
	int count = 0;
	size_t failed = 0;

	for (int step = 0; step < 20000; step++) {
		state = state * 1664525u + 1013904223u;
		if (count < 8 && ((state >> 9) % 3 || !count)) {
			size_t size = (size_t)(1 + (state >> 12) % 4) * XR_CHUNK_SIZE;
			unsigned char* p = (unsigned char*)xr_arena_take(mine, size);
			if (!p) { failed++; continue; }
			CHECK((char*)p >= mine->base && (char*)p + size <= mine->base + (size_t)mine->count * XR_CHUNK_SIZE);
			held[count].p = p; held[count].size = size; held[count].mark = (unsigned char)(index * 16 + count);
			/* If another thread got the same chunk, one of the two marks is lost */
			p[0] = held[count].mark; p[size - 1] = held[count].mark;
			count++;
		} else if (count) {
			int i = (int)((state >> 12) % (unsigned)count);
			CHECK(held[i].p[0] == held[i].mark && held[i].p[held[i].size - 1] == held[i].mark);
			xr_arena_give(&g_main, &g_worker, held[i].p, held[i].size);
			held[i] = held[--count];
		}
	}
	while (count) {
		--count;
		CHECK(held[count].p[0] == held[count].mark);
		xr_arena_give(&g_main, &g_worker, held[count].p, held[count].size);
	}
	return (void*)failed;
}

static void many_threads(void)
{
	/* One block, the worker arena directly behind the main one */
	char* block = (char*)malloc((size_t)(MAIN_COUNT + WORKER_COUNT) * XR_CHUNK_SIZE);
	pthread_t threads[8];
	CHECK(block);
	xr_arena_init(&g_main, block, g_main_map, MAIN_COUNT);
	xr_arena_init(&g_worker, block + (size_t)MAIN_COUNT * XR_CHUNK_SIZE, g_worker_map, WORKER_COUNT);

	for (size_t i = 0; i < 8; i++)
		CHECK(!pthread_create(&threads[i], NULL, thread_body, (void*)i));
	for (int i = 0; i < 8; i++)
		pthread_join(threads[i], NULL);
	CHECK(xr_arena_used(&g_main) == 0);
	CHECK(xr_arena_used(&g_worker) == 0);
	CHECK(g_main.first_free == g_main_map || g_main_map[0] == 'x');

	/* A full worker arena gives nothing and does not touch the main one */
	void* all = xr_arena_take(&g_worker, (size_t)WORKER_COUNT * XR_CHUNK_SIZE);
	CHECK(all == g_worker.base);
	CHECK(xr_arena_take(&g_worker, 1) == NULL);
	CHECK(xr_arena_used(&g_main) == 0);

	/* One free that covers the end of the main arena and all of the worker arena */
	void* tail = xr_arena_take(&g_main, (size_t)MAIN_COUNT * XR_CHUNK_SIZE);
	CHECK(tail == g_main.base);
	xr_arena_give(&g_main, &g_worker, block + (size_t)(MAIN_COUNT - 2) * XR_CHUNK_SIZE, (size_t)(WORKER_COUNT + 2) * XR_CHUNK_SIZE);
	CHECK(xr_arena_used(&g_worker) == 0);
	CHECK(xr_arena_used(&g_main) == MAIN_COUNT - 2);
	CHECK(xr_arena_take(&g_main, 2 * XR_CHUNK_SIZE) == block + (size_t)(MAIN_COUNT - 2) * XR_CHUNK_SIZE);
	CHECK(xr_arena_take(&g_worker, XR_CHUNK_SIZE) == g_worker.base);

	/* Too large, zero, and an arena that could not be reserved */
	CHECK(xr_arena_take(&g_worker, (size_t)(WORKER_COUNT + 1) * XR_CHUNK_SIZE) == NULL);
	xr_arena none;
	static char none_map[2];
	xr_arena_init(&none, NULL, none_map, 1);
	CHECK(xr_arena_take(&none, 1) == NULL);
	CHECK(xr_arena_used(&none) == 0);
	free(block);
}

int main(void)
{
	same_as_before();
	many_threads();
	printf("xr_arena: ok\n");
	return 0;
}
