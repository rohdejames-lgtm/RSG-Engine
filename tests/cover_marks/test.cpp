#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>
typedef uint8_t u8; typedef uint32_t u32; typedef const char* LPCSTR;
#define IC inline
#define VERIFY(x)
#define PROF_EVENT(x)
#define PROF_CAT(x)
static void Msg(const char*, ...) {}
template <typename T> T _min(T a, T b) { return a < b ? a : b; }
struct CTimer { void Start() {} float GetElapsed_ms_f() const { return 0; } };
template <typename T> struct xr_vector : std::vector<T> { using std::vector<T>::vector; void clear_and_free() { this->clear(); this->shrink_to_fit(); } };
template <typename T, typename... A> T* xr_new(A... a) { return new T(a...); }
template <typename T> void xr_delete(T*& p) { delete p; p = nullptr; }
static u32 threads = 1;
template <typename F> void xr_parallel_for(u32 begin, u32 end, F f)
{
	// neighbouring nodes go to different threads, the hardest case for marks that share a word
	std::vector<std::thread> t;
	for (u32 k = 0; k < threads; ++k) t.emplace_back([&, k] { for (u32 i = begin + k; i < end; i += threads) f(i); });
	for (auto& x : t) x.join();
}
struct CLevelGraph
{
	struct CVertex { u32 links[4]; u8 high[4], low[4]; u32 link(int i) const { return links[i]; } u8 high_cover(int i) const { return high[i]; } u8 low_cover(int i) const { return low[i]; } };
	struct CHeader { u32 n; u32 vertex_count() const { return n; } int box() const { return 0; } float cell_size() const { return 1; } } head;
	std::vector<CVertex> nodes;
	const CHeader& header() const { return head; }
	CVertex* vertex(u32 i) const { return const_cast<CVertex*>(&nodes[i]); }
	bool valid_vertex_id(u32 i) const { return i < head.n; }
	u32 vertex_position(CVertex* v) const { return u32(v - &nodes[0]); }
} graph;
struct { CLevelGraph& level_graph() { return graph; } } space;
auto& ai() { return space; }
struct CCoverPoint { u32 at, id; CCoverPoint(u32 a, u32 i) : at(a), id(i) {} };
struct CPointQuadTree { std::vector<u32> ids; size_t memory() const { return 0; } CPointQuadTree(int, float, int, int) {} void insert(CCoverPoint* p) { ids.push_back(p->id); delete p; } size_t size() const { return ids.size(); } };
namespace smart_cover { struct storage {}; }
struct CCoverManager
{
	typedef xr_vector<CCoverPoint*> PointVector;
	CPointQuadTree* m_covers = nullptr; MARKS m_temp; smart_cover::storage* m_smart_covers_storage = nullptr;
	bool edge_vertex(u32) const; bool cover(CLevelGraph::CVertex*, u32, u32) const; bool critical_point(CLevelGraph::CVertex*, u32, u32, u32) const; bool critical_cover(u32) const;
	void clear() { xr_delete(m_smart_covers_storage); }
	void compute_static_cover();
};
#include "part.h"

int main()
{
	const u32 w = 1000, h = 1000;
	u32 s = 3; const auto rnd = [&] { s = s * 1664525u + 1013904223u; return s >> 9; };
	graph.head.n = w * h;
	graph.nodes.resize(w * h);
	std::vector<bool> wall(w * h);
	for (u32 i = 0; i < w * h; ++i) wall[i] = rnd() % 4 == 0;
	for (u32 i = 0; i < w * h; ++i)
	{
		auto& v = graph.nodes[i];
		const u32 to[4] = {i % w ? i - 1 : ~0u, i + w < w * h ? i + w : ~0u, i % w < w - 1 ? i + 1 : ~0u, i >= w ? i - w : ~0u};
		for (int k = 0; k < 4; ++k) { v.links[k] = to[k] == ~0u || wall[to[k]] ? ~0u : to[k]; v.high[k] = rnd() % 3 ? 0 : rnd() % 32; v.low[k] = rnd() % 3 ? 0 : rnd() % 32; }
	}
	CCoverManager one, many;
	one.compute_static_cover();
	threads = 8;
	int bad = !std::is_sorted(one.m_covers->ids.begin(), one.m_covers->ids.end()); // the order of one loop over all nodes
	for (int i = 0; i < 20; ++i) { many.compute_static_cover(); bad += many.m_covers->ids != one.m_covers->ids; }
	printf("%s: %u cover points, %d of 20 runs differ\n", bad ? "differs" : "same", u32(one.m_covers->ids.size()), bad);
	return bad != 0;
}
