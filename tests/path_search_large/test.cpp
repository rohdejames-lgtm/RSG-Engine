// The real path search of the engine (CGraphEngine, CAStar, bucket list, vertex manager, vertex allocator, level path
// managers) on a level.ai: how long it takes, how many nodes it visits, how many steps it walks in the bucket lists.
//   test small               levels of stock size made here: one line for every group of searches, to be compared
//   test made                large levels made here
//   test level FILE [PAIRS]  a level.ai of version 13
//   test front FILE [STARTS]  is a goal given up that can be reached? Against a flood from the start
//   test closed FILE [GOALS]  time of searches for goals that are closed in
//   test reach FILE [PAIRS]  how many goals are found with which limit of visited nodes
//   test obstacles FILE [PAIRS]  a way round an obstacle with different limits
//   test lengths FILE [PAIRS]  one line for every pair: distance, from, to, cells of the path, ms
#include "shim.h"
u64 g_list_steps = 0;
#include "level_graph.h"
#include "graph_engine.h"
__declspec(thread) CPathContext* g_path_context = nullptr;
namespace rare_costs { bool on = false; void add(kind, u64, u32, LPCSTR) {} }

// A graph with other weights for the plain path manager, as the game graph has it: the same storage serves both
class CGameGraph
{
public:
	typedef u32 const_iterator;
	struct edge { u32 to; float weight; };
	std::vector<edge> edges; u32 count;
	bool is_accessible(u32 id) const { return id < count; }
	void begin(u32, u32& b, u32& e) const { b = 0; e = 4; }
	u32 value(u32 id, u32 i) const { return edges[id * 4 + i].to; }
	float get_edge_weight(u32 a, u32, u32 i) const { return edges[a * 4 + i].weight; }
};

struct random_numbers { u64 s; u32 operator()(u32 n) { s = s * 6364136223846793005ull + 1442695040888963407ull; return u32(((s >> 32) * n) >> 32); } };
static double now() { static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f); return double(CPU::QPC()) * 1000 / f.QuadPart; }

static CLevelGraph graph;
static CGraphEngine* engine;
static u32 N;
static u32 front; // so many nodes lie unsorted in front of the others
static CGameGraph game;

static void make_game_graph()
{
	random_numbers r = {5}; game.count = 3000; game.edges.resize(game.count * 4);
	for (u32 i = 0; i < game.count; ++i) for (u32 k = 0; k < 4; ++k)
		game.edges[i * 4 + k] = {r(20) ? (i + r(80) + game.count - 40) % game.count : u32(-1), 5.f + r(100000) * .001f};
}

struct result { bool found; double ms; u32 visited; u64 steps; xr_vector<u32> path; };
static result search(u32 from, u32 to, u32 limit = 65500)
{
	result r; g_list_steps = 0; const double t = now();
	r.found = engine->search(graph, from, to, &r.path, GraphEngineSpace::CBaseParameters(type_max(float), u32(-1), limit));
	r.ms = now() - t; r.visited = engine->m_algorithm->data_storage().get_visited_node_count(); r.steps = g_list_steps;
	return r;
}
static bool linked(u32 a, u32 b) { for (int i = 0; i < 4; ++i) if (graph.vertex(a)->link(i) == b) return true; return false; }
static bool valid(const result& r, u32 from, u32 to)
{
	if (r.path.empty() || r.path.front() != from || r.path.back() != to) return false;
	for (u32 i = 1; i < r.path.size(); ++i) if (!linked(r.path[i - 1], r.path[i]) || !graph.is_accessible(r.path[i])) return false;
	return true;
}
static void hash(u64& h, u64 v) { h = (h ^ v) * 1099511628211ull; }
static void cell(u32 id, int& x, int& z) { graph.unpack_xz(graph.vertex(id), x, z); }
// the first sorted node of a cell, or -1
static u32 node_at(int x, int z)
{
	if (x < 0 || z < 0 || z >= int(graph.m_row_length)) return u32(-1);
	const u32 xz = u32(x) * graph.m_row_length + u32(z); u32 a = front, b = N;
	while (a < b) { const u32 m = a + (b - a) / 2; if (graph.vertex(m)->position().xz() < xz) a = m + 1; else b = m; }
	return a < N && graph.vertex(a)->position().xz() == xz ? a : u32(-1);
}
// Closes the ring of cells around a node, as the border of a restrictor does. The search cannot come in or out
static void ring(u32 id, int radius, bool open)
{
	int x, z; cell(id, x, z);
	for (int i = -radius; i <= radius; ++i) for (int k = 0; k < 4; ++k)
	{
		const u32 n = k == 0 ? node_at(x + i, z - radius) : k == 1 ? node_at(x + i, z + radius) : k == 2 ? node_at(x - radius, z + i) : node_at(x + radius, z + i);
		if (n != u32(-1)) graph.m_access_mask[n] = open;
	}
}

// A level in memory. kind 0: square buildings; 1: walls with gaps, dead ends; 2: open ground with 12% single holes; 4: no holes;
// 3: 22% holes and links that lead one way only, a ground of pockets and winding ways.
// island: a square without connection to the rest
static void make_level(int side, int kind, bool island, u32 seed)
{
	random_numbers r = {seed}; std::vector<u8> open(size_t(side) * side, 1); std::vector<int> gap(side);
	for (int i = 0; i < side; ++i) gap[i] = r(side);
	for (int x = 0; x < side; ++x) for (int z = 0; z < side; ++z)
	{
		u8& o = open[size_t(x) * side + z];
		if (kind == 0) o = !(x % 40 < 14 && z % 40 < 17);
		if (kind == 1) o = !((x % 60 == 30 && (z + gap[x]) % 90 > 4) || (z % 90 == 45 && (x + gap[z]) % 120 > 4));
		if (kind == 2) o = r(100) >= 12;
		if (kind == 3) o = r(100) >= 22;
		if (island) { const int a = _max(_abs(x - side / 2), _abs(z - side / 2)); if (a == 100) o = 0; else if (a < 100) o = 1; }
	}
	std::vector<u32> id(open.size(), NodeCompressed13::LINK_MASK); N = 0;
	for (size_t i = 0; i < id.size(); ++i) if (open[i]) id[i] = N++;
	hdrNODES h; memset(&h, 0, sizeof h); h.version = 13; h.count = N; h.size = .7f; h.size_y = 1;
	h.aabb.max.x = h.aabb.max.z = (side - 1) * .7f;
	char* const file = (char*)malloc(sizeof h + size_t(N) * sizeof(NodeCompressed13)); // stays until the end of the program
	memset(file, 0, sizeof h + size_t(N) * sizeof(NodeCompressed13)); memcpy(file, &h, sizeof h);
	NodeCompressed13* n = (NodeCompressed13*)(file + sizeof h);
	for (int x = 0; x < side; ++x) for (int z = 0; z < side; ++z)
	{
		const size_t c = size_t(x) * side + z; if (!open[c]) continue;
		const u32 none = NodeCompressed13::LINK_MASK;
		n->set_link(0, x ? id[c - side] : none); n->set_link(1, z + 1 < side ? id[c + 1] : none);
		n->set_link(2, x + 1 < side ? id[c + side] : none); n->set_link(3, z ? id[c - 1] : none);
		if (kind == 3 && !r(12)) n->set_link(r(4), none);
		n->p.xz(u32(c)); ++n;
	}
	graph.create(file); front = 0;
	if (engine) xr_delete(engine);
	engine = xr_new<CGraphEngine>(N);
}

static void find_front()
{
	front = 0;
	for (u32 i = 1; i < N; ++i) if (graph.vertex(i)->position().xz() < graph.vertex(i - 1)->position().xz()) front = i;
}
// Puts nodes in front of the level in memory as the map tool does (ai_graph.py, alias): copies of nodes from anywhere,
// one neighbour of each links to the copy instead of the node, and filler nodes without links
static void add_front(u32 copies, u32 fillers, u32 seed)
{
	random_numbers r = {seed}; const u32 none = NodeCompressed13::LINK_MASK, add = copies + fillers, old_count = N; N += add;
	hdrNODES h = *(hdrNODES*)graph.m_header; h.count = N;
	char* const file = (char*)malloc(sizeof h + size_t(N) * sizeof(NodeCompressed13)); memcpy(file, &h, sizeof h);
	NodeCompressed13 *n = (NodeCompressed13*)(file + sizeof h), *from = (NodeCompressed13*)graph.m_nodes;
	memset(n, 0, add * sizeof(NodeCompressed13)); memcpy(n + add, from, size_t(old_count) * sizeof(NodeCompressed13));
	for (u32 i = add; i < N; ++i) for (u8 l = 0; l < 4; ++l) if (n[i].link(l) != none) n[i].set_link(l, n[i].link(l) + add);
	for (u32 i = copies; i < add; ++i) { for (u8 l = 0; l < 4; ++l) n[i].set_link(l, none); n[i].p.xz(from[u64(old_count) * (i - copies) / fillers].p.xz()); }
	std::vector<u32> taken;
	for (u32 i = 0; i < copies;)
	{
		// every second one beside the last: copies that link to copies
		u32 o = add + r(old_count); if (i & 1) { const u32 q = n[taken.back()].link(r(4)); if (q != none && q >= add) o = q; }
		if (std::find(taken.begin(), taken.end(), o) != taken.end()) continue;
		static const int order[] = {0, 2, 1, 3}; int d = -1;
		for (int k : order) { const u32 w = n[o].link(k); if (w != none && n[w].link((k + 2) & 3) == o) { d = k; break; } }
		if (d < 0) continue;
		n[n[o].link(d)].set_link((d + 2) & 3, i); taken.push_back(o); n[i++] = n[o];
	}
	free(graph.m_header); graph.create(file); find_front(); xr_delete(engine); engine = xr_new<CGraphEngine>(N);
}

static u64 game_searches(random_numbers& r)
{
	u64 h = 14695981039346656037ull;
	for (int i = 0; i < 40; ++i)
	{
		xr_vector<u32> p; g_list_steps = 0;
		hash(h, engine->search(game, r(game.count), r(game.count), &p, GraphEngineSpace::CBaseParameters(type_max(float), u32(-1), u32(-1))));
		for (u32 k = 0; k < p.size(); ++k) hash(h, p[k]);
		hash(h, engine->m_algorithm->data_storage().get_visited_node_count()); hash(h, g_list_steps);
	}
	return h;
}
static u64 floods(random_numbers& r)
{
	u64 h = 14695981039346656037ull;
	for (int i = 0; i < 40; ++i)
	{
		const u32 a = r(N); xr_vector<u32> p; g_list_steps = 0;
		engine->search(graph, a, a, &p, GraphEngineSpace::CFlooder(i & 1 ? 30.f : 120.f)); // in the order of the visits
		for (u32 k = 0; k < p.size(); ++k) hash(h, p[k]);
		Fvector t = graph.vertex_position(graph.vertex(r(N)));
		engine->search(graph, a, a, &p, GraphEngineSpace::CNearestVertexParameters(t, 40.f));
		hash(h, p.front()); hash(h, g_list_steps);
	}
	return h;
}

static int small_levels()
{
	for (int kind = 0; kind < 3; ++kind)
	{
		make_level(kind == 2 ? 1000 : 1200, kind, kind == 1, 11 + kind);
		random_numbers r = {u64(kind) + 1};
		for (int group = 0; group < 6; ++group)
		{
			// 0: the default limit, 1: goal closed in, 2: the limit of the obstacles, 3: no limit, 4: closed in without limit, 5: near goals
			u64 h = 14695981039346656037ull, steps = 0, visited = 0; u32 found = 0;
			for (int i = 0, n = group == 4 ? 6 : 60; i < n; ++i)
			{
				const u32 a = r(N); u32 b = r(N); if (group == 5) b = _min(N - 1, a + r(4000));
				const bool closed = group == 1 || group == 4; if (closed) ring(b, 4, false);
				const result s = search(a, b, group == 2 ? 4096 : group == 3 || group == 4 ? u32(-1) : 65500);
				if (closed) ring(b, 4, true);
				if (s.found && !valid(s, a, b)) { puts("not a path"); return 1; }
				found += s.found; steps += s.steps; visited += s.visited; hash(h, s.found); hash(h, s.visited); hash(h, s.steps);
				for (u32 k = 0; k < s.path.size(); ++k) hash(h, s.path[k]);
			}
			printf("level %d, %u nodes, group %d: found %u, visited %llu, list steps %llu, %016llx\n", kind, N, group, found, visited, steps, h);
		}
		printf("level %d: floods %016llx, game graph %016llx\n", kind, floods(r), game_searches(r));
	}
	return 0;
}

struct total { std::vector<double> ms, visited, steps, length; u32 found = 0; };
static void line(const char* name, total& t)
{
	if (t.ms.empty()) { printf("%-34s no pair\n", name); return; }
	const size_t n = t.ms.size(); double sm = 0; for (double d : t.length) sm += d;
	std::sort(t.ms.begin(), t.ms.end()); std::sort(t.visited.begin(), t.visited.end()); std::sort(t.steps.begin(), t.steps.end());
	printf("%-34s found %2u of %2zu | ms %8.2f median %8.2f max | visited %8.0f median %8.0f max | list steps %11.0f median %12.0f max | cells %.0f\n",
		name, t.found, n, t.ms[n / 2], t.ms.back(), t.visited[n / 2], t.visited.back(), t.steps[n / 2], t.steps.back(), sm);
}

static int large_level(int pairs)
{
	int bad = 0;
	// The connected parts. Links are followed as they are
	u64 one_way = 0, far_links = 0;
	std::vector<u32> part(N, u32(-1)), queue; queue.reserve(N); std::vector<std::pair<u32, u32>> parts; // size, first node
	for (u32 i = 0; i < N; ++i)
	{
		if (part[i] != u32(-1)) continue;
		queue.clear(); queue.push_back(i); part[i] = u32(parts.size());
		for (size_t k = 0; k < queue.size(); ++k) for (int l = 0; l < 4; ++l)
		{
			const u32 n = graph.vertex(queue[k])->link(l);
			if (n < N)
			{
				one_way += !linked(n, queue[k]);
				const int a = graph.vertex(queue[k])->position().xz(), b = graph.vertex(n)->position().xz(), row = graph.m_row_length;
				far_links += b - a != (l == 0 ? -row : l == 1 ? 1 : l == 2 ? row : -1);
			}
			if (n < N && part[n] == u32(-1)) { part[n] = part[i]; queue.push_back(n); }
		}
		parts.push_back({u32(queue.size()), i});
	}
	std::vector<u32>().swap(queue);
	printf("%llu links lead one way only, %llu not into the cell of their direction\n", one_way, far_links);
	bad += far_links != 0; // the search from the goal back relies on it
	u32 main_part = 0, islands_1000 = 0, second = u32(-1);
	for (u32 i = 0; i < parts.size(); ++i) if (parts[i].first > parts[main_part].first) main_part = i;
	for (u32 i = 0; i < parts.size(); ++i) if (i != main_part)
	{
		islands_1000 += parts[i].first >= 1000;
		if (second == u32(-1) || parts[i].first > parts[second].first) second = i;
	}
	printf("%u nodes, row length %u; connected parts %zu, the largest %u, others of 1000 nodes and more %u, the second %u\n", N, graph.m_row_length,
		parts.size(), parts[main_part].first, islands_1000, second == u32(-1) ? 0 : parts[second].first);

	random_numbers r = {99}; const float cs = graph.header().cell_size();
	static const float distances[] = {200, 1000, 3000};
	double worst = 0;
	for (float d : distances)
	{
		total open, closed;
		for (int i = 0, tries = 0; i < pairs && tries < 200000; ++tries)
		{
			const u32 a = r(N); if (part[a] != main_part) continue;
			int x, z; cell(a, x, z); const float w = r(100000) * 6.2831853f / 100000;
			const u32 b = node_at(x + int(cosf(w) * d / cs), z + int(sinf(w) * d / cs));
			if (b == u32(-1) || part[b] != main_part) continue;
			++i;
			for (int c = 0; c < 2; ++c)
			{
				total& t = c ? closed : open;
				if (c) ring(b, 5, false);
				const result s = search(a, b);
				if (c) ring(b, 5, true);
				if (s.found && (c || !valid(s, a, b))) { printf("wrong path from %u to %u\n", a, b); ++bad; }
				if (!c && !s.found) printf("  not found though linked: %u to %u, %.0f m\n", a, b, d);
				t.found += s.found; t.ms.push_back(s.ms); t.visited.push_back(s.visited); t.steps.push_back(double(s.steps));
				if (s.found) t.length.push_back(s.path.size());
				worst = _max(worst, s.ms);
			}
		}
		char name[64]; sprintf(name, "%4.0f m, reachable", d); line(name, open);
		sprintf(name, "%4.0f m, goal closed in", d); line(name, closed);
	}
	if (second != u32(-1))
	{
		total t;
		for (int i = 0; i < pairs; ++i)
		{
			u32 a; do a = r(N); while (part[a] != main_part);
			const result s = search(a, parts[second].second); bad += s.found; t.found += s.found;
			t.ms.push_back(s.ms); t.visited.push_back(s.visited); t.steps.push_back(double(s.steps)); worst = _max(worst, s.ms);
		}
		line("goal on the second largest part", t);
	}
	printf("floods %016llx, game graph %016llx\n", floods(r), game_searches(r));
	printf("longest search %.1f ms\n", worst);
	return bad;
}

// How many of the goals are found with which limit. Pairs are taken as they come, without a look at the connected parts
static int reach(int pairs)
{
	random_numbers r = {7}; const float cs = graph.header().cell_size();
	static const u32 limits[] = {65500, 131072, 262144, 393216, 524288, 786432, 1048576, 2097152, 8388608};
	printf("   m | pairs | visited median      90%%      95%%      99%%      max | found with a limit of");
	for (u32 l : limits) printf(" %7u", l);
	puts("");
	static const float distances[] = {200, 500, 1000, 2000, 3000, 4500};
	for (float d : distances)
	{
		std::vector<u32> v; int n = 0;
		for (int tries = 0; n < pairs && tries < 200000; ++tries)
		{
			const u32 a = r(N); int x, z; cell(a, x, z); const float w = r(100000) * 6.2831853f / 100000;
			const u32 b = node_at(x + int(cosf(w) * d / cs), z + int(sinf(w) * d / cs)); if (b == u32(-1)) continue;
			const result s = search(a, b, 8388608); ++n; v.push_back(s.found ? s.visited : u32(-1));
		}
		if (!n) continue;
		std::sort(v.begin(), v.end());
		printf("%4.0f | %5d | %14d %8d %8d %8d %8d |                      ", d, n, v[n / 2], v[n * 90 / 100], v[n * 95 / 100], v[n * 99 / 100], v[n - 1]);
		for (u32 l : limits) printf(" %7d", int(std::upper_bound(v.begin(), v.end(), l) - v.begin()));
		puts("");
	}
	return 0;
}

// One line for every pair, to compare two versions of the engine pair by pair
static int lengths(int pairs)
{
	random_numbers r = {21}; const float cs = graph.header().cell_size();
	static const float distances[] = {200, 1000, 3000};
	for (float d : distances) for (int n = 0; n < pairs;)
	{
		const u32 a = r(N); int x, z; cell(a, x, z); const float w = r(100000) * 6.2831853f / 100000;
		const u32 b = node_at(x + int(cosf(w) * d / cs), z + int(sinf(w) * d / cs)); if (b == u32(-1)) continue;
		const result s = search(a, b); ++n;
		if (s.found && !valid(s, a, b)) return 1;
		printf("%.0f %u %u %u %.2f\n", d, a, b, s.found ? s.path.size() : 0, s.ms);
	}
	return 0;
}

// Is a goal ever given up that can be reached? Goals in rings with a gate, open one way, both ways or not at all,
// against a flood from the start
static int gates()
{
	random_numbers r = {17}; int bad = 0; u32 reachable = 0, found = 0, limit = 0, early = 0, looked = 0;
	std::vector<u32> queue; queue.reserve(N); std::vector<u8> seen;
	for (int i = 0; i < 300; ++i)
	{
		u32 a = r(N), b = r(N); int x, z; const int radius = 3 + r(120);
		cell(b, x, z); ring(b, radius, false);
		const u32 gate = node_at(x + radius, z), out = node_at(x + radius + 1, z); const int kind = r(4);
		NodeCompressed13 *g = 0, *o = 0, g_old, o_old;
		if (gate != u32(-1) && out != u32(-1) && kind < 3)
		{
			graph.m_access_mask[gate] = true; g = (NodeCompressed13*)graph.vertex(gate); o = (NodeCompressed13*)graph.vertex(out); g_old = *g; o_old = *o;
			g->set_link(2, kind == 0 ? NodeCompressed13::LINK_MASK : out); // 0: only in, 1: only out, 2: both ways
			o->set_link(0, kind == 1 ? NodeCompressed13::LINK_MASK : gate);
		}
		seen.assign(N, 0); queue.clear(); queue.push_back(a); seen[a] = 1;
		for (size_t k = 0; k < queue.size(); ++k) for (int l = 0; l < 4; ++l)
		{
			const u32 n = graph.vertex(queue[k])->link(l);
			if (graph.is_accessible(n) && !seen[n]) { seen[n] = 1; queue.push_back(n); }
		}
		const result s = search(a, b);
		if (seen[b]) { ++reachable; found += s.found; looked += s.visited >= 65536; if (!s.found) { ++limit; if (s.visited < 2097152) { printf("given up: %u to %u, visited %u\n", a, b, s.visited); ++bad; } } }
		else { bad += s.found; early += s.visited < 2097152; }
		if (s.found && !valid(s, a, b)) ++bad;
		if (g) { *g = g_old; *o = o_old; }
		ring(b, radius, true);
	}
	printf("gates: 300 goals, %u can be reached, %u of them found (%u after 65536 nodes and more), %u stopped at the limit; %u of the others given up before it; wrong %d\n", reachable, found, looked, limit, early, bad);
	return bad;
}

// Opens or closes all nodes of the rings; those in front stay open. Such a ring has a way through where a copy lies
static void ring_beside(u32 id, int radius, bool left) { int x, z; cell(id, x, z); const u32 c = node_at(left ? x + radius : x - radius, z); if (c != u32(-1)) ring(c, radius, false); }

#ifdef GOAL_CHECK
typedef SBaseParameters<float, u32, u32> path_parameters;
struct goal_check : public CPathManager<CLevelGraph, CGraphEngine::CAlgorithm::CDataStorage, path_parameters, float, u32, u32>
{
	bool closed(u32 a, u32 b)
	{
		xr_vector<u32> p; setup(&::graph, &engine->m_algorithm->data_storage(), &p, a, b, path_parameters(type_max(float), u32(-1), 65500));
		return goal_closed_in();
	}
};

// The check for closed in goals against a forward flood, on a level with unsorted nodes in front.
// 1. Each single link from or to a node in front, or to a node that shares its cell: the check must see it.
// 2. Starts of all kinds, half of them in front, among rings that are closed, or open only over a node in front
static int front_check(int starts)
{
	random_numbers r = {71}; int bad = 0; std::vector<u32> copies, queue; queue.reserve(N); std::vector<u8> seen;
	u64 far_links = 0, stacked = 0; const int row = graph.m_row_length;
	for (u32 i = 0; i < N; ++i)
	{
		const int c = graph.vertex(i)->position().xz(); stacked += i > front && int(graph.vertex(i - 1)->position().xz()) == c; bool any = false;
		for (int l = 0; l < 4; ++l) { const u32 n = graph.vertex(i)->link(l); if (n < N) { any = true; far_links += int(graph.vertex(n)->position().xz()) - c != (l == 0 ? -row : l == 1 ? 1 : l == 2 ? row : -1); } }
		if (i < front && any) copies.push_back(i);
	}
	printf("%u nodes, %u in front, %zu of them with links; %llu nodes share a cell with the one before; %llu links not into the cell of their direction\n", N, front, copies.size(), stacked, far_links);
	bad += far_links != 0; // the check relies on it
	if (copies.empty()) { puts("no node in front"); return bad; }

	u32 links = 0, unseen = 0; graph.m_access_mask.assign(N, false); // only the goal is open: nothing but the link itself can answer
	const auto one = [&](u32 a, u32 b)
	{
		if (a == b) return;
		graph.m_access_mask[b] = true; goal_check p; ++links; if (p.closed(a, b) && ++unseen < 4) printf("  link %u to %u is not seen\n", a, b);
		graph.m_access_mask[b] = false;
	};
	for (u32 f : copies)
	{
		int x, z; cell(f, x, z); const u32 c = graph.vertex(f)->position().xz(), first = node_at(x, z);
		for (int l = 0; l < 4; ++l) if (graph.vertex(f)->link(l) < N) one(f, graph.vertex(f)->link(l));
		for (u32 o = first; o < N && graph.vertex(o)->position().xz() == c; ++o) for (int l = 0; l < 4; ++l) if (graph.vertex(o)->link(l) < N) one(o, graph.vertex(o)->link(l));
		for (int k = 0; k < 4; ++k)
		{
			const u32 w = node_at(x + (k == 2) - (k == 0), z + (k == 1) - (k == 3)); if (w == u32(-1)) continue;
			for (u32 o = w; o < N && graph.vertex(o)->position().xz() == graph.vertex(w)->position().xz(); ++o) for (int l = 0; l < 4; ++l)
			{ const u32 n = graph.vertex(o)->link(l); if (n < N && graph.vertex(n)->position().xz() == c) one(o, n); }
		}
	}
	printf("%u links around the nodes in front, %u not seen by the check\n", links, unseen); bad += unseen; graph.m_access_mask.assign(N, true);

	int searches = 0, lost = 0;
	for (int s = 0; s < starts; ++s)
	{
		graph.m_access_mask.assign(N, true); std::vector<u32> goals; u32 a;
		// a start that leads somewhere
		for (int tries = 0;; ++tries)
		{
			a = s & 1 ? front + r(N - front) : copies[r(u32(copies.size()))]; seen.assign(N, 0); queue.clear(); queue.push_back(a); seen[a] = 1;
			for (size_t k = 0; k < queue.size() && k < N / 4; ++k) for (int l = 0; l < 4; ++l) { const u32 n = graph.vertex(queue[k])->link(l); if (n < N && !seen[n]) { seen[n] = 1; queue.push_back(n); } }
			if (queue.size() >= N / 4 || tries == 50) break;
		}
		for (int i = 0; i < 240; ++i)
		{
			const u32 f = copies[r(u32(copies.size()))]; const int R = 2 + r(i % 4 ? 12 : 90); int x, z; cell(f, x, z);
			if (i % 4 == 3) { const u32 c = front + r(N - front); ring(c, R, false); goals.push_back(c); continue; }
			const bool left = !!r(2); ring_beside(f, R, left);
			for (int k = 0; k < 4; ++k) { const u32 g = node_at((left ? x + R : x - R) + int(r(2 * R - 1)) - R + 1, z + int(r(2 * R - 1)) - R + 1); if (g != u32(-1)) goals.push_back(g); }
		}
		for (u32 i = 0; i < 400; ++i) goals.push_back(copies[r(u32(copies.size()))]);
		for (u32 i = 0; i < 150; ++i) goals.push_back(front + r(N - front));
		for (u32 i = 0; i < 150; ++i) { const u32 n = graph.vertex(copies[r(u32(copies.size()))])->link(r(4)); if (n < N) goals.push_back(n); }

		seen.assign(N, 0); queue.clear(); queue.push_back(a); seen[a] = 1;
		for (size_t k = 0; k < queue.size(); ++k) for (int l = 0; l < 4; ++l) { const u32 n = graph.vertex(queue[k])->link(l); if (graph.is_accessible(n) && !seen[n]) { seen[n] = 1; queue.push_back(n); } }
		u32 reachable = 0, wrong = 0, closed = 0, open = 0; std::vector<u32> tried; std::vector<double> ms;
		for (u32 b : goals)
		{
			if (a == b) continue; goal_check p; const double t = now(); const bool c = p.closed(a, b); ms.push_back(now() - t); reachable += seen[b]; closed += c; open += !seen[b] && !c;
			if (seen[b] && c && ++wrong < 4) printf("  WRONG: %u to %u called closed in\n", a, b);
			if (seen[b] && (c || tried.size() < 12)) tried.push_back(b);
		}
		std::sort(ms.begin(), ms.end());
		printf("start %8u%s reaches %8zu nodes; %zu goals: %u reachable, %u of them called closed in; %u closed in, %u not reachable but too large to tell; check ms %.2f median %.2f max\n",
			a, a < front ? " (in front)" : "           ", queue.size(), ms.size(), reachable, wrong, closed, open, ms[ms.size() / 2], ms.back());
		for (size_t i = 0; i < tried.size() && i < 24; ++i)
		{
			const result q = search(a, tried[i]); ++searches;
			if (q.found ? !valid(q, a, tried[i]) : q.visited < 2097152) { ++lost; printf("  LOST: %u to %u, visited %u\n", a, tried[i], q.visited); }
		}
		bad += wrong;
	}
	graph.m_access_mask.assign(N, true); bad += lost;
	printf("whole searches %d, given up though reachable %d\n", searches, lost);
	return bad;
}
#else
static int front_check(int) { puts("the engine has no check for closed in goals"); return 0; }
#endif

// Times for goals nobody can reach: closed rings, near and far from the start
static int closed_goals(int count)
{
	random_numbers r = {303}; total t; int found = 0;
	for (int i = 0; i < count; ++i)
	{
		const u32 a = front + r(N - front), b = front + r(N - front); const int R = 3 + r(60); ring(b, R, false); const result s = search(a, b); ring(b, R, true);
		if (s.found) { ++found; continue; } if (s.visited < 60000) continue; // start in a pocket, or a gap in the ring
		t.ms.push_back(s.ms); t.visited.push_back(s.visited); t.steps.push_back(double(s.steps));
	}
	line("goals closed in", t); return 0;
}

// The goal is a few metres away behind a long wall, start and goal in its middle: f rises far above that of the start
static int walls()
{
	int bad = 0;
	for (int half = 300; half <= 1200; half += 100)
	{
		const int x = 1300, z = 1300;
		for (int i = -half; i <= half; ++i) graph.m_access_mask[node_at(x, z + i)] = false;
		const u32 a = node_at(x - 8, z), b = node_at(x + 8, z), best = 2 * (half + 1) + 16 + 1;
		const result s = search(a, b);
		const bool good = s.found && valid(s, a, b) && s.path.size() <= best * 1.02f; bad += !good;
		printf("wall of %4d cells: %s, %u cells, the shortest way has %u, visited %u, list steps %llu, %.1f ms\n", 2 * half + 1, good ? "found" : "WRONG", s.path.size(), best, s.visited, s.steps, s.ms);
		for (int i = -half; i <= half; ++i) graph.m_access_mask[node_at(x, z + i)] = true;
	}
	return bad;
}

// A way round an obstacle of 7 x 7 cells in the path, with different limits (stalker_movement_manager_obstacles.cpp)
#ifdef OBSTACLE_LIMIT
static int obstacles(int pairs)
{
	random_numbers r = {33}; const float cs = graph.header().cell_size();
	static const float distances[] = {100, 200, 500, 800, 1000, 2000, 3000};
	puts("   m | pairs | found with 4096, with the limit of the engine, with 65536 | ms max of each");
	for (float d : distances)
	{
		int found[3] = {}, n = 0; double ms[3] = {};
		for (int tries = 0; n < pairs && tries < 100000; ++tries)
		{
			const u32 a = r(N); int x, z; cell(a, x, z); const float w = r(100000) * 6.2831853f / 100000;
			const int gx = x + int(cosf(w) * d / cs), gz = z + int(sinf(w) * d / cs);
			const u32 b = node_at(gx, gz); if (b == u32(-1)) continue;
			const result s = search(a, b); if (!s.found || s.path.size() < 60) continue;
			++n; int ox, oz; cell(s.path[15], ox, oz);
			for (int k = 0; k < 49; ++k) { const u32 o = node_at(ox - 3 + k % 7, oz - 3 + k / 7); if (o != u32(-1)) graph.m_access_mask[o] = false; }
			const u32 limits[3] = {4096, graph.obstacle_visited_node_count(a, b), 65536};
			for (int l = 0; l < 3; ++l) { const result q = search(a, b, limits[l]); found[l] += q.found; ms[l] = _max(ms[l], q.ms); }
			for (int k = 0; k < 49; ++k) { const u32 o = node_at(ox - 3 + k % 7, oz - 3 + k / 7); if (o != u32(-1)) graph.m_access_mask[o] = true; }
		}
		printf("%4.0f | %5d | %4d %4d %4d | %5.2f %5.2f %5.2f\n", d, n, found[0], found[1], found[2], ms[0], ms[1], ms[2]);
	}
	return 0;
}
#else
static int obstacles(int) { puts("the engine has no limit of its own for obstacles"); return 0; }
#endif

int main(int argc, char** argv)
{
	setvbuf(stdout, 0, _IONBF, 0);
	make_game_graph();
	const std::string mode = argc > 1 ? argv[1] : "small";
	if (mode == "small") return small_levels();
	if (mode == "made")
	{
		make_level(2600, 0, true, 3); const int bad = large_level(4);
		make_level(2600, 4, false, 5); const int behind = walls();
		make_level(2900, 3, false, 4); const int gate = gates();
		make_level(2600, 2, false, 6); add_front(900, 1000, 8); const int before = front_check(4);
		make_level(2900, 3, false, 7); add_front(3000, 3100, 9); const int one_way = front_check(4);
		return bad + behind + gate + before + one_way ? 1 : 0;
	}
	if ((mode == "level" || mode == "reach" || mode == "lengths" || mode == "obstacles" || mode == "front" || mode == "closed") && argc > 2)
	{
		printf("%s\n", argv[2]);
		HANDLE f = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
		HANDLE m = f == INVALID_HANDLE_VALUE ? 0 : CreateFileMappingA(f, 0, PAGE_READONLY, 0, 0, 0);
		void* p = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : 0;
		if (!p || ((hdrNODES*)p)->version != 13) { puts("cannot be read, or not version 13"); return 1; }
		graph.create(p); N = graph.header().vertex_count(); engine = xr_new<CGraphEngine>(N); find_front();
		if (mode == "front") return front_check(argc > 3 ? atoi(argv[3]) : 6) ? 1 : 0;
		if (mode == "closed") return closed_goals(argc > 3 ? atoi(argv[3]) : 20);
		if (mode == "reach") return reach(argc > 3 ? atoi(argv[3]) : 100);
		if (mode == "obstacles") return obstacles(argc > 3 ? atoi(argv[3]) : 100);
		if (mode == "lengths") return lengths(argc > 3 ? atoi(argv[3]) : 60);
		return large_level(argc > 3 ? atoi(argv[3]) : 8) ? 1 : 0;
	}
	puts("usage: small | made | level | front | closed | reach | lengths | obstacles FILE [PAIRS]"); return 2;
}
