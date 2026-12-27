// The check of the slide windows before and now: the same answer for every mesh, and the cost of both.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

typedef unsigned int u32;
typedef unsigned short u16;
#define xr_vector std::vector
template <class T> T _max(T a, T b) { return a > b ? a : b; }
#include "window.inc"

// Stands for ref_smem<u16>. The numbers lie at the very end of their memory, so that a read beyond them is seen
struct Indices
{
	std::vector<u16> v;
	u32 size() const { return u32(v.size()); }
	u16& operator[](size_t i) { return v[i]; }
};
struct Old
{
	Indices m_Indices;
	bool _Once_first(u32 index_first, u32 index_count, u32 vertices);
};
struct New
{
	Indices m_Indices;
	bool _Once_first(const FSlideWindow* windows, u32 count);
};
#include "old.inc"
#include "new.inc"

// As CSkeletonX_PM::Load asked before, and asks now
static bool before(Old& o, const std::vector<FSlideWindow>& w)
{
	bool prefix = w.size() > 1;
	for (u32 i = 0; prefix && i < w.size(); ++i)
		prefix = o._Once_first(w[i].offset, u32(w[i].num_tris) * 3, w[i].num_verts);
	return prefix;
}
static bool now(New& n, const std::vector<FSlideWindow>& w) { return w.size() > 1 && n._Once_first(w.data(), u32(w.size())); }

static u32 meshes = 0, yes = 0;
static void same(const std::vector<u16>& indices, const std::vector<FSlideWindow>& w, const char* what)
{
	Old o; New n;
	o.m_Indices.v = indices; n.m_Indices.v = indices;
	o.m_Indices.v.shrink_to_fit(); n.m_Indices.v.shrink_to_fit();
	const bool a = before(o, w), b = now(n, w);
	if (a != b)
	{
		printf("FAILED %s: before %d, now %d, %u indices, %u windows\n", what, a, b, u32(indices.size()), u32(w.size()));
		exit(1);
	}
	++meshes; yes += a;
}

static std::mt19937 rnd(12345);
static u32 below(u32 n) { return n ? rnd() % n : 0; }

// A progressive mesh as the game has them: a later triangle may use a later vertex, every window is the end part
// of the triangles with the vertices they need
static void real(std::vector<u16>& indices, std::vector<FSlideWindow>& w, u32 tris, u32 windows)
{
	indices.resize(tris * 3);
	std::vector<u16> need(tris);
	for (u32 t = 0; t < tris; ++t)
	{
		const u32 top = 3 + u32((unsigned long long)(tris - 1 - t) * 60000 / tris);
		u16 m = 0;
		for (u32 k = 0; k < 3; ++k) { indices[t * 3 + k] = u16(below(top)); m = std::max(m, indices[t * 3 + k]); }
		need[t] = m;
	}
	for (u32 t = tris - 1; t-- > 0;) need[t] = std::max(need[t], need[t + 1]);
	w.clear();
	for (u32 i = 0; i < windows; ++i)
	{
		const u32 first = u32((unsigned long long)i * (tris - 1) / windows);
		const u32 count = std::min(tris - first, 65535u);
		u16 m = 0;
		for (u32 k = first * 3; k < (first + count) * 3; ++k) m = std::max(m, indices[k]);
		w.push_back({ first * 3, u16(count), u16(m + 1) });
	}
}

int main(int argc, char** argv)
{
	std::vector<u16> indices; std::vector<FSlideWindow> w;
	if (argc > 1 && !strcmp(argv[1], "time"))
	{
		// 168000 indices, 1600 windows
		indices.assign(168000, 0);
		for (u32 i = 0; i < indices.size(); ++i) indices[i] = u16(below(1 + (indices.size() - i) / 6));
		for (u32 i = 0; i < 1600; ++i)
		{
			const u32 first = i * 100, count = (168000 - first) / 3;
			u16 m = 0;
			for (u32 k = first; k < first + count * 3; ++k) m = std::max(m, indices[k]);
			w.push_back({ first, u16(count), u16(m + 1) });
		}
		Old o; New n; o.m_Indices.v = indices; n.m_Indices.v = indices;
		typedef std::chrono::steady_clock clock;
		u32 a = 0, b = 0;
		clock::time_point t0 = clock::now();
		for (u32 i = 0; i < 20; ++i) a += before(o, w);
		clock::time_point t1 = clock::now();
		for (u32 i = 0; i < 2000; ++i) b += now(n, w);
		clock::time_point t2 = clock::now();
		printf("168000 indices, 1600 windows, answers %u/20 and %u/2000: before %.3f ms, now %.4f ms a mesh\n", a, b,
			std::chrono::duration<double, std::milli>(t1 - t0).count() / 20, std::chrono::duration<double, std::milli>(t2 - t1).count() / 2000);
		return a == 20 && b == 2000 ? 0 : 1;
	}
	// Edge cases
	same({}, {}, "nothing");
	same({}, { { 0, 0, 0 }, { 0, 0, 0 } }, "no indices");
	same({ 0, 1, 2 }, { { 0, 1, 3 } }, "one window");
	same({ 0, 1, 2 }, { { 0, 1, 3 }, { 0, 0, 0 } }, "empty window");
	same({ 0, 1, 2 }, { { 0, 1, 3 }, { 3, 0, 0 } }, "empty window at the end");
	same({ 0, 1, 2 }, { { 0, 1, 3 }, { 4, 0, 0 } }, "empty window beyond the end");
	same({ 0, 1, 2 }, { { 0, 1, 3 }, { 1, 1, 3 } }, "one index beyond the count");
	same({ 0, 1, 2 }, { { 0, 1, 3 }, { 0, 2, 3 } }, "three indices beyond the count");
	same({ 0, 1, 2 }, { { 0, 1, 3 }, { 0xfffffffe, 1, 3 } }, "offset near the largest number");
	same({ 0, 1, 2 }, { { 0, 1, 3 }, { 0, 1, 2 } }, "one vertex too few");
	same({ 0, 1, 65535 }, { { 0, 1, 65535 }, { 0, 1, 65535 } }, "largest index");
	for (u32 size = 60; size <= 200; ++size) // around the block borders, the bad index at every place
		for (u32 bad = 0; bad < size; bad += 1 + (size > 70 && size < 120 ? 6 : 0))
		{
			indices.assign(size, 5); indices[bad] = 9;
			for (u32 first = 0; first + 3 <= size; first += 1 + below(3))
				same(indices, { { 0, 0, 0 }, { first, u16((size - first) / 3), 9 } }, "block border"),
				same(indices, { { 0, 0, 0 }, { first, u16(1 + below((size - first) / 3)), 9 } }, "block border, short");
		}
	// Random meshes
	for (u32 round = 0; round < 4000; ++round)
	{
		const u32 size = below(4) ? below(3000) : below(40000), top = 1 + below(below(2) ? 50 : 65535);
		indices.resize(size);
		for (u16& i : indices) i = u16(below(top));
		w.clear();
		const u32 windows = below(12);
		const bool honest = below(3) != 0; // windows that hold: the answer must also be yes often
		for (u32 i = 0; i < windows; ++i)
		{
			u32 first = below(size + 1), count = below((size - first) / 3 + 1);
			if (!below(40)) first += below(4);
			if (!below(40)) count += below(3);
			count = std::min(count, 65535u);
			u32 m = below(top + 2);
			if (honest && first <= size && count * 3 <= size - first)
			{
				m = 0;
				for (u32 k = first; k < first + count * 3; ++k) m = std::max(m, u32(indices[k]) + 1);
				if (!below(30) && m) --m;
			}
			w.push_back({ first, u16(count), u16(std::min(m, 65535u)) });
		}
		same(indices, w, "random");
	}
	for (u32 round = 0; round < 60; ++round)
	{
		real(indices, w, 200 + below(30000), 2 + below(300));
		same(indices, w, "progressive");
		if (indices.size()) { indices[below(u32(indices.size()))] = 65535; same(indices, w, "progressive, one bad index"); }
	}
	printf("slide windows: %u meshes, the same answer before and now (%u times yes)\n", meshes, yes);
	return 0;
}
