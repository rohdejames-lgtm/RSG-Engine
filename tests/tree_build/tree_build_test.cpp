// The collision tree of the engine (OPCODE, no leaves, not quantized): the direct builder against the builder
// with the generic tree, byte for byte, and the time of both. Built twice by run.sh: from the sources before
// the change (-DOLD, prints the sums only) and from the sources now.
#include "stdafx.h"
#include "OPC_AABB.cpp"
#include "OPC_Triangle.cpp"
#include "OPC_AABBTree.cpp"
#include "OPC_TreeBuilders.cpp"
#include "OPC_OptimizedTree.cpp"
#include "OPC_Model.cpp"
#include <algorithm>
#include <chrono>
#include <random>
#include <string>

typedef std::mt19937 rng;
static float real(rng& r, float a, float b) { return a + (b - a) * float(r() & 0xffffff) / float(0xffffff); }
static double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct mesh { std::vector<Point> verts; std::vector<udword> tris; udword count() const { return udword(tris.size() / 3); } };

// A node as numbers: the boxes as they are, a child as its index or the triangle, so that two trees at different
// addresses compare
struct plain_node { udword box[6]; uint64_t first, second; };
#ifdef OLD // links of 64 bits, pointers
static uint64_t plain_link(uintptr_t link, const AABBNoLeafNode* nodes, size_t) { return link & 1 ? uint64_t(link) : uint64_t((const AABBNoLeafNode*)link - nodes) << 1; }
#else // links of 32 bits, distances
static uint64_t plain_link(udword link, const AABBNoLeafNode*, size_t self) { return link & 1 ? uint64_t(link) : uint64_t(self) * 2 + link; }
#endif
static std::vector<plain_node> build(const mesh& m, double* took = nullptr)
{
	OPCODECREATE create;
	create.NbTris = m.count(); create.NbVerts = udword(m.verts.size());
	create.Tris = (udword*)m.tris.data(); create.Verts = (Point*)m.verts.data();
	create.Rules = SPLIT_COMPLETE | SPLIT_SPLATTERPOINTS | SPLIT_GEOMCENTER; // as xrCDB.cpp
	create.NoLeaf = true; create.Quantized = false;
	OPCODE_Model model;
	const double t0 = seconds();
	if (!model.Build(create)) { printf("FAILED: no tree\n"); exit(1); }
	if (took) *took = seconds() - t0;
	const AABBNoLeafTree* tree = (const AABBNoLeafTree*)model.GetTree();
	const AABBNoLeafNode* nodes = tree->GetNodes();
	std::vector<plain_node> out(tree->GetNbNodes());
	if (out.size() != m.count() - 1) { printf("FAILED: %zu nodes for %u triangles\n", out.size(), m.count()); exit(1); }
	for (size_t i = 0; i < out.size(); ++i)
	{
		memcpy(out[i].box, &nodes[i].mAABB, sizeof(out[i].box));
		out[i].first = plain_link(nodes[i].mData, nodes, i);
		out[i].second = plain_link(nodes[i].mData2, nodes, i);
	}
	return out;
}
static uint64_t sum(const std::vector<plain_node>& t)
{
	uint64_t h = 1469598103934665603ull;
	const unsigned char* p = (const unsigned char*)t.data();
	for (size_t i = 0, n = t.size() * sizeof(plain_node); i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
	return h;
}

static mesh soup(rng& r, udword verts, udword tris, float size)
{
	mesh m; m.verts.resize(verts); m.tris.resize(size_t(tris) * 3);
	for (Point& p : m.verts) p.Set(real(r, -size, size), real(r, -size * .1f, size * .1f), real(r, -size, size));
	for (udword& i : m.tris) i = r() % verts;
	return m;
}
// Ground as a map has it: a grid with heights, two triangles a cell, in an order that is not the one of the tree
static mesh ground(rng& r, udword side, float cell, bool shuffled)
{
	mesh m; m.verts.resize(size_t(side + 1) * (side + 1));
	for (udword x = 0; x <= side; ++x) for (udword z = 0; z <= side; ++z)
		m.verts[size_t(x) * (side + 1) + z].Set(x * cell - side * cell * .5f, 3 * sinf(x * .05f) + 2 * cosf(z * .031f) + real(r, 0, .2f), z * cell - side * cell * .5f);
	std::vector<udword> order(size_t(side) * side);
	for (size_t i = 0; i < order.size(); ++i) order[i] = udword(i);
	if (shuffled) std::shuffle(order.begin(), order.end(), r);
	for (udword c : order)
	{
		const udword x = c / side, z = c % side, a = x * (side + 1) + z, b = a + 1, d = a + side + 1, e = d + 1;
		for (udword i : {a, b, d, b, e, d}) m.tris.push_back(i);
	}
	return m;
}

int main(int argc, char** argv)
{
	rng r(9);
	std::vector<std::pair<std::string, mesh>> cases;
	const bool time_only = argc > 1 && !strcmp(argv[1], "time");
	if (!time_only)
	{
		for (udword n : {2u, 3u, 4u, 5u, 7u, 16u, 100u, 1000u, 5000u, 70000u}) cases.emplace_back("soup " + std::to_string(n), soup(r, n < 30 ? 9 : n / 2, n, 400));
		for (udword n : {2u, 3u, 9u, 1000u, 40000u})
		{
			mesh m = soup(r, 3, n, 50); for (size_t i = 0; i < m.tris.size(); ++i) m.tris[i] = udword(i % 3);
			cases.emplace_back("all triangles alike " + std::to_string(n), m);
			for (Point& p : m.verts) p.Set(7, -2, 3);
			cases.emplace_back("zero size " + std::to_string(n), m);
		}
		{ mesh m = soup(r, 3000, 20000, 300); for (Point& p : m.verts) p.y = 5; cases.emplace_back("flat", m); }
		{ mesh m = soup(r, 3000, 20000, 300); for (Point& p : m.verts) { p.y = 0; p.z = p.x; } cases.emplace_back("on a line", m); }
		{ mesh m = soup(r, 500, 30000, 300); for (size_t i = 0; i < 20000 * 3; ++i) m.tris[i] = m.tris[i % 3]; cases.emplace_back("two thirds alike", m); }
		{ mesh m = soup(r, 4000, 30000, 1e-20f); cases.emplace_back("tiny numbers", m); }
		{ mesh m = soup(r, 4000, 30000, 3e18f); cases.emplace_back("huge numbers", m); }
		{ mesh m = soup(r, 4000, 30000, 300); for (Point& p : m.verts) { p.x += 5000; p.z -= 4000; } cases.emplace_back("far from the middle", m); }
		cases.emplace_back("ground 150", ground(r, 150, 1.5f, false));
		cases.emplace_back("soup 300000", soup(r, 150000, 300000, 2000)); // above the size from which threads are used
		cases.emplace_back("ground 600 shuffled", ground(r, 600, 1.5f, true)); // 720,000 triangles
	}
	else
	{
		const udword side = argc > 2 ? atoi(argv[2]) : 1400; // 3,920,000 triangles
		cases.emplace_back("ground " + std::to_string(side), ground(r, side, 1.5f, false));
#ifndef OLD
		// Small models, as dynamic objects have them: no threads there, the time of one thread each way
		for (udword n : {40u, 600u, 20000u})
		{
			const mesh m = soup(r, n / 2, n, 5); double t[2] = {0, 0}; const udword rounds = 2000000 / n;
			for (udword i = 0; i < rounds * 2; ++i) { double one; g_cdb_direct_build = i & 1; build(m, &one); t[i & 1] += one; }
			fprintf(stderr, "%u triangles: with the generic tree %.1f us, direct %.1f us\n", n, t[0] / rounds * 1e6, t[1] / rounds * 1e6);
		}
#endif
	}
	int bad = 0;
	for (auto& c : cases)
	{
#ifdef OLD
		printf("%s: %u triangles, sum %016llx\n", c.first.c_str(), c.second.count(), (unsigned long long)sum(build(c.second)));
#else
		double t_old = 0, t_new = 0;
		g_cdb_direct_build = 0; const std::vector<plain_node> before = build(c.second, &t_old);
		g_cdb_direct_build = 1; const std::vector<plain_node> now = build(c.second, &t_new);
		const bool same = before.size() == now.size() && !memcmp(before.data(), now.data(), now.size() * sizeof(plain_node));
		if (time_only || !same) fprintf(stderr, "%s: %u triangles, with the generic tree %.2f s, direct %.2f s%s\n", c.first.c_str(), c.second.count(), t_old, t_new, same ? "" : "  DIFFERENT");
		bad += !same;
		if (!time_only) { const std::vector<plain_node> again = build(c.second); bad += sum(again) != sum(now); } // the same on every run
		printf("%s: %u triangles, sum %016llx\n", c.first.c_str(), c.second.count(), (unsigned long long)sum(now));
#endif
	}
#ifndef OLD
	fprintf(stderr, bad ? "tree_build: FAILED\n" : "tree_build: the direct builder gives the same nodes\n");
#endif
	return bad;
}
