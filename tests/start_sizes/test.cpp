// quadtree.h and path_stamps.h as they are in the engine.
// Tree of the cover points: with the small start sizes and with those of before the same answers in the same order, also while
// it grows and points are taken out and put in. Stamps: zero at first and after clear(), pages only where they are touched.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#define MEM_RESERVE 0
#define MEM_COMMIT 0
#define MEM_RELEASE 0
#define PAGE_READWRITE 0
#define ZeroMemory(p, n) memset(p, 0, n)
static size_t mapped;
static void* VirtualAlloc(void*, size_t n, int, int) { mapped = n; void* p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); return p == MAP_FAILED ? 0 : p; }
static void VirtualFree(void* p, size_t, int) { munmap(p, mapped); }
#endif

typedef uint8_t u8; typedef uint32_t u32;
#define IC inline
#define VERIFY(x) check(!!(x), #x)
#define NODEFAULT check(false, "a point is not in the tree")
#define START_PROFILE(...) {
#define STOP_PROFILE }
#define _abs(x) std::fabs(x)
static void check(bool ok, const char* what) { if (!ok) { printf("wrong: %s\n", what); exit(1); } }
template <typename T> T _max(T a, T b) { return a < b ? b : a; }
template <typename T> T _sqr(T a) { return a * a; }
static bool fis_zero(float v) { return std::fabs(v) < 1e-7f; }
static int iFloor(float v) { return int(std::floor(v)); }
static size_t blocks;
// memory of the heap is not zero: rubbish shows whoever relies on it
template <typename T> T* xr_alloc(u32 n) { ++blocks; void* p = malloc(n * sizeof(T)); memset(p, 0xcd, n * sizeof(T)); return (T*)p; }
template <typename T> void xr_free(T*& p) { free(p); p = nullptr; }
template <typename T> using xr_vector = std::vector<T>;
template <typename T, typename... A> T* xr_new(A... a) { return new T(a...); }
template <typename T> void xr_delete(T*& p) { delete p; p = nullptr; }
struct Fvector
{
	float x, y, z;
	Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	Fvector& add(const Fvector& a, const Fvector& b) { return set(a.x + b.x, a.y + b.y, a.z + b.z); }
	Fvector& mul(float k) { return set(x * k, y * k, z * k); }
	bool similar(const Fvector& a) const { return std::fabs(x - a.x) < 1e-5f && std::fabs(y - a.y) < 1e-5f && std::fabs(z - a.z) < 1e-5f; }
	float distance_to_xz_sqr(const Fvector& a) const { return _sqr(x - a.x) + _sqr(z - a.z); }
};
struct Fbox { Fvector min, max; };

#include "path_stamps.h"
#include "quadtree.h"
#include "sizes.h" // TREE_NODES and TREE_ITEMS out of cover_manager.cpp

struct Point { Fvector at; const Fvector& position() const { return at; } };
typedef CQuadTree<Point> Tree;

static size_t working_set()
{
#ifdef _WIN32
	PROCESS_MEMORY_COUNTERS c;
	GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof(c));
	return c.WorkingSetSize;
#else
	long all = 0, here = 0;
	FILE* f = fopen("/proc/self/statm", "r");
	if (fscanf(f, "%ld %ld", &all, &here) != 2) here = 0;
	fclose(f);
	return size_t(here) * sysconf(_SC_PAGESIZE);
#endif
}

static void trees(u32 count, float size)
{
	std::mt19937 random(count);
	std::uniform_real_distribution<float> place(0.f, size);
	const auto position = [&] { Fvector v; const float x = std::floor(place(random) / .7f) * .7f, z = std::floor(place(random) / .7f) * .7f; return v.set(x, 0, z); };
	std::vector<Point> points(count);
	for (Point& p : points) p.at = position();
	const Fbox box = {{0, 0, 0}, {size, 10, size}};
	Tree before(box, .35f, 8 * 65536, 4 * 65536), now(box, .35f, TREE_NODES, TREE_ITEMS);
	for (int round = 0; round < 2; ++round)
	{
		std::vector<Point*> in, out;
		for (Point& p : points) { before.insert(&p); now.insert(&p); in.push_back(&p); }
		xr_vector<Point*> a, b;
		for (int i = 0; i < 20000; ++i)
		{
			if (i % 3 == 0 && !in.empty())
			{
				const size_t k = random() % in.size();
				check(before.remove(in[k]) == in[k] && now.remove(in[k]) == in[k], "remove");
				out.push_back(in[k]); in[k] = in.back(); in.pop_back();
			}
			if (i % 5 == 0 && !out.empty())
			{
				before.insert(out.back()); now.insert(out.back());
				in.push_back(out.back()); out.pop_back();
			}
			const Fvector from = position();
			const float radius = float(random() % 30);
			before.nearest(from, radius, a); now.nearest(from, radius, b);
			check(a == b, "nearest: other points or another order");
			check(before.find(from) == now.find(from), "find");
		}
		before.all(a); now.all(b);
		check(a == b && a.size() == in.size() && now.size() == in.size(), "all: other points or another order");
		if (!round) { before.clear(); now.clear(); }
	}
	printf("%u points: the same; %.1f MB before, %.1f MB now\n", count, before.memory() / 1048576., now.memory() / 1048576.);
}

static void stamps()
{
	for (const u32 count : {u32(1000), u32(CPathStamps::pages_from_count) - 1, u32(CPathStamps::pages_from_count), 50400000u})
	{
		const size_t at_first = working_set();
		blocks = 0;
		CPathStamps marks;
		marks.create(count);
		check(blocks == (count < u32(CPathStamps::pages_from_count)), "from the wrong place");
		const size_t made = working_set();
		std::mt19937 random(count);
		std::vector<u32> asked;
		const u32 from = count / 3, near_nodes = std::min(count / 3, 200000u); // a search stays in one part of the level
		for (int i = 0; i < 100000; ++i) asked.push_back(from + random() % near_nodes);
		for (const u32 i : asked) { check(marks[i] == 0 || marks[i] == 7, "not zero at first"); marks[i] = 7; }
		const size_t used = working_set();
		check(marks[0] == 0 && marks[count - 1] == 0, "not zero at the ends");
		printf("%u nodes: %.1f MB in all, %.1f MB real when made, %.1f MB after a search\n", count, count * 4 / 1048576.,
			(double(made) - double(at_first)) / 1048576., (double(used) - double(at_first)) / 1048576.);
		if (count >= 50000000)
			check(used - at_first < size_t(20) << 20, "all pages are real");
		marks.clear();
		for (const u32 i : asked) check(marks[i] == 0, "not zero after clear");
		marks.create(count); // again, as nothing was
		check(marks[from] == 0, "not zero when made again");
	}
}

int main()
{
	trees(50, 100.f);
	trees(28343, 600.f);
	trees(32768, 600.f);
	trees(300000, 2000.f);
	stamps();
}
