#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

typedef unsigned u32;
#define _MM_ALIGN16
#define IC inline

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

struct Fvector
{
	float x, y, z;
	void set(float a, float b, float c) { x = a; y = b; z = c; }
	void sub(const Fvector& a, const Fvector& b) { set(a.x - b.x, a.y - b.y, a.z - b.z); }
	void add(const Fvector& a, const Fvector& b) { set(a.x + b.x, a.y + b.y, a.z + b.z); }
	void mad(const Fvector& p, const Fvector& d, float m) { set(p.x + d.x * m, p.y + d.y * m, p.z + d.z * m); }
};

struct Fbox // _fbox.h
{
	Fvector min, max;
	void set(float a, float b, float c, float d, float e, float f) { min.set(a, b, c); max.set(d, e, f); }
	void setb(const Fvector& center, const Fvector& dim) { min.sub(center, dim); max.add(center, dim); }
	bool intersect(const Fbox& box) const
	{
		if (max.x < box.min.x) return false;
		if (max.y < box.min.y) return false;
		if (max.z < box.min.z) return false;
		if (min.x > box.max.x) return false;
		if (min.y > box.max.y) return false;
		if (min.z > box.max.z) return false;
		return true;
	}
};

struct Fsphere { Fvector P; float R; };
struct ISpatial { struct { u32 type; Fsphere sphere; } spatial; int id; int references = 0; };

struct ISpatialShared // intrusive_ptr
{
	ISpatial* p = nullptr;
	ISpatialShared(ISpatial* s = nullptr) : p(s) { if (p) ++p->references; }
	ISpatialShared(const ISpatialShared& s) : ISpatialShared(s.p) {}
	ISpatialShared& operator=(ISpatialShared s) { std::swap(p, s.p); return *this; }
	~ISpatialShared() { if (p) --p->references; }
	ISpatial* get() const { return p; }
	ISpatial* operator->() const { return p; }
};

template <typename T>
struct xr_vector : std::vector<T> { void clear_not_free() { this->clear(); } };

struct ISpatial_NODE { ISpatial_NODE* children[8] = {}; xr_vector<ISpatialShared> items; };
struct ISpatial_DB;
Fvector c_spatial_offset[8] = {{-1, -1, -1}, {-1, -1, 1}, {-1, 1, -1}, {-1, 1, 1}, {1, -1, -1}, {1, -1, 1}, {1, 1, -1}, {1, 1, 1}};
#include "walker_part.h"
#include "PHNearSearch.h"

struct ISpatial_DB
{
	std::vector<std::unique_ptr<ISpatial_NODE>> nodes;
	ISpatial_NODE* root;
	Fvector center = {0, 0, 0};
	float bounds = 64;
	mutable int searches = 0;
	ISpatial_NODE* make() { nodes.emplace_back(new ISpatial_NODE); return nodes.back().get(); }
	ISpatial_DB() { root = make(); }

	// A loose tree: down as long as a sphere fits into half the size
	void insert(ISpatial* s)
	{
		ISpatial_NODE* node = root;
		Fvector c = center;
		float r = bounds;
		for (; r > 1.f && s->spatial.sphere.R < r / 2; r /= 2)
		{
			const Fvector& p = s->spatial.sphere.P;
			const int i = (p.x > c.x ? 4 : 0) | (p.y > c.y ? 2 : 0) | (p.z > c.z ? 1 : 0);
			if (!node->children[i])
				node->children[i] = make();
			Fvector n;
			n.mad(c, c_spatial_offset[i], r / 2);
			c = n;
			node = node->children[i];
		}
		node->items.push_back(s);
	}

	void q_box(xr_vector<ISpatialShared>& R, u32 mask, const Fvector& c, const Fvector& size) const
	{
		++searches;
		R.clear();
		spatial_box_walker W(const_cast<ISpatial_DB*>(this), mask, c, size);
		Fvector at = center;
		W.walk(R, root, at, bounds);
	}
};

static std::mt19937 rng(1);
static float rnd(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }

typedef CPHNearSearch<xr_vector<ISpatialShared>, Fbox, Fvector> near_search;

static bool same(const xr_vector<ISpatialShared>& a, const xr_vector<ISpatialShared>& b)
{
	if (a.size() != b.size())
		return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (a[i].get() != b[i].get())
			return false;
	return true;
}

static void searches()
{
	size_t steps = 0, found = 0, asked_tree = 0;
	for (int world = 0; world < 60; ++world)
	{
		std::vector<std::unique_ptr<ISpatial>> all;
		ISpatial_DB tree;
		const float room = rnd(3, 60);
		for (int i = 0; i < 300; ++i)
		{
			all.emplace_back(new ISpatial);
			ISpatial& s = *all.back();
			s.id = i;
			s.spatial.type = rnd(0, 1) < 0.8f ? 1 : 2;
			s.spatial.sphere.P.set(rnd(-room, room), rnd(-3, 3), rnd(-room, room));
			s.spatial.sphere.R = rnd(0, 1) < 0.9f ? rnd(0.1f, 1.f) : rnd(1.f, 9.f);
			tree.insert(&s);
		}
		near_search near_objects;
		xr_vector<ISpatialShared> old_way, new_way;
		for (int object = 0; object < 60; ++object)
		{
			const void* me = all[object].get();
			Fvector at = all[object]->spatial.sphere.P;
			const Fvector size = {rnd(0.2f, 0.5f), rnd(0.5f, 1.f), rnd(0.2f, 0.5f)};
			const float margin = rnd(0.01f, 0.4f);
			near_objects.begin(me, at, size, margin, [&tree](xr_vector<ISpatialShared>& R, const Fvector& c, const Fvector& s) { tree.q_box(R, 1, c, s); });
			CHECK(!near_objects.take(all[object + 1].get(), at, size, new_way)); // somebody else's
			CHECK(!near_objects.take(nullptr, at, size, new_way));
			for (int step = 0; step < 20; ++step)
			{
				tree.q_box(old_way, 1, at, size);
				if (near_objects.take(me, at, size, new_way))
				{
					CHECK(same(old_way, new_way));
					found += new_way.size();
				}
				else
				{
					++asked_tree;
					Fvector start = all[object]->spatial.sphere.P, d;
					d.sub(at, start);
					CHECK(std::abs(d.x) > margin * 0.99f || std::abs(d.y) > margin * 0.99f || std::abs(d.z) > margin * 0.99f);
				}
				++steps;
				at.x += rnd(-0.05f, 0.05f), at.y += rnd(-0.02f, 0.02f), at.z += rnd(-0.05f, 0.05f);
			}
			if (object % 3 == 0)
			{
				near_objects.drop();
				CHECK(!near_objects.take(me, all[object]->spatial.sphere.P, size, new_way));
			}
		}
		near_objects.drop();
		old_way.clear(), new_way.clear();
		for (auto& s : all)
			CHECK(s->references == 1); // only the tree still holds it
	}
	CHECK(found > steps && asked_tree > 0 && asked_tree * 2 < steps);
	printf("near_search: %zu searches, %zu objects found, %zu went to the tree\n", steps, found, asked_tree);
}

// --- the boxes of two spaces ---------------------------------------------------------------------------------------
typedef float dReal;
typedef void dNearCallback(void* data, struct dxGeom* o1, struct dxGeom* o2);
struct dxBody {};
enum { GEOM_AABB_BAD = 1 };
#define dIASSERT(x)
#define dAASSERT(x)
#define IS_SPACE(g) ((g)->space)
const dReal dInfinity = FLT_MAX;
static void dSetZero(dReal* a, int n) { while (n--) *a++ = 0; }

struct dxGeom
{
	dReal aabb[6];
	unsigned gflags = GEOM_AABB_BAD, category_bits = ~0u, collide_bits = ~0u;
	dxBody* body = nullptr;
	dxGeom* next = nullptr;
	bool space = false;
	dReal real[6];
	virtual ~dxGeom() {}
	virtual void computeAABB() { memcpy(aabb, real, sizeof aabb); }
	int AABBTest(dxGeom*, dReal*) { return 1; }
	void recomputeAABB() { if (gflags & GEOM_AABB_BAD) { computeAABB(); gflags &= ~GEOM_AABB_BAD; } }
};
struct dxSpace : dxGeom
{
	dxGeom* first = nullptr;
	int count = 0;
	dxSpace() { space = true; }
	void computeAABB() override;
	void collide(void*, dNearCallback*) {}
	void collide2(void* data, dxGeom* geom, dNearCallback* callback); // dxSimpleSpace
};
typedef dxGeom* dGeomID;
#include "ode_part.h"
void dxSpace::collide2(void* data, dxGeom* geom, dNearCallback* callback)
{
	for (dxGeom* g = first; g; g = g->next)
		g->recomputeAABB();
	geom->recomputeAABB();
	for (dxGeom* g = first; g; g = g->next)
		collideAABBs(g, geom, data, callback);
}
static int dGeomIsSpace(dGeomID g) { return g->space; }
static void dGeomGetAABB(dGeomID g, dReal* box) { g->recomputeAABB(); memcpy(box, g->aabb, 6 * sizeof(dReal)); }
#include "apart_part.h"

static void apart()
{
	size_t left_out = 0, looked = 0, met = 0;
	for (int round = 0; round < 200000; ++round)
	{
		dxSpace spaces[2];
		dxGeom geoms[2][4];
		dxBody bodies[2];
		for (int s = 0; s < 2; ++s)
		{
			spaces[s].count = rnd(0, 1) < 0.02f ? 0 : 1 + int(rnd(0, 3.99f));
			// On a grid now and then, so that boxes touch exactly
			const bool grid = round % 4 == 0;
			const Fvector at = {rnd(-1.5f, 1.5f), rnd(-0.5f, 0.5f), rnd(-1.5f, 1.5f)};
			for (int i = 0; i < spaces[s].count; ++i)
			{
				dxGeom& g = geoms[s][i];
				g.body = &bodies[s];
				const float c[3] = {at.x + rnd(-0.1f, 0.1f), at.y + rnd(-0.5f, 0.5f), at.z + rnd(-0.1f, 0.1f)};
				for (int k = 0; k < 3; ++k)
				{
					const float half = rnd(0.1f, 0.5f);
					g.real[2 * k] = grid ? std::floor(c[k] * 2) / 2 : c[k] - half;
					g.real[2 * k + 1] = grid ? g.real[2 * k] + 0.5f : c[k] + half;
				}
				g.next = spaces[s].first;
				spaces[s].first = &g;
			}
		}
		const bool skip = boxes_apart(&spaces[0], &spaces[1]);
		int calls = 0;
		dSpaceCollide2(&spaces[0], &spaces[1], &calls, [](void* data, dxGeom*, dxGeom*) { ++*(int*)data; });
		if (skip)
			CHECK(calls == 0);
		++(skip ? left_out : looked);
		met += calls != 0;
		CHECK(!boxes_apart(&geoms[0][0], &geoms[1][0])); // two geometries without a space around them: never left out
	}
	CHECK(left_out > 20000 && met > 20000);
	printf("boxes_apart: %zu pairs left out, none of them has two boxes that touch; %zu looked at, %zu of them with such boxes\n", left_out, looked, met);
}

int main()
{
	searches();
	apart();
	printf(failed ? "FAILED\n" : "near_search: all checks passed\n");
	return failed ? 1 : 0;
}
