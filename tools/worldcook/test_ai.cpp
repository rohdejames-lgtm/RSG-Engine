// The AI map of a cooked world through the engine's own reader, world_ai.h. Built and run by test_ai.py:
//   test_ai world.wmi [fault]     fault: free, rim, link, edge, cost, height: one thing is broken after reading, so the test must fail
// Every page is read and expanded; nothing of the cooker's Python is used. Nonzero exit and a line on the first fault.
#include "world_ai.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numeric>
#include <random>
#include <set>
namespace wf = world_format;
namespace ai = world_ai;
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

static std::uint16_t pack_plane(float x, float y, float z) // stands for pvCompress
{
	const float w = 126.f / (std::fabs(x) + y + std::fabs(z));
	int a = int(std::fabs(x) * w), b = int(y * w);
	if (a >= 64)
		a = 127 - a, b = 127 - b;
	return std::uint16_t((x < 0 ? 0x8000 : 0) | (z < 0 ? 0x2000 : 0) | a << 7 | b);
}

static void test_ids()
{
	for (int px = -128; px < 128; ++px)
		for (int pz = -128; pz < 128; ++pz)
			for (std::uint32_t c = (px * 31 + pz * 7) & 63; c < ai::tile_cells; c += px % 16 || pz % 16 ? 1571 : 1)
			{
				const auto id = ai::make_id(px, pz, c);
				double x, z;
				ai::ground_place(id, x, z);
				need(id != ai::none && ai::is_ground(id) && ai::page_x(id) == px && ai::page_z(id) == pz && ai::local(id) == c, "id parts");
				need(ai::ground_id(x, z) == id && ai::ground_id(float(x), float(z)) == id, "id to position and back");
				const auto number = ai::cell_number(id);
				need(number / ai::row_length == std::uint32_t(px + 128) * 181 + c / 181 && number % ai::row_length == std::uint32_t(pz + 128) * 181 + c % 181, "cell number");
			}
	need(ai::cell_number(ai::make_id(127, 127, ai::tile_cells - 1)) == 2147024895u, "largest cell number");
	std::mt19937 random(1);
	std::uniform_real_distribution<float> place(-16384, 16383.99f), near_edge(-0.01f, 0.01f);
	for (int i = 0; i < 2000000; ++i)
	{
		float x = place(random), z = place(random);
		if (i & 1)
			x = std::floor(x / 128) * 128 + near_edge(random);
		if (x < -16384)
			continue;
		double cx, cz;
		ai::ground_place(ai::ground_id(x, z), cx, cz);
		need(std::fabs(cx - x) <= ai::cell_size / 2 + 1e-9 && std::fabs(cz - z) <= ai::cell_size / 2 + 1e-9, "the cell of a place does not hold it");
	}
	need(ai::ground_id(16384, 0) == ai::none && ai::ground_id(0, -16384.01) == ai::none && ai::ground_id(NAN, 0) == ai::none && !ai::is_ground(ai::none) &&
		ai::make_id(128, 0, 0) == ai::none && ai::make_id(0, 0, ai::tile_cells) == ai::none, "places outside");
}

static void test_damage(const std::vector<std::uint8_t>& bytes)
{
	std::string error;
	ai::Tile t;
	need(t.parse({}, error) && t.header.kind == ai::TileKind::absent && !t.free(0) && !t.leads_out(0, 0), "a page without a tile");
	const auto refused = [&](std::size_t at, std::uint8_t flip, std::size_t cut)
	{
		auto b = bytes;
		b[at] ^= flip;
		b.resize(b.size() - cut);
		return !t.parse(b, error) && !t.free(0);
	};
	need(refused(0, 2, 0) && refused(1, 2, 0) && refused(2, 1, 0) && refused(4, 1, 0) && refused(0, 0, 1), "a damaged tile is taken");
	if (bytes.size() > sizeof(ai::TileHeader))
		need(refused(16 + 100, 1, 0) && refused(16 + 4095, 128, 0) && refused(16 + 4096 + 91, 1, 0), "damaged bits are taken");
}

struct Rim // what stays of a page for its neighbours
{
	std::uint32_t link[4][181], id[4][181]; // id: none where no node is
	std::uint8_t region[4][181];
};

int main(int count, char** arguments)
{
	const std::string fault = count > 2 ? arguments[2] : "";
	wf::Index index;
	ai::World world;
	std::string error;
	need(index.open(arguments[1], error) && world.open(arguments[1], error), error);
	if (!world.present())
	{
		std::printf("ai: none result=PASS\n");
		return 0;
	}
	test_ids();
	const auto& h = index.header;
	const ai::HeightRange range{h.box_min[1], h.box_max[1] - h.box_min[1]};
	if (fault == "edge")
		world.edges[world.edges.size() / 2].cell ^= 1;
	if (fault == "cost")
		++world.edges[world.edges.size() / 2].cost;
	if (fault == "height")
		world.heights[world.heights.size() / 2] += 3;

	wf::Reader reader(index);
	std::vector<Rim> rims(index.pages.size());
	std::vector<ai::Node> nodes(ai::slot_nodes);
	static std::uint8_t number[ai::slot_nodes];
	std::vector<std::uint16_t> materials(index.materials.size());
	std::mt19937 random(2);
	std::size_t total = 0, open = 0, absent = 0, links = 0, crossing = 0, unlisted = 0, damaged = 0;
	bool planted = fault.empty() || fault == "edge" || fault == "cost" || fault == "height";
	for (std::uint32_t k = 0; k < index.pages.size(); ++k)
	{
		const auto x = h.min_x + std::int32_t(k % h.pages_x), z = h.min_z + std::int32_t(k / h.pages_x);
		const auto where = " page " + std::to_string(x) + "," + std::to_string(z);
		wf::Page page;
		std::vector<std::uint8_t> bytes;
		std::vector<float> heights;
		need(reader.read(x, z, false, page, error) && page.section(wf::Kind::ai_tile, 0, unpack, bytes, error) &&
			page.section(wf::Kind::heights, 0, unpack, heights, error), error);
		ai::Tile tile;
		need(tile.parse(bytes, error), error + where);
		if (!bytes.empty() && (bytes.size() > 16 ? damaged < 3 : !damaged))
			test_damage(bytes), ++damaged;
		if (!planted && tile.header.kind == ai::TileKind::ground && k > index.pages.size() / 2)
		{
			if (fault == "free")
				tile.free_bits[100] ^= 1, planted = true;
			for (std::uint32_t a = 0; fault == "rim" && k % h.pages_x && a < 181 && !planted; ++a)
				if (tile.leads_out(0, a))
					tile.edge_bits[a >> 3] ^= 1 << (a & 7), planted = true;
		}
		// The stored cells follow from the heights, and the height is that of the solid ground.
		const ai::Ground ground{heights.data(), h.quads, float(h.quad_size), page.header.origin[1] * 1.f};
		for (std::uint32_t c = 0; c < ai::tile_cells; ++c)
			need(tile.free(c) == ai::walkable(ground.at(c), world.info.max_gradient), "cell " + std::to_string(c) + " does not follow from the heights," + where);
		wf::Collision solid;
		need(wf::hydrate_collision(index, page, unpack, materials.data(), 0, solid, error), error);
		for (int i = 0; i < 8; ++i)
		{
			const auto c = std::uint32_t(random() % ai::tile_cells);
			double wx, wz;
			ai::ground_place(ai::make_id(x, z, c), wx, wz);
			wx -= x * 128.0, wz -= z * 128.0;
			bool found = false;
			for (const auto& t : solid.tris)
			{
				const auto &a = solid.verts[t.verts[0]], &b = solid.verts[t.verts[1]], &d = solid.verts[t.verts[2]];
				const double e0x = b[0] - a[0], e0z = b[2] - a[2], e1x = d[0] - a[0], e1z = d[2] - a[2], det = e0x * e1z - e0z * e1x;
				const double u = ((wx - a[0]) * e1z - (wz - a[2]) * e1x) / det, v = ((wz - a[2]) * e0x - (wx - a[0]) * e0z) / det;
				if (u < -1e-9 || v < -1e-9 || u + v > 1 + 1e-9)
					continue;
				found = true;
				need(std::fabs(page.header.origin[1] + a[1] + u * (b[1] - a[1]) + v * (d[1] - a[1]) - ground.at(c).y) < 1e-3, "a node is not on the solid ground," + where);
			}
			need(found, "no ground under a node," + where);
		}
		// Nodes: links inside the page go both ways and lead to the next cell.
		ai::expand_tile(tile, x, z, ground, range, pack_plane, nodes.data());
		if (!planted && fault == "link" && tile.free(90 * 181 + 90) && nodes[90 * 181 + 90].link[1] != ai::none)
			nodes[90 * 181 + 90].link[1] = ai::none, planted = true;
		const auto regions = ai::find_regions(tile, number);
		std::vector<std::uint32_t> root(ai::tile_cells);
		std::iota(root.begin(), root.end(), 0);
		const auto top = [&](std::uint32_t c) { while (root[c] != c) c = root[c] = root[root[c]]; return c; };
		auto& rim = rims[k];
		for (std::uint32_t c = 0; c < ai::slot_nodes; ++c)
		{
			const auto& n = nodes[c];
			const auto id = ai::make_id(x, z, c);
			need((n.xz == ai::none) == !tile.free(c), "free cell without node," + where);
			if (n.xz == ai::none)
			{
				for (const auto link : n.link)
					need(link == ai::none, "an empty node has a link," + where);
				continue;
			}
			++total;
			need(n.xz == ai::cell_number(id) && std::fabs(range.low + n.y / 65535.0 * range.size - ground.at(c).y) <= range.size / 65535.0, "node place," + where);
			for (std::uint32_t side = 0; side < 4; ++side)
			{
				const auto to = n.link[side];
				if (to == ai::none)
					continue;
				++links;
				need(ai::cell_number(to) == n.xz + ai::side_x(side) * std::int32_t(ai::row_length) + ai::side_z(side), "a link does not lead to the next cell," + where);
				if (ai::page_x(to) != x || ai::page_z(to) != z)
					continue;
				need(nodes[ai::local(to)].xz != ai::none && nodes[ai::local(to)].link[ai::opposite(side)] == id, "a one-way link," + where);
				root[top(c)] = top(ai::local(to));
			}
		}
		for (std::uint32_t side = 0; side < 4; ++side)
			for (std::uint32_t a = 0; a < 181; ++a)
			{
				const auto c = ai::rim_cell(side, a);
				rim.link[side][a] = nodes[c].link[side];
				rim.id[side][a] = nodes[c].xz == ai::none ? ai::none : ai::make_id(x, z, c);
				rim.region[side][a] = number[c];
			}
		// Regions: the parts that the links make, and the ones in the index.
		std::map<std::uint32_t, std::uint8_t> parts;
		std::set<std::uint8_t> used;
		for (std::uint32_t c = 0; c < ai::tile_cells; ++c)
			if (tile.free(c))
			{
				const auto [at, fresh] = parts.try_emplace(top(c), number[c]);
				need(at->second == number[c], "a region is not in one piece," + where);
				need(!fresh || number[c] == ai::no_region || used.insert(number[c]).second, "two parts share a region," + where);
				unlisted += number[c] == ai::no_region;
			}
		const auto* entry = world.tile(x, z);
		need(entry && entry->kind == tile.header.kind && entry->free_cells == tile.header.free_cells && used.size() == regions.size() &&
			world.region_count(*entry) == regions.size() && (used.size() == parts.size() || used.size() == 255), "tile entry," + where);
		for (std::size_t r = 0; r < regions.size(); ++r)
		{
			const auto& stored = world.regions[entry->first_region + r];
			need(stored.cells == regions[r].cells && stored.centre == regions[r].centre && number[stored.centre] == r &&
				world.page_of_region(entry->first_region + std::uint32_t(r)) == k, "region," + where);
		}
		open += tile.header.kind == ai::TileKind::open;
		absent += tile.header.kind == ai::TileKind::absent;
		need(world.known(ai::make_id(x, z, 0)) == (tile.header.kind != ai::TileKind::absent), "known," + where);
		// Heights kept in memory: exact to half a step where they are stored.
		const auto step = world.info.height_step, every = h.quads * step / 128;
		for (std::uint32_t i = 0; i * step <= 128; ++i)
			for (std::uint32_t j = 0; j * step <= 128; ++j)
				need(std::fabs(world.height(x * 128.0 + i * step, z * 128.0 + j * step) - (page.header.origin[1] + heights[i * every * (h.quads + 1) + j * every])) <=
					world.info.height_unit / 2 + 1e-4, "coarse height," + where);
	}
	need(planted, "the fault found no place");

	// Over the page edges: a link there exactly when both cells are free, both ways; and the tile graph says the same.
	std::map<std::pair<std::uint32_t, std::uint32_t>, int> touching; // and the length of the widest gap between the two
	for (std::uint32_t k = 0; k < rims.size(); ++k)
		for (std::uint32_t side = 0; side < 4; ++side)
		{
			const auto i = std::int32_t(k % h.pages_x) + ai::side_x(side), j = std::int32_t(k / h.pages_x) + ai::side_z(side);
			if (i < 0 || j < 0 || i >= std::int32_t(h.pages_x) || j >= std::int32_t(h.pages_z))
				continue;
			const auto other = std::uint32_t(j) * h.pages_x + i;
			const auto back = ai::opposite(side);
			int length = 0;
			std::pair<std::uint32_t, std::uint32_t> last{ai::none, ai::none};
			for (std::uint32_t a = 0; a < 181; ++a)
			{
				const auto here = rims[k].id[side][a], there = rims[other].id[back][a];
				const bool both = here != ai::none && there != ai::none;
				need(rims[k].link[side][a] == (both ? there : ai::none), "link over the edge of page " + std::to_string(k) + " side " + std::to_string(side) + " at " + std::to_string(a));
				crossing += both;
				std::pair<std::uint32_t, std::uint32_t> pair{ai::none, ai::none};
				if (both && rims[k].region[side][a] != ai::no_region && rims[other].region[back][a] != ai::no_region)
					pair = {world.tiles[k].first_region + rims[k].region[side][a], world.tiles[other].first_region + rims[other].region[back][a]};
				length = pair == last ? length + 1 : 1;
				last = pair;
				if (pair.first != ai::none)
					touching[pair] = (std::max)(touching[pair], length);
			}
		}
	need(touching.size() == world.edges.size(), "the tile graph has " + std::to_string(world.edges.size()) + " edges, the tiles " + std::to_string(touching.size()));
	for (std::uint32_t r = 0; r + 1 < world.regions.size(); ++r)
		for (std::uint32_t e = world.regions[r].first_edge; e < world.regions[r + 1].first_edge; ++e)
		{
			const auto& edge = world.edges[e];
			const auto text = "edge " + std::to_string(e);
			need(touching.count({r, edge.to}) == 1, text + ": these regions do not touch");
			const auto page = std::uint32_t(world.page_of_region(r)), other = std::uint32_t(world.page_of_region(edge.to));
			const std::uint32_t side = other == page + 1 ? 2 : page == other + 1 ? 0 : other > page ? 1 : 3, along = side & 1 ? edge.cell / 181 : edge.cell % 181;
			need(ai::rim_cell(side, along) == edge.cell && world.tiles[page].first_region + rims[page].region[side][along] == r &&
				rims[page].link[side][along] != ai::none && world.tiles[other].first_region + rims[other].region[ai::opposite(side)][along] == edge.to, text + ": no way across");
			const auto here = [&](int a)
			{
				return a >= 0 && a < 181 && rims[page].link[side][a] != ai::none && rims[page].region[side][a] == rims[page].region[side][along] &&
					rims[other].region[ai::opposite(side)][a] == rims[other].region[ai::opposite(side)][along];
			};
			int below = 0, above = 0;
			while (here(int(along) - below - 1)) ++below;
			while (here(int(along) + above + 1)) ++above;
			need(below + above + 1 == touching[{r, edge.to}] && (above == below || above == below + 1), text + ": not the middle of the widest gap");
			const auto first = world.edges.begin() + world.regions[edge.to].first_edge, last = world.edges.begin() + world.regions[edge.to + 1].first_edge;
			const auto back = std::find_if(first, last, [&](const ai::Edge& b) { return b.to == r; });
			need(back != last && back->cost == edge.cost && back->cell == ai::rim_cell(ai::opposite(side), along), text + ": the way back differs");
			const auto at = [](std::uint32_t c) { return std::pair(double(c / 181), double(c % 181)); };
			const auto [ax, az] = at(world.regions[r].centre);
			const auto [bx, bz] = at(edge.cell);
			const auto [cx, cz] = at(back->cell);
			const auto [dx, dz] = at(world.regions[edge.to].centre);
			need(std::fabs((std::hypot(ax - bx, az - bz) + 1 + std::hypot(cx - dx, cz - dz)) * ai::cell_size * 10 - edge.cost) < 0.51, text + ": cost");
		}
	std::printf("ai: pages=%zu open=%zu absent=%zu nodes=%zu links=%zu over_edges=%zu regions=%zu edges=%zu unlisted=%zu result=PASS\n", rims.size(), open, absent,
		total, links, crossing, world.regions.size() - 1, world.edges.size(), unlisted);
}
