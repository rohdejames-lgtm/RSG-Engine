// The objects of a cooked world as the engine makes them (world_format.h: read_objects, hydrate_objects): every triangle once in
// the tree, in its place, and rays through the tree hit what they hit without it.
// Built and run by run.ps1. objects_test WORLD.wmi PAGES [fault]; with "fault" two boxes are spoilt and the test must fail.
#include "world_format.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
namespace wf = world_format;
extern "C" std::size_t cook_decompress(void* to, std::size_t to_size, const char* from, std::size_t from_size);

static std::size_t unpack(void* to, std::size_t to_size, const void* from, std::size_t from_size)
{
	return cook_decompress(to, to_size, static_cast<const char*>(from), from_size);
}

static void need(bool ok, const std::string& text)
{
	if (ok)
		return;
	std::printf("FAIL %s\n", text.c_str());
	std::exit(1);
}

using V = std::array<float, 3>;
static double hit(const double (&o)[3], const double (&d)[3], const V& a, const V& b, const V& c)
{
	double e1[3], e2[3], t[3], p[3], q[3];
	for (int k = 0; k < 3; ++k)
		e1[k] = double(b[k]) - a[k], e2[k] = double(c[k]) - a[k], t[k] = o[k] - a[k];
	const auto cross = [](double* r, const double* x, const double* y)
	{
		for (int k = 0; k < 3; ++k)
			r[k] = x[(k + 1) % 3] * y[(k + 2) % 3] - x[(k + 2) % 3] * y[(k + 1) % 3];
	};
	const auto dot = [](const double* x, const double* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
	cross(p, d, e2);
	const double det = dot(e1, p);
	if (std::abs(det) < 1e-12)
		return 1e9;
	const double u = dot(t, p) / det;
	cross(q, t, e1);
	const double v = dot(d, q) / det, r = dot(e2, q) / det;
	return u < 0 || v < 0 || u + v > 1 || r <= 0 ? 1e9 : r;
}

int main(int count, char** arguments)
{
	wf::Index index;
	std::string error;
	need(index.open(arguments[1], error) && index.has_objects(), "index: " + error);
	const auto& h = index.header;
	const bool fault = count > 3;
	constexpr std::uint32_t classes = 1 << wf::class_building | 1 << wf::class_prop | 1 << wf::class_line;
	// The fullest pages, and as many others spread over the world
	std::vector<std::uint32_t> order;
	for (std::uint32_t k = 0; k < index.pages.size(); ++k)
		if (index.page_objects[k].count)
			order.push_back(k);
	std::sort(order.begin(), order.end(), [&](auto a, auto b) { return index.page_objects[a].solid_tris > index.page_objects[b].solid_tris; });
	const std::size_t wanted = std::min<std::size_t>(std::atoi(arguments[2]), order.size());
	std::mt19937 random(7);
	std::shuffle(order.begin() + std::ptrdiff_t(wanted / 2), order.end(), random);
	order.resize(wanted);
	wf::Reader reader(index), models(index);
	std::map<std::uint32_t, wf::AssetSolid> known;
	const auto get = [&](std::uint32_t asset) -> const wf::AssetSolid*
	{
		auto [it, fresh] = known.try_emplace(asset);
		if (fresh)
			need(wf::read_asset_solid(index, models, asset, unpack, it->second, error), error);
		return &it->second;
	};
	std::vector<std::uint16_t> materials(index.game_materials.size());
	for (std::size_t i = 0; i < materials.size(); ++i)
		materials[i] = std::uint16_t(i);
	// Whose objects are near a point: the same as from a look at every page
	wf::ObjectOwners owners;
	owners.build(index);
	std::size_t triangles = 0, rays = 0, hits = 0, empty = 0, found_near = 0, over_rim = 0;
	for (int n = 0; n < 2000; ++n)
	{
		const auto& box = index.page_objects[order[std::size_t(n) % order.size()]];
		std::uniform_real_distribution<double> place(-40, 40);
		const double x = (n & 1 ? box.box_min[0] : box.box_max[0]) + place(random), z = (n & 2 ? box.box_min[2] : box.box_max[2]) + place(random);
		const double reach = n % 3 == 0 ? 2 : n % 3 == 1 ? 24 : 256;
		std::vector<std::uint32_t> all, quick;
		for (std::uint32_t k = 0; k < index.pages.size(); ++k)
			if (const auto& p = index.page_objects[k]; p.solid && p.solid_tris && wf::ObjectOwners::distance(p, x, z) <= reach)
				all.push_back(k);
		owners.near_point(index, x, z, reach, [&](std::int32_t px, std::int32_t pz, float)
		{
			quick.push_back(std::uint32_t(pz - h.min_z) * h.pages_x + std::uint32_t(px - h.min_x));
			over_rim += n % 3 == 0 && (px != index.page_of(x) || pz != index.page_of(z));
		});
		std::sort(quick.begin(), quick.end());
		quick.erase(std::unique(quick.begin(), quick.end()), quick.end());
		// A place outside the grid has no ground: nobody asks there
		if (!index.find(index.page_of(x), index.page_of(z)))
			continue;
		need(all == quick, "owners near " + std::to_string(x) + "," + std::to_string(z) + ": " + std::to_string(quick.size()) + " of " + std::to_string(all.size()));
		found_near += all.size();
	}
	need(found_near > 1000 && over_rim > 100, "the places try nothing");
	double slowest = 0;
	for (const auto k : order)
	{
		const auto x = h.min_x + std::int32_t(k % h.pages_x), z = h.min_z + std::int32_t(k / h.pages_x);
		const auto where = "page " + std::to_string(x) + "," + std::to_string(z) + ": ";
		wf::Page page;
		std::vector<wf::Placed> placed;
		std::vector<wf::Instance> raw;
		need(reader.read(x, z, false, page, error) && wf::read_objects(index, page, unpack, placed, error) &&
			page.section(wf::Kind::instances, 0, unpack, raw, error), error);
		for (const auto& o : placed)
			if (o.flags & wf::instance_solid)
				get(o.asset); // so that only the making is timed
		const auto& room = index.page_objects[k];
		constexpr std::uint32_t v0 = 1000, t0 = 5000;
		std::vector<V> verts(room.solid_vertices);
		std::vector<wf::CollisionTri> tris(room.solid_tris);
		std::vector<wf::CollisionNode> nodes;
		const wf::ObjectTarget target{verts.data(), tris.data(), v0, t0, room.solid_vertices, room.solid_tris,
			{double(page.header.origin[0]), double(page.header.origin[1]), double(page.header.origin[2])}};
		const auto begin = std::chrono::steady_clock::now();
		need(wf::hydrate_objects(page, placed, classes, unpack, get, materials.data(), 3, target, nodes, error), error);
		slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
		// In its place, by the formula of WORLD_FORMAT.md
		std::size_t at = 0, expected = 0;
		for (const auto& o : raw)
		{
			if (!(o.flags & 2) || (o.flags >> 8 & 3) == 2)
				continue;
			const auto& solid = *get(o.asset);
			if (solid.tris.empty())
				continue;
			for (const auto& v : solid.verts)
			{
				const float* q = o.rotation;
				double c[3];
				for (int a = 0; a < 3; ++a)
				{
					const int b = (a + 1) % 3, d = (a + 2) % 3;
					c[a] = double(q[b]) * v[d] - double(q[d]) * v[b] + double(q[3]) * v[a];
				}
				for (int a = 0; a < 3; ++a, at += a == 3)
				{
					const int b = (a + 1) % 3, d = (a + 2) % 3;
					const double r = v[a] + 2 * (double(q[b]) * c[d] - double(q[d]) * c[b]);
					need((o.flags & 5) || std::abs(o.scale * r + o.position[a] + page.header.origin[a] - verts[at][a]) < .01,
						where + "a vertex is not in its place");
				}
			}
			expected += solid.tris.size();
		}
		// The engine loads, keeps and waits by this box
		for (std::size_t i = 0; i < at; ++i)
			for (int a = 0; a < 3; ++a)
			{
				const double v = double(verts[i][a]) - (fault && count > 4 && i == at / 2 ? 500 : 0);
				need(v > room.box_min[a] - .1 && v < room.box_max[a] + .1, where + "a vertex is outside the box of the page's objects");
			}
		if (!expected)
		{
			need(nodes.empty(), where + "nodes without triangles");
			++empty;
			continue;
		}
		need(nodes.size() == std::max<std::size_t>(expected - 1, 1), where + "node count");
		std::vector<std::uint8_t> seen(expected);
		for (std::size_t i = 0; i < nodes.size(); ++i)
			for (const auto link : {nodes[i].pos, nodes[i].neg})
				if (link & 1)
				{
					need((link >> 1) >= t0 && (link >> 1) < t0 + expected, where + "leaf outside");
					++seen[(link >> 1) - t0];
				}
				else
					need(link && i + link / 2 < nodes.size(), where + "link outside");
		for (const auto s : seen)
			need(s == 1 || expected == 1, where + "a triangle is not in the tree once");
		if (fault)
			for (int a = 0; a < 3; ++a)
				nodes[nodes.size() / 2].extents[a] = nodes[1 % nodes.size()].extents[a] = 0;
		triangles += expected;
		std::uniform_int_distribution<std::size_t> any(0, expected - 1);
		std::normal_distribution<double> bell;
		for (int n = 0; n < (expected > 100000 ? 40 : 200); ++n, ++rays)
		{
			const auto& aim = tris[any(random)];
			double o[3], d[3], length = 0;
			for (int a = 0; a < 3; ++a)
				d[a] = bell(random), length += d[a] * d[a];
			for (int a = 0; a < 3; ++a)
			{
				d[a] /= std::sqrt(length);
				o[a] = (double(verts[aim.verts[0] - v0][a]) + verts[aim.verts[1] - v0][a] + verts[aim.verts[2] - v0][a]) / 3 - d[a] * 20;
			}
			double all = 1e9, tree = 1e9;
			const auto test = [&](const wf::CollisionTri& t) { return hit(o, d, verts[t.verts[0] - v0], verts[t.verts[1] - v0], verts[t.verts[2] - v0]); };
			for (std::size_t i = 0; i < expected; ++i)
				all = std::min(all, test(tris[i]));
			std::vector<std::size_t> stack{0};
			while (!stack.empty())
			{
				const auto i = stack.back();
				stack.pop_back();
				double low = 0, high = 1e9;
				for (int a = 0; a < 3; ++a)
				{
					const double l = (nodes[i].center[a] - nodes[i].extents[a] - o[a]) / d[a], r = (nodes[i].center[a] + nodes[i].extents[a] - o[a]) / d[a];
					low = std::max(low, std::min(l, r));
					high = std::min(high, std::max(l, r));
				}
				if (low > high)
					continue;
				for (const auto link : {nodes[i].pos, nodes[i].neg})
					if (link & 1)
						tree = std::min(tree, test(tris[(link >> 1) - t0]));
					else
						stack.push_back(i + link / 2);
			}
			need(all == tree, where + "a ray hits " + std::to_string(all) + " without the tree, " + std::to_string(tree) + " with it");
			hits += all < 1e9;
		}
	}
	need(hits > rays / 2, "the rays hit nothing");
	std::printf("objects: pages=%zu without_solid=%zu triangles=%zu rays=%zu hits=%zu slowest_page_ms=%.1f result=PASS\n", order.size(), empty, triangles, rays, hits, slowest);
}
