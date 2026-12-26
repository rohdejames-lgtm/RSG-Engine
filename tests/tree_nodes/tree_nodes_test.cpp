// The collision tree with links of 32 bits: every way to ask it, printed as sums. run.sh builds this file with the
// sources before the change (-DOLD) and with those of now; both must print the same.
//   test                 the answers
//   test time [PLACE]    nanoseconds per question; PLACE: where the nodes begin in a cache line (0, 16, 32, 48)
#include "stdafx.h"
#include "xrCDB.h"
#include "frustum.h"
#include <algorithm>
#include <chrono>
#include <random>
#include <string>
namespace Opcode
{
#include "OPC_TreeBuilders.h"
}
unsigned g_place = 16;
using namespace Opcode;

typedef std::mt19937 rng;
static float real(rng& r, float a, float b) { return a + (b - a) * float(r() & 0xffffff) / float(0xffffff); }
static double ns() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

struct hash
{
	uint64_t h = 1469598103934665603ull, hits = 0;
	void bytes(const void* p, size_t n) { for (size_t i = 0; i < n; ++i) h = (h ^ ((const unsigned char*)p)[i]) * 1099511628211ull; }
	void results(CDB::COLLIDER& C) { const int n = C.r_count(); bytes(&n, 4); hits += n; if (n) for (CDB::RESULT& R : C.r_vec()) { bytes(R.verts, 36); bytes(&R.dummy, 4); bytes(&R.id, 4); bytes(&R.range, 12); } }
	void list(std::vector<u32> l, bool sorted = false) { if (sorted) std::sort(l.begin(), l.end()); const u32 n = u32(l.size()); bytes(&n, 4); bytes(l.data(), n * 4); hits += n; }
};

struct mesh { std::vector<Fvector> verts; std::vector<CDB::TRI> tris; float size; void tri(u32 a, u32 b, u32 c) { CDB::TRI t; memset((void*)&t, 0, sizeof(t)); t.verts[0] = a; t.verts[1] = b; t.verts[2] = c; t.dummy = u32(tris.size() * 2654435761u); tris.push_back(t); } };
static mesh soup(rng& r, u32 n, float size, float tri_size)
{
	mesh m; m.size = size;
	for (u32 i = 0; i < n; ++i)
	{
		const float x = real(r, -size, size), y = real(r, -size, size) * .3f, z = real(r, -size, size);
		for (int k = 0; k < 3; ++k) m.verts.push_back(Fvector().set(x + real(r, -tri_size, tri_size), y + real(r, -tri_size, tri_size), z + real(r, -tri_size, tri_size)));
		m.tri(i * 3, i * 3 + 1, i * 3 + 2);
	}
	return m;
}
// ground with boxes on it, as a level is
static mesh level(rng& r, u32 side, float cell)
{
	mesh m; m.size = side * cell * .5f;
	for (u32 x = 0; x <= side; ++x) for (u32 z = 0; z <= side; ++z) m.verts.push_back(Fvector().set(x * cell - m.size, 3 * sinf(x * .05f) + 2 * cosf(z * .031f) + real(r, 0, .2f), z * cell - m.size));
	for (u32 x = 0; x < side; ++x) for (u32 z = 0; z < side; ++z) { const u32 a = x * (side + 1) + z, b = a + 1, d = a + side + 1, e = d + 1; m.tri(a, b, d); m.tri(b, e, d); }
	for (u32 i = 0; i < side * side / 12; ++i)
	{
		const u32 v = u32(m.verts.size()); const Fvector c = Fvector().set(real(r, -m.size, m.size), real(r, 0, 6), real(r, -m.size, m.size)), e = Fvector().set(real(r, .1f, 3), real(r, .1f, 4), real(r, .1f, 3));
		for (int k = 0; k < 8; ++k) m.verts.push_back(Fvector().set(c.x + (k & 1 ? e.x : -e.x), c.y + (k & 2 ? e.y : -e.y), c.z + (k & 4 ? e.z : -e.z)));
		static const int f[12][3] = {{0,1,2},{1,3,2},{4,6,5},{5,6,7},{0,4,1},{1,4,5},{2,3,6},{3,7,6},{0,2,4},{2,6,4},{1,5,3},{3,5,7}};
		for (auto& t : f) m.tri(v + t[0], v + t[1], v + t[2]);
	}
	return m;
}

static Fvector place(rng& r, const mesh& m) { return Fvector().set(real(r, -m.size, m.size), real(r, -2, 9), real(r, -m.size, m.size)); }
static Fvector direction(rng& r, float up = 1) { Fvector d; do d.set(real(r, -1, 1), real(r, -up, up), real(r, -1, 1)); while (d.magnitude() < .1f); return d.mul(1 / d.magnitude()); }
static CFrustum view(const Fvector& eye, const Fvector& look, float half, float range)
{
	CFrustum F; Fvector right, up; right.crossproduct(Fvector().set(.01f, 1, 0), look); right.mul(1 / right.magnitude()); up.crossproduct(look, right);
	auto side = [&](const Fvector& a, float s) { CFrustum::plane& P = F.planes[F.p_count++]; for (int i = 0; i < 3; ++i) P.n[i] = a[i] * s * cosf(half) - look[i] * sinf(half); P.d = -P.n.dotproduct(eye); };
	side(right, 1); side(right, -1); side(up, 1); side(up, -1);
	CFrustum::plane& P = F.planes[F.p_count++]; P.n = look; P.d = -look.dotproduct(eye) - range;
	return F;
}
static bool opaque(const CDB::TRI& t) { return t.dummy & 0x100; }

static void ask_engine(const char* name, const mesh& m, rng& r, u32 rounds)
{
	CDB::MODEL M; M.build((Fvector*)m.verts.data(), int(m.verts.size()), (CDB::TRI*)m.tris.data(), int(m.tris.size()));
	CDB::COLLIDER C; hash ray, sight, box, frustum, obb;
	for (u32 i = 0; i < rounds; ++i)
	{
		Fvector at = place(r, m), dir = direction(r, i & 1 ? 1.f : .1f);
		if (i % 16 == 0) dir.set(0, i & 16 ? 1.f : -1.f, 0); // along an axis: divides by zero
		for (u32 mode = 0; mode < 8; ++mode) { CPU::ID.feature = i % 5 ? 1 : 0; C.ray_options(mode); C.ray_query(&M, at, dir, mode ? 200 : 15); ray.results(C); }
		CPU::ID.feature = 1;
		C.ray_options(i & 1 ? CDB::OPT_CULL : 0); C.ray_query_sight(&M, at, dir, 300, opaque); sight.results(C);
		const Fvector e = Fvector().set(real(r, .05f, 6), real(r, .05f, 4), real(r, .05f, 6));
		for (u32 mode : {0, int(CDB::OPT_ONLYFIRST), int(CDB::OPT_FULL_TEST)}) { C.box_options(mode); C.box_query(&M, at, e); box.results(C); }
		for (u32 mode : {0, int(CDB::OPT_ONLYFIRST), int(CDB::OPT_FULL_TEST)}) { C.frustum_options(mode); C.frustum_query(&M, view(at, dir, real(r, .1f, .7f), real(r, 2, 60))); frustum.results(C); }
		C.box_options(0); C.obb_query(&M, Fobb{at, e.x}); obb.results(C);
	}
	const std::pair<const char*, hash*> all[] = {{"ray", &ray}, {"sight", &sight}, {"box", &box}, {"frustum", &frustum}, {"obb", &obb}};
	for (auto& a : all) printf("%s, %zu triangles, %s: %llu hits, sum %016llx\n", name, m.tris.size(), a.first, (unsigned long long)a.second->hits, (unsigned long long)a.second->h);
	CHECK(ray.hits && box.hits && frustum.hits && obb.hits && sight.hits);
}

// The colliders of OPCODE on its four kinds of tree. The game does not use them, but they read the same nodes
struct opcode_model
{
	std::vector<u32> index; OPCODE_Model model;
	opcode_model(const mesh& m, bool no_leaf, bool quantized)
	{
		for (auto& t : m.tris) for (u32 v : t.verts) index.push_back(v);
		OPCODECREATE c; c.NbTris = u32(m.tris.size()); c.NbVerts = u32(m.verts.size()); c.Tris = index.data(); c.Verts = (Point*)m.verts.data();
		c.Rules = SPLIT_COMPLETE | SPLIT_SPLATTERPOINTS | SPLIT_GEOMCENTER; c.NoLeaf = no_leaf; c.Quantized = quantized;
		CHECK(model.Build(c));
	}
};
static void ask_opcode(const char* name, const mesh& m, const mesh& other, u32 seed, u32 rounds)
{
	uint64_t plain[6] = {};
	const char* what[6] = {"ray", "ball", "box", "turned box", "planes", "two trees"};
	for (int kind = 0; kind < 4; ++kind)
	{
		const bool no_leaf = kind & 1, quantized = kind & 2;
#ifdef OLD
		if (quantized) continue; // its boxes were written as floats into 16-bit fields: never worked, never used
#endif
		opcode_model M(m, no_leaf, quantized), O(other, no_leaf, quantized); rng r(seed); hash h[6], sorted[6];
		auto add = [&](int k, const std::vector<u32>& l) { h[k].list(l); sorted[k].list(l, true); };
		const IndexedTriangle* faces = (const IndexedTriangle*)M.index.data(); const Point* verts = (const Point*)m.verts.data();
		auto touched = [&](const VolumeCache& c) { return std::vector<u32>(c.TouchedPrimitives.GetEntries(), c.TouchedPrimitives.GetEntries() + c.TouchedPrimitives.GetNbEntries()); };
		for (u32 i = 0; i < rounds; ++i)
		{
			const Fvector at = place(r, m), dir = direction(r), e = Fvector().set(real(r, .1f, 6), real(r, .1f, 4), real(r, .1f, 6));
			const Point P(at.x, at.y, at.z), D(dir.x, dir.y, dir.z), E(e.x, e.y, e.z);
			{
				RayCollider c; CollisionFaces f; c.SetFirstContact(false); c.SetTemporalCoherence(false); c.SetPointers(faces, verts); c.SetDestination(&f); c.SetCulling(false); c.SetMaxDist(i & 1 ? 100.f : flt_max);
				c.Collide(Ray(P, D), &M.model); std::vector<u32> l; for (udword k = 0; k < f.GetNbFaces(); ++k) l.push_back(f.GetFaces()[k].mFaceID); add(0, l);
			}
			{ SphereCollider c; SphereCache cache; c.SetFirstContact(false); c.SetTemporalCoherence(false); c.SetPointers(faces, verts); c.Collide(cache, Sphere(P, e.x), &M.model); add(1, touched(cache)); }
			{ AABBCollider c; AABBCache cache; CollisionAABB b; b.mCenter = P; b.mExtents = E; c.SetFirstContact(false); c.SetTemporalCoherence(false); c.SetPointers(faces, verts); c.Collide(cache, b, &M.model); add(2, touched(cache)); }
			{
				Matrix3x3 rot; rot.Identity(); const float s = sinf(at.x), co = cosf(at.x); rot.m[0][0] = co; rot.m[0][2] = s; rot.m[2][0] = -s; rot.m[2][2] = co;
				OBBCollider c; OBBCache cache; c.SetFirstContact(false); c.SetTemporalCoherence(false); c.SetPointers(faces, verts); c.Collide(cache, OBB(P, E, rot), &M.model); add(3, touched(cache));
			}
			{
				const CFrustum F = view(at, dir, .3f, 20); Plane planes[5]; for (int k = 0; k < 5; ++k) { planes[k].n = Point(F.planes[k].n.x, F.planes[k].n.y, F.planes[k].n.z); planes[k].d = F.planes[k].d; }
				PlanesCollider c; PlanesCache cache; c.SetFirstContact(false); c.SetTemporalCoherence(false); c.SetPointers(faces, verts); c.Collide(cache, planes, 5, &M.model); add(4, touched(cache));
			}
			if (i % 8 == 0)
			{
				Matrix4x4 w0, w1; memset((void*)&w0, 0, sizeof(w0)); for (int k = 0; k < 4; ++k) w0.m[k][k] = 1; w1 = w0; w1.SetTrans(P);
				AABBTreeCollider c; BVTCache cache; cache.Model0 = &M.model; cache.Model1 = &O.model; c.SetFirstContact(false); c.SetTemporalCoherence(false);
				c.SetPointers0(faces, verts); c.SetPointers1((const IndexedTriangle*)O.index.data(), (const Point*)other.verts.data());
				c.Collide(cache, &w0, &w1); std::vector<u32> l; for (udword k = 0; k < c.GetNbPairs(); ++k) l.push_back(c.GetPairs()[k].id0 * 100000 + c.GetPairs()[k].id1); add(5, l);
			}
		}
		for (int k = 0; k < 6; ++k)
		{
			if (!quantized) printf("%s, OPCODE %s, %s: %llu hits, sum %016llx\n", name, no_leaf ? "no leaves" : "leaves", what[k], (unsigned long long)h[k].hits, (unsigned long long)h[k].h);
			else if (sorted[k].h != plain[k]) fprintf(stderr, "%s, quantized %s, %s: %llu hits, not those of the plain tree\n", name, no_leaf ? "no leaves" : "leaves", what[k], (unsigned long long)sorted[k].hits), exit(1);
			if (!kind) plain[k] = sorted[k].h; else if (!quantized) CHECK(sorted[k].h == plain[k]);
			CHECK(h[k].hits);
		}
	}
}

static void time_it(rng& r)
{
	static const u32 sides[] = {30, 220, 1000};
	for (u32 side : sides)
	{
		const mesh m = level(r, side, 1.5f);
		CDB::MODEL M; M.build((Fvector*)m.verts.data(), int(m.verts.size()), (CDB::TRI*)m.tris.data(), int(m.tris.size()));
		const u32 n = side < 500 ? 2000 : 20000; // on the large one more questions than the caches hold
		std::vector<Fvector> at(n), dir(n); std::vector<CFrustum> F(n);
		for (u32 i = 0; i < n; ++i) { at[i] = place(r, m); dir[i] = direction(r, .15f); F[i] = view(at[i], dir[i], .5f, 25); }
		CDB::COLLIDER C; uint64_t hits = 0;
		auto run = [&](const char* what, auto ask)
		{
			double best = 1e30; for (int t = 0; t < (side < 500 ? 40 : 4); ++t) { const double t0 = ns(); for (u32 i = 0; i < n; ++i) { ask(i); hits += C.r_count(); } best = std::min(best, (ns() - t0) / n); }
			printf("%zu,%s %.1f\n", m.tris.size(), what, best);
		};
		C.ray_options(CDB::OPT_ONLYNEAREST); run("ray_nearest", [&](u32 i) { C.ray_query(&M, at[i], dir[i], 100); });
		C.ray_options(CDB::OPT_ONLYFIRST); run("ray_first", [&](u32 i) { C.ray_query(&M, at[i], dir[i], 100); });
		C.ray_options(0); run("ray_all", [&](u32 i) { C.ray_query(&M, at[i], dir[i], 100); });
		run("sight", [&](u32 i) { C.ray_query_sight(&M, at[i], dir[i], 100, opaque); });
		C.box_options(0); run("box", [&](u32 i) { C.box_query(&M, at[i], Fvector().set(.5f, 1, .5f)); });
		C.frustum_options(0); run("frustum", [&](u32 i) { if (i < n / 10) C.frustum_query(&M, F[i]); });
		fprintf(stderr, "%llu hits\n", (unsigned long long)hits);
	}
}

int main(int argc, char** argv)
{
	rng r(11);
	if (argc > 1) { if (argc > 2) g_place = atoi(argv[2]); time_it(r); return 0; }
#ifndef OLD
	CHECK(sizeof(AABBNoLeafNode) == 32);
#endif
	for (u32 n : {2u, 3u, 5u, 40u, 1000u, 20000u}) ask_engine("soup", soup(r, n, n < 100 ? 4.f : 40.f, n < 100 ? 3.f : 1.5f), r, 3000);
	ask_engine("level", level(r, 60, 1.5f), r, 3000);
	ask_engine("level", level(r, 400, 1.5f), r, 3000); // built on several threads
	ask_opcode("soup", soup(r, 3000, 20, 1.2f), soup(r, 300, 5, 1), 5, 800);
	ask_opcode("level", level(r, 40, 1.5f), soup(r, 200, 5, 1), 6, 800);
	return 0;
}
