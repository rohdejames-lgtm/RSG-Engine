// What the planner's own files need from the engine. The search is the test's: the cheapest plan first, over the same
// calls of the solver (begin, value, is_accessible, is_goal_reached) as the engine's A*.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <vector>
typedef unsigned long long u64; typedef unsigned u32; typedef unsigned char u8; typedef unsigned short u16; typedef const char* LPCSTR;
#define IC inline
#define THROW(x) do { if (!(x)) { std::printf("failed: %s\n", #x); std::exit(1); } } while (0)
#define VERIFY THROW
#define STATIC_CHECK(a, b)
template <typename T> using xr_vector = std::vector<T>;
template <typename... A> void Msg(const char* f, A... a) { std::fprintf(stderr, f, a...); std::fputc('\n', stderr); }
template <typename T> void delete_data(T*& p) { delete p; p = nullptr; }
template <typename K, typename V> struct associative_vector : std::vector<std::pair<K, V>>
{
	struct compare { bool operator()(const std::pair<K, V>& a, const K& b) const { return a.first < b; } };
	compare value_comp() const { return {}; }
	auto find(const K& k) { auto i = std::lower_bound(this->begin(), this->end(), k, compare()); return i != this->end() && i->first == k ? i : this->end(); }
	auto find(const K& k) const { auto i = std::lower_bound(this->begin(), this->end(), k, compare()); return i != this->end() && i->first == k ? i : this->end(); }
	void insert(const std::pair<K, V>& p) { std::vector<std::pair<K, V>>::insert(std::lower_bound(this->begin(), this->end(), p.first, compare()), p); }
};
namespace ai_counters { enum kind { planner_search }; struct scope { scope(kind) {} }; }
namespace GraphEngineSpace
{
	typedef u32 _solver_dist_type, _solver_condition_type;
	struct CSolverBaseParameters { CSolverBaseParameters(u32, u32, u32) {} };
}
struct engine
{
	template <typename G, typename S>
	bool search(const G& g, const S& from, const S&, std::vector<u32>* plan, const GraphEngineSpace::CSolverBaseParameters&)
	{
		struct node { S state; int parent; u32 edge, cost; bool done; };
		std::vector<node> nodes{ { from, -1, 0, 0, false } };
		for (int rounds = 0; rounds < 400; ++rounds)
		{
			int best = -1;
			for (int i = 0; i < int(nodes.size()); ++i) if (!nodes[i].done && (best < 0 || nodes[i].cost < nodes[best].cost)) best = i;
			if (best < 0) return false;
			nodes[best].done = true;
			const S here = nodes[best].state;
			if (g.is_goal_reached(here)) { for (int i = best; nodes[i].parent >= 0; i = nodes[i].parent) plan->insert(plan->begin(), nodes[i].edge); return true; }
			typename G::const_iterator b, e; g.begin(here, b, e);
			for (; b != e; ++b)
			{
				const S next = g.value(here, b, false);
				if (!g.is_accessible(next)) continue;
				const u32 cost = nodes[best].cost + g.get_edge_weight(here, next, b);
				bool known = false; for (auto& n : nodes) if (n.state == next) { known = true; if (!n.done && cost < n.cost) { n.cost = cost; n.parent = best; n.edge = b->m_operator_id; } }
				if (!known) nodes.push_back({ next, best, b->m_operator_id, cost, false });
			}
		}
		return false;
	}
};
struct ai_t { engine e; engine& graph_engine() { return e; } }; inline ai_t& ai() { static ai_t a; return a; }
#ifndef OLD
namespace planner_answers { int setting = 0; u32 known = 0, different = 0; void used(u32, bool same, bool) { ++known; different += !same; } }
namespace planner_ahead { int compare = 0; std::atomic<unsigned> used(0), different(0); }
#endif
