// The decoded sound cache (src/xrSound/SoundRender_Cache.cpp) against the one before snd_cache_on_demand: the same
// hits and misses in the same order for the same number of lines, the data stays what was put in, and memory is only
// taken for lines that were used. old_cache.inc: the old files in a namespace, made by run.sh
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "virtual_memory.h"
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int BOOL;
#define TRUE 1
#define FALSE 0
#define VERIFY(x) assert(x)
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define R_ASSERT(x) CHECK(x)
#define R_ASSERT2(x, t) CHECK(x)
#define ZeroMemory(p, n) memset(p, 0, n)
template <class T> T _min(T a, T b) { return a < b ? a : b; }
template <class T> T _max(T a, T b) { return a > b ? a : b; }
template <class T> T* xr_alloc(u32 n) { return (T*)calloc(n ? n : 1, sizeof(T)); }
template <class T> void xr_free(T*& p) { free(p); p = nullptr; }
static struct { void mem_fill32(void* p, u32 v, u32 n) { for (u32 i = 0; i < n; ++i) ((u32*)p)[i] = v; } } Memory;
static void Msg(const char*, ...) {}

static size_t committed, commit_limit = ~size_t(0);
static void* counted_alloc(void* at, size_t bytes, unsigned long what, unsigned long how)
{
	if (what == MEM_COMMIT) { if (committed + bytes > commit_limit) return nullptr; committed += bytes; }
	return VirtualAlloc(at, bytes, what, how);
}
#define VirtualAlloc counted_alloc
#include "soundrender_cache.cpp"
#undef VirtualAlloc
static const u32 CAT_FREE_NOW = CAT_FREE;
#undef CAT_FREE
#undef SoundRender_CacheH
namespace old
{
#include "old_cache.inc"
}

static const u32 line_size = 13820; // as in the game
typedef std::mt19937 rng;

// The same requests to both
static void compare(CSoundRender_Cache& now, old::CSoundRender_Cache& before, u32 sounds, u32 requests, rng& r)
{
	std::vector<cache_cat> a(sounds); std::vector<old::cache_cat> b(sounds); std::vector<u32> bytes(sounds);
	for (u32 i = 0; i < sounds; ++i) { bytes[i] = 1 + r() % (r() % 10 ? 40 * line_size : 400 * line_size); now.cat_create(a[i], bytes[i]); before.cat_create(b[i], bytes[i]); CHECK(a[i].size == b[i].size); }
	u32 hits = 0, misses = 0;
	for (u32 n = 0; n < requests;)
	{
		const u32 s = r() % 4 ? r() % (1 + sounds / 8) : r() % sounds; u32 page = r() % a[s].size;
		for (u32 k = 0; k < 30 && n < requests; ++k, ++n, ++page) // a sound plays on from there, looped
		{
			CHECK(now.is_cached(a[s], page) == before.is_cached(b[s], page));
			const BOOL fill = now.request(a[s], page);
			CHECK(fill == before.request(b[s], page));
			u32* data = (u32*)now.get_dataptr(a[s], page); const u32 mark = s * 1000003 + page % a[s].size;
			if (fill) { ++misses; data[0] = data[line_size / 4 - 1] = mark; } else ++hits;
			CHECK(data[0] == mark && data[line_size / 4 - 1] == mark);
		}
	}
	CHECK(hits && misses && now._stat_hit == hits && now._stat_miss == misses && now.all_misses() == misses);
	now.stats_clear(); CHECK(!now._stat_miss && now.all_misses() == misses && now.all_hits() == hits);
	CHECK(now.lines_used() == _min(misses, now.lines_total()));
	printf("%u sounds, %u of %u lines used: %u hits, %u misses, as before\n", sounds, now.lines_used(), now.lines_total(), hits, misses);
	now.destroy(); before.destroy();
	for (u32 i = 0; i < sounds; ++i) { for (u32 p = 0; p < a[i].size; ++p) CHECK(a[i].table[p] == CAT_FREE_NOW); now.cat_destroy(a[i]); before.cat_destroy(b[i]); }
}

int main()
{
	rng r(4);
	CSoundRender_Cache now; old::CSoundRender_Cache before;
	for (u32 round = 0; round < 6; ++round)
	{
		const u32 mb = round < 4 ? 8 : 32;
		// switch 0: as before. Switch 1 with twice the setting has the same lines
		committed = 0;
		now.initialize((round & 1 ? 2 * mb : mb) * 1024, line_size, round & 1); before.initialize(mb * 1024, line_size);
		CHECK(round & 1 ? committed == 0 : committed == size_t(now.lines_total()) * line_size);
		compare(now, before, round < 2 ? 20 : 400, 60000, r);
	}
	// memory grows with the lines
	committed = 0; now.initialize(256 * 1024, line_size, true);
	CHECK(now.lines_total() == 256u * 1024 * 1024 / line_size + 1);
	cache_cat cat; now.cat_create(cat, 0x7f000000);
	for (u32 i = 0; i < 1000; ++i) CHECK(now.request(cat, i));
	CHECK(committed >= 1000 * line_size && committed < 1000 * line_size + 1024 * 1024);
	printf("256 MB, 1000 lines used: %.1f MB taken\n", committed / 1048576.);
	now.destroy();
	// 1 GB: more lines than 16 bits can number, every one its own memory
	now.initialize(1024 * 1024, line_size, true); CHECK(now.lines_total() > 0xffff);
	for (u32 i = 0; i < now.lines_total(); ++i) { CHECK(now.request(cat, i)); *(u32*)now.get_dataptr(cat, i) = i; }
	for (u32 i = 0; i < now.lines_total(); ++i) { CHECK(!now.request(cat, i)); CHECK(*(u32*)now.get_dataptr(cat, i) == i); }
	CHECK(now.request(cat, now.lines_total()) && !now.is_cached(cat, 0) && now.is_cached(cat, 1));
	printf("1024 MB: %u lines\n", now.lines_total());
	now.destroy();
	// no more memory: goes on with what there is
	committed = 0; commit_limit = 5 << 20; now.initialize(64 * 1024, line_size, true);
	for (u32 i = 0; i < 3000; ++i) { CHECK(now.request(cat, i)); *(u32*)now.get_dataptr(cat, i) = i; CHECK(!now.request(cat, i)); }
	CHECK(now.lines_used() == (5u << 20) / line_size && now.lines_total() == now.lines_used());
	now.destroy(); now.cat_destroy(cat);
	printf("sound_cache: passed\n");
}
