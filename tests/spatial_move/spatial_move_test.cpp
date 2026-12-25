// The spatial tree of xrCDB (its classes and functions are cut out of ISpatial.h and ISpatial.cpp by run.sh):
// objects walk about on 1, 2 and 8 threads while others search the tree, and at the end every object has to be in the
// node a tree gets that was built by one thread with a lock around every move. Counts the exclusive locks of the moves.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <shared_mutex>
#include <thread>
#include <vector>
typedef unsigned u32; typedef int BOOL;
#define IC inline
#define XRCDB_API
#define TRUE 1
#define FALSE 0
#define EPS 0.0000100f
#define VERIFY(x) do { if (!(x)) { std::printf("VERIFY failed: %s\n", #x); std::exit(1); } } while (0)
#define R_ASSERT VERIFY
#define xr_new new_one
#define xr_delete(p) do { delete p; p = nullptr; } while (0)
template <typename T, typename... A> T* new_one(A&&... a) { return new T(a...); }
template <typename T> struct xr_vector : std::vector<T>
{
	using std::vector<T>::vector;
	void erase_fast(typename std::vector<T>::iterator it) { std::swap(*it, this->back()); this->pop_back(); }
};
struct Fvector
{
	float x, y, z;
	void set(float a, float b, float c) { x = a; y = b; z = c; }
	void set(const Fvector& v) { *this = v; }
	void mad(const Fvector& p, const Fvector& d, float m) { set(p.x + d.x * m, p.y + d.y * m, p.z + d.z * m); }
	bool operator==(const Fvector& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct Fsphere { Fvector P; float R; };
struct Fbox { Fvector min = {0, 0, 0}, max = {0, 0, 0}; void get_CD(Fvector& c, Fvector& d) { c.set(0, 0, 0); d.set(1, 1, 1); } };
template <typename T> T _max(T a, T b) { return a > b ? a : b; }
template <typename T> T _abs(T a) { return a < 0 ? -a : a; }
struct CStatTimer { void Begin() {} void End() {} };
struct IRender_Sector;
std::atomic<u32> exclusive{ 0 };
struct xrSRWLock { std::shared_mutex m; };
struct xrSRWLockGuard
{
	xrSRWLock* lock; bool shared;
	xrSRWLockGuard(xrSRWLock* l, bool s) : lock(l), shared(s) { if (s) l->m.lock_shared(); else { ++exclusive; l->m.lock(); } }
	~xrSRWLockGuard() { if (shared) lock->m.unlock_shared(); else lock->m.unlock(); }
};
const float c_spatial_min = 8.f;
#include "spatial_const.h"
class ISpatial_NODE; class ISpatial_DB; struct ISpatial;
typedef ISpatial* ISpatialShared;
struct ISpatial
{
#include "spatial_data.h"
	SpatialData spatial;
	BOOL spatial_inside();
	void Register(); void Unregister(); void Move();
};
#include "spatial_classes.h"
#include "spatial_part.h"

static u32 found(ISpatial_NODE* n) { u32 k = 0; if (!n) return 0; for (ISpatial* s : n->items) k += s->spatial.sphere.R > 0; for (auto* c : n->children) k += found(c); return k; }

#ifndef OLD
// The same objects in the same order in the same places of two trees
static bool same(ISpatial_NODE* a, ISpatial_NODE* b, const ISpatial* all_a, const ISpatial* all_b)
{
	if (!a || !b) return a == b;
	if (a->items.size() != b->items.size()) return false;
	for (size_t i = 0; i < a->items.size(); ++i) if (a->items[i] - all_a != b->items[i] - all_b) return false;
	for (u32 i = 0; i < 8; ++i)
	{
		if (!same(a->children[i], b->children[i], all_a, all_b)) return false;
		if (a->children[i] && (a->children[i]->parent != a || b->children[i]->parent != b)) return false;
	}
	return true;
}

// spatial_node_reuse 1 and 0 (and changed now and then) make the same tree; with a time: the cost of a move
static int reuse(u32 objects, float size, u32 steps, bool time)
{
	int bad = 0; double took[2] = {}; u32 nodes = 0;
	{
		ISpatial_DB trees[2]; Fbox box; std::vector<ISpatial> all[2]; std::mt19937 random(9);
		for (u32 k = 0; k < 2; ++k) { trees[k].initialize(box); all[k].resize(objects); }
		const auto place = [&] { Fvector p; p.set((float(random() % 20001) / 10000 - 1) * size, float(random() % 60), (float(random() % 20001) / 10000 - 1) * size); return p; };
		for (u32 i = 0; i < objects; ++i)
		{
			Fsphere s; s.P = place(); s.R = random() % 9 ? .4f : float(random() % 90);
			for (u32 k = 0; k < 2; ++k) { g_spatial_node_reuse = k; all[k][i].spatial.space = &trees[k]; all[k][i].spatial.sphere = s; all[k][i].Register(); }
		}
		for (u32 step = 0; step < steps; ++step)
		{
			const u32 way = !time && step / 1000 % 4 == 3 ? 1 : 0; // the first tree also changes between the two ways
			struct one { u32 i, what; Fvector p; }; std::vector<one> todo(time ? 1000 : 1);
			for (auto& t : todo) t = { u32(random() % objects), u32(random() % 8), place() };
			for (u32 k = 0; k < 2; ++k)
			{
				g_spatial_node_reuse = k ? 1 : way;
				const auto start = std::chrono::steady_clock::now();
				for (auto& t : todo)
				{
					ISpatial& o = all[k][t.i];
					if (t.what == 0 && o.spatial.node_ptr) { o.Unregister(); continue; }
					o.spatial.sphere.P = t.p;
					if (o.spatial.node_ptr) o.Move(); else o.Register();
				}
				took[k] += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
			}
			if (time || step % 50 == 0) bad += !same(trees[0].m_root, trees[1].m_root, all[0].data(), all[1].data()) || trees[0].stat_nodes != trees[1].stat_nodes;
		}
		nodes = trees[1].stat_nodes;
		for (u32 k = 0; k < 2; ++k) { g_spatial_node_reuse = k; for (auto& o : all[k]) o.Unregister(); bad += trees[k].stat_nodes != 1; }
	}
	g_spatial_node_reuse = 1;
	if (time) std::printf("%u nodes: %.2f us a move before, %.2f now\n", nodes, took[0] / steps / 1000, took[1] / steps / 1000);
	else std::printf("nodes kept for the next use: %u nodes, %d differences\n", nodes, bad);
	return bad;
}
#endif

int main()
{
	const u32 objects = 480, steps = 400;
	int bad = 0;
	for (u32 threads : { 1u, 2u, 8u })
	{
		ISpatial_DB tree, plain; Fbox box;
		tree.initialize(box); plain.initialize(box);
		std::vector<ISpatial> all(objects), single(objects);
		std::mt19937 random(5);
		for (u32 i = 0; i < objects; ++i)
		{
			Fsphere s; s.P.set(float(random() % 400) - 200, float(random() % 20), float(random() % 400) - 200); s.R = 0.5f + (random() % 30) * .1f;
			for (ISpatial* o : { &all[i], &single[i] }) { o->spatial.space = o == &all[i] ? &tree : &plain; o->spatial.sphere = s; o->Register(); }
		}
		auto walk = [&](std::vector<ISpatial>& list, u32 i, u32 step)
		{
			ISpatial& o = list[i];
			const u32 h = (i * 2654435761u) ^ (step * 40503u);
			o.spatial.sphere.P.x += (float((h >> 3) % 200) - 100) * .002f; // about 0.1 m a frame, as NPCs do
			o.spatial.sphere.P.z += (float((h >> 13) % 200) - 100) * .002f;
			if (h % 977 == 0) o.spatial.sphere.P.x += 40; // teleported
			if (h % 499 == 0) { o.Unregister(); o.Move(); o.Register(); }
			o.Move();
		};
		exclusive = 0;
		std::vector<std::thread> pool;
		for (u32 t = 0; t < threads; ++t)
			pool.emplace_back([&, t] { for (u32 s = 0; s < steps; ++s) for (u32 i = t; i < objects; i += threads) walk(all, i, s); });
		std::atomic<bool> end{ false };
		// a search reads the nodes and their lists, not the spheres: those are written without the lock, before and now
		std::thread search([&] { while (!end) { xrSRWLockGuard guard(&tree.db_lock, true); u32 k = 0;
			auto visit = [&](auto& self, ISpatial_NODE* n) -> void { if (!n) return; k += u32(n->items.size()); for (auto* c : n->children) self(self, c); };
			visit(visit, tree.m_root); if (k > objects) { std::printf("wrong: %u found\n", k); std::exit(1); } } });
		for (auto& t : pool) t.join();
		end = true; search.join();
		const u32 locks = exclusive;
		for (u32 s = 0; s < steps; ++s) for (u32 i = 0; i < objects; ++i) walk(single, i, s);
		u32 differ = 0;
		for (u32 i = 0; i < objects; ++i)
			differ += !(all[i].spatial.node_center == single[i].spatial.node_center) || all[i].spatial.node_radius != single[i].spatial.node_radius
				|| !all[i].spatial_inside() || all[i].spatial.node_ptr->items[all[i].spatial.items_idx] != &all[i];
		if (found(tree.m_root) != objects || tree.stat_objects != objects || tree.stat_nodes != plain.stat_nodes) ++differ;
		std::printf("%u threads: %u moves, %u exclusive locks, %u objects in another node than with one thread\n", threads, objects * steps, locks, differ);
		bad += differ != 0;
#ifndef OLD
		bad += locks > objects * steps / 20;
#endif
		for (auto& o : all) o.Unregister();
		for (auto& o : single) o.Unregister();
	}
#ifndef OLD
	// A large level: objects 1.5, 2.2 and 2.5 km from the middle get nodes of their own and move without the lock,
	// also when the level is loaded while they are registered; a small level after it gives the old tree again
	for (int late = 0; late < 2; ++late)
	{
		ISpatial_DB tree; Fbox small, large; large.min.set(-2700, -100, -2700); large.max.set(2700, 300, 2700);
		tree.initialize(late ? small : large);
		std::vector<ISpatial> all(objects); std::mt19937 random(7);
		static const float km[] = { 1500, 2200, 2500 };
		for (u32 i = 0; i < objects; ++i)
		{
			ISpatial& o = all[i];
			o.spatial.sphere.P.set((i % 2 ? 1 : -1) * km[i % 3] + float(random() % 100), float(random() % 20), km[(i / 3) % 3] - float(random() % 100));
			o.spatial.sphere.R = 0.5f + (random() % 30) * .1f; o.spatial.space = &tree; o.Register();
		}
		u32 outside = 0; for (auto& o : all) outside += !o.spatial_inside();
		if (late) tree.initialize(large);
		u32 wrong = tree.m_bounds != 4096.f || (late ? outside != objects : outside != 0);
		exclusive = 0;
		for (u32 s = 0; s < steps; ++s) for (u32 i = 0; i < objects; ++i)
		{
			const u32 h = (i * 2654435761u) ^ (s * 40503u);
			all[i].spatial.sphere.P.x += (float((h >> 3) % 200) - 100) * .002f; all[i].spatial.sphere.P.z += (float((h >> 13) % 200) - 100) * .002f;
			all[i].Move();
		}
		const u32 locks = exclusive;
		for (auto& o : all) wrong += !o.spatial_inside() || o.spatial.node_ptr->items[o.spatial.items_idx] != &o;
		wrong += found(tree.m_root) != objects || tree.stat_objects != objects || locks > objects * steps / 20;
		tree.initialize(small);
		wrong += tree.m_bounds != 1024.f || found(tree.m_root) != objects || tree.stat_objects != objects || u32(tree.m_root->items.size()) != objects;
		std::printf("large level%s: %u moves, %u exclusive locks, %u wrong\n", late ? ", loaded after the objects" : "", objects * steps, locks, wrong);
		bad += wrong != 0;
		for (auto& o : all) o.Unregister();
	}
	bad += reuse(600, 300, 20000, false) + reuse(400, 1000, 40, true) + reuse(8000, 1000, 40, true);
#endif
	std::printf(bad ? "spatial_move: FAILED\n" : "spatial_move: passed\n");
	return bad;
}
