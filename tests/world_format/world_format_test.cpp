// Reads a cooked world with world_format.h, damages copies of it, and compares cooked collision with a tree the engine builds itself.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <limits>
#include <map>
#include <random>
#define private public // CDB::MODEL has no entry yet that adopts a ready tree
#include "xrCDB.h"
#undef private
#include "../../src/xrEngine/world/world_format.h"
#include "../../src/xrCore/rt_lzo1x.h"
#undef random // MinGW and the engine's headers have a macro of this name
namespace wf = world_format;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static_assert(sizeof(wf::CollisionNode) == sizeof(Opcode::AABBNoLeafNode) && sizeof(wf::CollisionTri) == sizeof(CDB::TRI));

static size_t unpack(void* to, size_t to_size, const void* from, size_t from_size)
{
	lzo_uint out = to_size;
	return lzo1x_decompress_safe((const lzo_bytep)from, from_size, (lzo_bytep)to, &out, nullptr) == LZO_E_OK ? out : 0;
}

static void rejected(const char* what, const std::string& error)
{
	printf("! [WORLD] %s rejected: %s\n", what, error.c_str());
}

static void damage(const wf::Index& index, const std::string& path, const wf::PageEntry& entry, int x, int z)
{
	wf::Reader reader(index);
	wf::Page good;
	std::string error;
	CHECK(reader.read(x, z, false, good, error));
	std::vector<float> heights;
	auto page = good; // one bit in the heights: only that section is refused
	page.bytes[page.find(wf::Kind::heights)->offset + 9] ^= 4;
	CHECK(page.parse(entry, x, z, error));
	CHECK(!page.section(wf::Kind::heights, 0, unpack, heights, error) && heights.empty());
	rejected("bit flip", error);
	std::vector<wf::Vertex> vb;
	CHECK(page.section(wf::Kind::terrain_vb, 3, unpack, vb, error) && !vb.empty());
	wf::Collision collision;
	const std::uint16_t materials[256] = {};
	CHECK(!wf::hydrate_collision(index, page, unpack, materials, 0, collision, error));
	page = good;
	page.bytes[70] ^= 1; // section table
	CHECK(!page.parse(entry, x, z, error));
	rejected("section table", error);
	page = good;
	CHECK(!page.parse(entry, x + 1, z, error));
	rejected("wrong place", error);
	page = good;
	page.bytes.resize(40);
	CHECK(!page.parse(entry, x, z, error));
	rejected("cut short", error);
	auto other = entry;
	other.header_crc ^= 1; // pack from another cook
	page = good;
	CHECK(!page.parse(other, x, z, error));
	rejected("foreign pack", error);
	CHECK(!reader.read(index.header.min_x - 1, z, false, page, error));
	rejected("outside", error);

	std::ifstream file(path, std::ios::binary);
	const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
	const auto refuse = [&](const char* what, std::vector<std::uint8_t> copy)
	{
		wf::Index bad;
		CHECK(!bad.parse(copy, error));
		rejected(what, error);
	};
	auto copy = bytes;
	copy[copy.size() / 2] ^= 1;
	refuse("index bit flip", copy);
	copy = bytes;
	copy.resize(copy.size() - 1);
	refuse("index cut short", copy);
	copy = bytes;
	copy[8] = 99;
	refuse("index version", copy);
	std::mt19937 random(5); // no input may crash the reader, also with matching checksums
	for (int i = 0; i < 3000; ++i)
	{
		copy = bytes;
		copy[random() % (i & 1 ? 400 : copy.size())] = std::uint8_t(random());
		wf::IndexHeader h;
		memset(copy.data() + 24, 0, 4);
		const auto crc = wf::crc32(copy.data(), copy.size());
		memcpy(copy.data() + 24, &crc, 4);
		wf::Index any;
		any.parse(copy, error);
	}
}

// The cooked tree against a tree the engine builds from the same triangles: every ray must hit the same triangle.
static void rays(const wf::Collision& c, float x0, float z0, int size, float low, float high, std::mt19937& random, int count, int& hits, int& ties)
{
	CDB::MODEL built, cooked;
	auto verts = c.verts;
	auto tris = c.tris;
	built.build((Fvector*)verts.data(), int(verts.size()), (CDB::TRI*)tris.data(), int(tris.size()));
	cooked.build_arrays((Fvector*)verts.data(), int(verts.size()), (CDB::TRI*)tris.data(), int(tris.size()), nullptr, nullptr);
	auto* nodes = CALLOC(Opcode::AABBNoLeafNode, c.nodes.size());
	memcpy(nodes, c.nodes.data(), c.nodes.size() * sizeof(*nodes));
	auto* tree = new Opcode::OPCODE_Model();
	CHECK(tree->Adopt(nodes, c.nodes.size()));
	cooked.tree = tree;
	cooked.status = 0; // S_READY
	std::uniform_real_distribution<float> flat(0, float(size)), up(low - 5, high + 40), any(-1, 1);
	CDB::COLLIDER a, b;
	for (int i = 0; i < count; ++i)
	{
		Fvector from, dir;
		from.set(x0 + flat(random), up(random), z0 + flat(random));
		dir.set(any(random), i % 3 ? any(random) * .3f : -1.f, any(random));
		if (i % 5 == 0)
			dir.set(0, -1, 0);
		const float length = dir.magnitude();
		dir.set(dir.x / length, dir.y / length, dir.z / length);
		const int mode = i % 2 ? CDB::OPT_ONLYNEAREST : CDB::OPT_CULL | CDB::OPT_ONLYNEAREST;
		a.ray_options(mode);
		b.ray_options(mode);
		a.r_clear();
		b.r_clear();
		a.ray_query(&built, from, dir, 400);
		b.ray_query(&cooked, from, dir, 400);
		const bool same = a.r_count() == b.r_count() && (!a.r_count() || a.r_begin()->range == b.r_begin()->range);
		CHECK(same);
		hits += a.r_count() != 0;
		ties += same && a.r_count() && a.r_begin()->id != b.r_begin()->id; // on a shared edge either triangle is right
	}
}

int main(int argc, char** argv)
{
	const std::string path = std::string(argv[1]) + "/world.wmi";
	wf::Index index;
	std::string error;
	if (!index.open(path, error))
		return printf("! [WORLD] %s\n", error.c_str()), 1;
	const auto& h = index.header;
	CHECK(wf::crc32("123456789", 9) == 0xCBF43926u);
	CHECK(!memcmp(&wf::Vertex{1, 2, 3}, &wf::Vertex{1, 2, 3}, 12));
	std::vector<std::uint16_t> materials(index.materials.size());
	for (size_t i = 0; i < materials.size(); ++i)
		materials[i] = std::uint16_t(100 + i);

	std::vector<std::pair<int, int>> places;
	for (unsigned z = 0; z < h.pages_z; ++z)
		for (unsigned x = 0; x < h.pages_x; ++x)
			if (index.find(h.min_x + int(x), h.min_z + int(z)))
				places.push_back({h.min_x + int(x), h.min_z + int(z)});
	std::mt19937 random(1);
	std::shuffle(places.begin(), places.end(), random);
	places.resize(std::min(places.size(), size_t(argc > 2 ? atoi(argv[2]) : 256)));
	CHECK(!places.empty());
	damage(index, path, *index.find(places[0].first, places[0].second), places[0].first, places[0].second);

	wf::Reader reader(index);
	double read = 0, draw = 0, solid = 0, far = 0;
	size_t bytes = 0, memory = 0;
	int hits = 0, ties = 0, mixed = 0, skins = 0, tested = 0;
	using clock = std::chrono::steady_clock;
	const auto ms = [](clock::time_point t) { return std::chrono::duration<double, std::milli>(clock::now() - t).count(); };
	for (const auto& [x, z] : places)
	{
		wf::Page page;
		auto t = clock::now();
		CHECK(reader.read(x, z, false, page, error));
		read += ms(t);
		bytes += page.bytes.size();
		t = clock::now();
		std::vector<wf::Vertex> vb[wf::max_lods], skin;
		std::vector<std::uint16_t> ib[wf::max_lods];
		std::vector<wf::DrawRange> ranges[wf::max_lods], skin_ranges;
		for (unsigned k = 0; k < h.lod_count; ++k)
			CHECK(page.section(wf::Kind::terrain_vb, k, unpack, vb[k], error) &&
				(index.lods[k].index_bytes == 4 || page.section(wf::Kind::terrain_ib, k, unpack, ib[k], error)) &&
				page.section(wf::Kind::terrain_ranges, k, unpack, ranges[k], error));
		CHECK(page.section(wf::Kind::overlay_vb, 0, unpack, skin, error) && page.section(wf::Kind::overlay_ranges, 0, unpack, skin_ranges, error));
		draw += ms(t);
		t = clock::now();
		wf::Collision c;
		CHECK(wf::hydrate_collision(index, page, unpack, materials.data(), 7, c, error));
		solid += ms(t);
		memory = c.verts.size() * 12 + c.tris.size() * 16 + c.nodes.size() * 32;
		wf::Page part; // the far read must stand alone
		t = clock::now();
		CHECK(reader.read(x, z, true, part, error));
		for (unsigned k = 1; k < h.lod_count; ++k)
			CHECK(part.section(wf::Kind::terrain_vb, k, unpack, vb[k], error) && !vb[k].empty());
		far += ms(t);
		CHECK(!part.section(wf::Kind::heights, 0, unpack, skin_ranges, error));

		for (unsigned k = 0; k < h.lod_count; ++k)
		{
			CHECK(vb[k].size() == index.lods[k].vertices);
			unsigned next = 0;
			for (const auto& r : ranges[k])
			{
				CHECK(r.first == next && r.material < index.materials.size());
				next += r.count + r.skirt_count;
			}
			CHECK(ranges[k].empty() || next == index.lods[k].grid_indices + index.lods[k].skirt_indices);
			CHECK(ib[k].size() == (index.lods[k].index_bytes == 2 ? next : 0));
			for (auto i : ib[k])
				if (i >= vb[k].size()) { CHECK(!"index outside the page"); break; }
		}
		mixed += !ranges[0].empty();
		skins += !skin.empty();
		for (size_t i = 0; i < c.verts.size(); ++i)
			if (memcmp(&c.verts[i], &vb[0][i], 12)) { CHECK(!"drawn and solid ground differ"); break; }
		for (const auto& tri : c.tris) // up: the engine culls by winding
		{
			const auto &p = c.verts[tri.verts[0]], &q = c.verts[tri.verts[1]], &r = c.verts[tri.verts[2]];
			if ((q[2] - p[2]) * (r[0] - p[0]) - (q[0] - p[0]) * (r[2] - p[2]) <= 0 || (tri.data >> 16) != 7) { CHECK(!"triangle"); break; }
		}
		if (tested++ < 64)
		{
			const auto& p = page.header;
			rays(c, 0, 0, int(h.page_size), p.min_y, p.max_y, random, 1000, hits, ties);
			wf::Collision w; // in the world, and as the third page of shared arrays
			const wf::Placement place{true, 2 * std::uint32_t(c.verts.size()), 2 * std::uint32_t(c.tris.size())};
			CHECK(wf::hydrate_collision(index, page, unpack, materials.data(), 7, w, error, place));
			for (size_t i = 0; i < w.verts.size(); ++i)
				for (int k = 0; k < 3; ++k)
					if (double(w.verts[i][k]) != double(c.verts[i][k]) + p.origin[k]) { CHECK(!"world position is not exact"); i = w.verts.size() - 1; break; }
			for (auto& tri : w.tris)
				for (auto& v : tri.verts)
					v -= place.first_vertex;
			for (auto& node : w.nodes)
				for (auto* link : {&node.pos, &node.neg})
					if (*link & 1)
						*link -= place.first_triangle << 1;
			rays(w, float(p.origin[0]), float(p.origin[2]), int(h.page_size), p.origin[1] + p.min_y, p.origin[1] + p.max_y, random, 1000, hits, ties);
		}
	}
	const double n = double(places.size());
	printf("page=%u m, %.0f pages: disk %.0f B, collision memory %zu B; ms per page: read %.3f, vertices %.3f, collision %.3f, far part %.3f\n",
		h.page_size, n, bytes / n, memory, read / n, draw / n, solid / n, far / n);
	printf("rays %d, hits %d, equal range but neighbour triangle %d; pages with several materials %d, with road skins %d\n",
		std::min(tested, 64) * 2000, hits, ties, mixed, skins);
	printf("world_format: %s\n", failures ? "FAIL" : "PASS");
	return failures != 0;
}
