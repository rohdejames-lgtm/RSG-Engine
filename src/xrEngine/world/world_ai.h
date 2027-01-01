#pragma once
// AI map of the Waymark paged world: the rules of a tile, and its reader. AI version 1, see docs/WORLD_FORMAT.md section 8.
// Like world_format.h: C++17 standard library only, little-endian. The cooker's side of the same rules is tools/worldcook/ai.py;
// keep both equal (tools/worldcook/test_ai.py compares them cell by cell).
//
// A tile is one page: 181 x 181 cells of 128 / 181 m. cell = cell_x * 181 + cell_z. Ids are computed from the place:
//   bit 31 storey | bits 30..15 page (x + 128) << 8 | (z + 128) | bits 14..0 cell
// Sides and links are numbered as in the level graph: 0 = -x, 1 = +z, 2 = +x, 3 = -z.
#include "world_format.h"

namespace world_ai
{
namespace wf = world_format;

constexpr std::uint32_t version = 1;
constexpr std::uint32_t side_cells = 181, tile_cells = side_cells * side_cells, slot_nodes = 32768;
constexpr std::uint32_t page_metres = 128, grid_pages = 256, row_length = grid_pages * side_cells;
constexpr std::uint32_t none = 0xFFFFFFFF, storey_bit = 0x80000000;
constexpr std::uint8_t no_region = 255; // blocked cell, or a part so small that 255 larger ones come before it
constexpr double cell_size = double(page_metres) / side_cells;

// Table kinds in world.wmi, after those of world_format.h
enum class Table : std::uint32_t
{
	info = 14,    // Info, one
	tiles = 15,   // TileEntry per page as wf::Table::pages, and one more that ends the last
	regions = 16, // Region[], by page, in a page the largest first; and one more that ends the last
	edges = 17,   // Edge[], by region
	heights = 18, // u16[heights_x][heights_z]: ground every Info::height_step metres, from the corner of the first page
};

enum class TileKind : std::uint8_t
{
	open = 0,     // every cell free, every cell of the rim linked to the next page: header only
	ground = 1,   // header, free bits, edge bits, covers
	storeys = 2,  // reserved
	absent = 255, // the page has no section: no node
};

struct TileHeader
{
	std::uint8_t version;
	TileKind kind;
	std::uint16_t free_cells, covers, storeys; // storeys: 0 in kinds 0 and 1
	std::uint16_t reserved[4];
};
static_assert(sizeof(TileHeader) == 16);
constexpr std::size_t free_bytes = 4096; // bit = cell, the lowest bit first
constexpr std::size_t edge_bytes = 92;   // bit = side * 181 + place along the side

struct Cover // a free cell with cover. Cells without a record are open to all sides
{
	std::uint16_t cell; // bit 15: a cover point
	std::uint16_t high, low; // 4 bits a side, as NodeCompressed::SCover
};
static_assert(sizeof(Cover) == 6);

struct Info
{
	std::uint32_t version, side_cells, height_step, heights_x, heights_z;
	float height_low, height_unit; // world metres = low + value * unit
	float max_gradient;            // a cell is free where the ground rises by no more than this, metres per metre
	std::uint32_t reserved[4];
};
static_assert(sizeof(Info) == 48);

struct TileEntry
{
	std::uint32_t first_region;
	std::uint16_t free_cells;
	TileKind kind;
	std::uint8_t reserved;
};
static_assert(sizeof(TileEntry) == 8);

struct Region // a connected part of one tile
{
	std::uint32_t first_edge;
	std::uint16_t centre; // the cell of the region next to its middle
	std::uint16_t cells;
};
static_assert(sizeof(Region) == 8);

struct Edge // two regions touch over a page edge. Stored with both
{
	std::uint32_t to;   // region
	std::uint16_t cell; // where to cross: the cell on this side, the middle of the widest gap
	std::uint16_t cost; // straight lines centre - gap - centre, in 0.1 m; the way on foot can be longer
};
static_assert(sizeof(Edge) == 8);

// A node in memory: the bytes of LevelGraph::CVertex
struct Node
{
	std::uint32_t link[4];
	std::uint32_t xz; // all ones: no node
	std::uint16_t y, plane, high, low;
};
static_assert(sizeof(Node) == 28);

// --- ids

inline bool page_known(std::int32_t x, std::int32_t z) { return x >= -128 && x < 128 && z >= -128 && z < 128; }

inline std::uint32_t make_id(std::int32_t page_x, std::int32_t page_z, std::uint32_t cell)
{
	return page_known(page_x, page_z) && cell < tile_cells ? (std::uint32_t(page_x + 128) << 8 | std::uint32_t(page_z + 128)) << 15 | cell : none;
}

inline bool is_storey(std::uint32_t id) { return (id & storey_bit) != 0; } // `none` is one too
inline std::int32_t page_x(std::uint32_t id) { return std::int32_t(id >> 23 & 255) - 128; }
inline std::int32_t page_z(std::uint32_t id) { return std::int32_t(id >> 15 & 255) - 128; }
inline std::uint32_t local(std::uint32_t id) { return id & (slot_nodes - 1); }
inline bool is_ground(std::uint32_t id) { return !is_storey(id) && local(id) < tile_cells; }

// The ground id of a place, world metres. `none` outside the 256 x 256 pages.
inline std::uint32_t ground_id(double x, double z)
{
	const double px = std::floor(x / page_metres), pz = std::floor(z / page_metres);
	if (!(px >= -128 && px < 128 && pz >= -128 && pz < 128))
		return none;
	const auto cell = [](double metres) { return (std::min)(side_cells - 1, std::uint32_t(metres * side_cells / page_metres)); };
	return make_id(std::int32_t(px), std::int32_t(pz), cell(x - px * page_metres) * side_cells + cell(z - pz * page_metres));
}

// The middle of the cell of a ground id, world metres. Needs no tile.
inline void ground_place(std::uint32_t id, double& x, double& z)
{
	x = page_x(id) * double(page_metres) + (local(id) / side_cells + 0.5) * cell_size;
	z = page_z(id) * double(page_metres) + (local(id) % side_cells + 0.5) * cell_size;
}

// The cell number `xz` of the level graph: X * row_length + Z over the whole grid.
inline std::uint32_t cell_number(std::uint32_t id)
{
	return (std::uint32_t(page_x(id) + 128) * side_cells + local(id) / side_cells) * row_length +
		std::uint32_t(page_z(id) + 128) * side_cells + local(id) % side_cells;
}

// --- sides

inline std::uint32_t opposite(std::uint32_t side) { return side + 2 & 3; }

inline std::uint32_t rim_cell(std::uint32_t side, std::uint32_t along)
{
	switch (side)
	{
	case 0: return along;
	case 1: return along * side_cells + side_cells - 1;
	case 2: return (side_cells - 1) * side_cells + along;
	default: return along * side_cells;
	}
}

inline std::int32_t side_x(std::uint32_t side) { return side == 0 ? -1 : side == 2; }
inline std::int32_t side_z(std::uint32_t side) { return side == 3 ? -1 : side == 1; }

// --- ground under a cell

struct Ground // the section `heights` of the page: metres above the page's origin
{
	const float* heights = nullptr; // [quads + 1][quads + 1]
	std::uint32_t quads = 0;
	float quad_size = 0;
	float origin_y = 0; // PageHeader::origin[1]

	struct Sample
	{
		double y, slope_x, slope_z; // world metres; metres per metre
	};

	// The middle of a cell, on the triangle that is drawn and solid there. Whole numbers decide which one that is.
	Sample at(std::uint32_t cell) const
	{
		const std::uint32_t u = (cell / side_cells * 2 + 1) * quads, v = (cell % side_cells * 2 + 1) * quads, whole = 2 * side_cells;
		const std::uint32_t ru = u % whole, rv = v % whole;
		const float* row = heights + (u / whole) * (quads + 1) + v / whole;
		const double sw = row[0], nw = row[1], se = row[quads + 1], ne = row[quads + 2];
		const double dx = rv >= ru ? ne - nw : se - sw, dz = rv >= ru ? nw - sw : ne - se;
		return {origin_y + (sw + dx * ru / whole + dz * rv / whole), dx / quad_size, dz / quad_size};
	}
};

inline bool walkable(const Ground::Sample& s, float max_gradient)
{
	return s.slope_x * s.slope_x + s.slope_z * s.slope_z <= double(max_gradient) * max_gradient;
}

// --- a tile

class Tile
{
public:
	TileHeader header{};
	std::vector<std::uint8_t> free_bits, edge_bits; // empty unless kind 1
	std::vector<Cover> covers;                      // by cell

	// The unpacked section ai_tile; an empty one (the page has none) is a tile without nodes.
	bool parse(const std::vector<std::uint8_t>& bytes, std::string& error)
	{
		*this = {};
		header.kind = TileKind::absent;
		if (bytes.empty())
			return true;
		const auto bad = [&](const char* text)
		{
			*this = {};
			header.kind = TileKind::absent;
			return wf::fail(error, std::string("ai tile: ") + text);
		};
		TileHeader h;
		if (bytes.size() < sizeof(h))
			return bad("too short");
		std::memcpy(&h, bytes.data(), sizeof(h));
		if (h.version != version)
			return bad("another version");
		if (h.kind == TileKind::open)
		{
			if (bytes.size() != sizeof(h) || h.free_cells != tile_cells || h.covers || h.storeys)
				return bad("bad open tile");
			header = h;
			return true;
		}
		if (h.kind != TileKind::ground || h.storeys)
			return bad("unknown kind");
		if (bytes.size() != sizeof(h) + free_bytes + edge_bytes + h.covers * sizeof(Cover))
			return bad("wrong size");
		const auto* at = bytes.data() + sizeof(h);
		header = h;
		free_bits.assign(at, at + free_bytes);
		edge_bits.assign(at + free_bytes, at + free_bytes + edge_bytes);
		covers.resize(h.covers);
		if (h.covers)
			std::memcpy(covers.data(), at + free_bytes + edge_bytes, h.covers * sizeof(Cover));
		std::uint32_t count = 0;
		for (std::uint32_t c = 0; c < free_bytes * 8; ++c)
			if (bit(free_bits, c))
			{
				if (c >= tile_cells)
					return bad("a cell outside the tile");
				++count;
			}
		if (count != h.free_cells)
			return bad("wrong number of cells");
		for (std::uint32_t b = 0; b < edge_bytes * 8; ++b)
			if (bit(edge_bits, b) && (b >= 4 * side_cells || !free(rim_cell(b / side_cells, b % side_cells))))
				return bad("a link from a blocked cell");
		for (std::size_t i = 0; i < covers.size(); ++i)
			if (!free(covers[i].cell & 0x7FFF) || (i && (covers[i].cell & 0x7FFF) <= (covers[i - 1].cell & 0x7FFF)))
				return bad("bad cover list");
		return true;
	}

	bool free(std::uint32_t cell) const
	{
		return cell < tile_cells && (header.kind == TileKind::open || (header.kind == TileKind::ground && bit(free_bits, cell)));
	}

	// Does the rim cell lead to the next page on that side? Known without that page.
	bool leads_out(std::uint32_t side, std::uint32_t along) const
	{
		return header.kind == TileKind::open || (header.kind == TileKind::ground && bit(edge_bits, side * side_cells + along));
	}

private:
	static bool bit(const std::vector<std::uint8_t>& bits, std::uint32_t i) { return (bits[i >> 3] >> (i & 7) & 1) != 0; }
};

// How the level graph keeps heights: header().box().min.y and factor_y()
struct HeightRange
{
	float low = 0, size = 1;

	std::uint16_t pack(double y) const
	{
		const double v = std::floor((y - low) / size * 65535 + 0.5);
		return std::uint16_t(v < 0 ? 0 : v > 65535 ? 65535 : v);
	}
};

// Writes the slot_nodes nodes of a slot. pack_plane(x, y, z) -> u16 is pvCompress; the normal is not of unit length.
// Links are full ids, also over the page edge. No globals: may run in any job.
template <class PackPlane>
void expand_tile(const Tile& tile, std::int32_t x, std::int32_t z, const Ground& ground, const HeightRange& range, PackPlane pack_plane, Node* out)
{
	Node empty{{none, none, none, none}, none, 0, pack_plane(0.f, 1.f, 0.f), 0, 0};
	const std::uint32_t first = make_id(x, z, 0);
	for (std::uint32_t c = 0; c < slot_nodes; ++c)
	{
		Node& n = out[c] = empty;
		if (!tile.free(c))
			continue;
		const std::uint32_t cx = c / side_cells, cz = c % side_cells;
		const bool rim[4] = {cx == 0, cz == side_cells - 1, cx == side_cells - 1, cz == 0};
		const std::uint32_t next[4] = {c - side_cells, c + 1, c + side_cells, c - 1};
		for (std::uint32_t side = 0; side < 4; ++side)
		{
			const std::uint32_t along = side & 1 ? cx : cz;
			if (!rim[side])
				n.link[side] = tile.free(next[side]) ? first + next[side] : none;
			else if (tile.leads_out(side, along))
				n.link[side] = make_id(x + side_x(side), z + side_z(side), rim_cell(opposite(side), along));
		}
		const auto s = ground.at(c);
		n.xz = cell_number(first + c);
		n.y = range.pack(s.y);
		n.plane = pack_plane(float(-s.slope_x), 1.f, float(-s.slope_z));
		n.high = n.low = 0xFFFF;
	}
	for (const auto& cover : tile.covers)
		out[cover.cell & 0x7FFF].high = cover.high, out[cover.cell & 0x7FFF].low = cover.low;
}

// The region number of every cell, and the regions: the largest first, of equal ones the one with the lowest cell.
// The position in the list is the number, so region r of a page is World::regions[first_region + r]. first_edge stays 0.
inline std::vector<Region> find_regions(const Tile& tile, std::uint8_t (&number)[slot_nodes])
{
	struct Part
	{
		std::uint32_t first, begin, count; // lowest cell; place in `order`
	};
	std::memset(number, no_region, sizeof(number));
	std::vector<Part> parts;
	std::vector<std::uint16_t> order;
	std::vector<std::uint8_t> seen(tile_cells);
	order.reserve(tile.header.free_cells);
	for (std::uint32_t c = 0; c < tile_cells; ++c)
	{
		if (seen[c] || !tile.free(c))
			continue;
		const auto begin = std::uint32_t(order.size());
		const auto visit = [&](std::uint32_t to)
		{
			if (!seen[to] && tile.free(to))
				seen[to] = 1, order.push_back(std::uint16_t(to));
		};
		visit(c);
		for (std::size_t i = begin; i < order.size(); ++i)
		{
			const std::uint32_t at = order[i], cx = at / side_cells, cz = at % side_cells;
			if (cx) visit(at - side_cells);
			if (cz + 1 < side_cells) visit(at + 1);
			if (cx + 1 < side_cells) visit(at + side_cells);
			if (cz) visit(at - 1);
		}
		parts.push_back({c, begin, std::uint32_t(order.size()) - begin});
	}
	std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.count != b.count ? a.count > b.count : a.first < b.first; });
	if (parts.size() > no_region)
		parts.resize(no_region);
	std::vector<Region> regions;
	for (const auto& p : parts)
	{
		std::int64_t sum_x = 0, sum_z = 0, best = INT64_MAX;
		for (std::uint32_t i = p.begin; i < p.begin + p.count; ++i)
			number[order[i]] = std::uint8_t(regions.size()), sum_x += order[i] / side_cells, sum_z += order[i] % side_cells;
		std::uint16_t centre = 0;
		for (std::uint32_t i = p.begin; i < p.begin + p.count; ++i)
		{
			const auto dx = std::int64_t(order[i] / side_cells) * p.count - sum_x, dz = std::int64_t(order[i] % side_cells) * p.count - sum_z;
			const auto d = dx * dx + dz * dz;
			if (d < best || (d == best && order[i] < centre))
				best = d, centre = order[i];
		}
		regions.push_back({0, centre, std::uint16_t(p.count)});
	}
	return regions;
}

// --- what is always in memory

class World // immutable after parse: share it between threads
{
public:
	Info info{}; // version 0: this world has no AI map
	std::int32_t min_x = 0, min_z = 0;
	std::uint32_t pages_x = 0, pages_z = 0;
	std::vector<TileEntry> tiles;
	std::vector<Region> regions;
	std::vector<Edge> edges;
	std::vector<std::uint16_t> heights;

	bool present() const { return info.version != 0; }

	bool open(const std::string& path, std::string& error)
	{
		*this = {};
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		std::vector<std::uint8_t> bytes(file ? std::size_t(file.tellg()) : 0);
		file.seekg(0);
		if (!file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
			return wf::fail(error, "ai world: cannot read " + path);
		wf::Index index;
		return index.parse(bytes, error) && parse(bytes, error);
	}

	// The bytes of world.wmi, after wf::Index::parse has accepted them (it checks the checksum). A world without AI tables is no error.
	bool parse(const std::vector<std::uint8_t>& bytes, std::string& error)
	{
		*this = {};
		wf::IndexHeader h;
		if (bytes.size() < sizeof(h))
			return wf::fail(error, "ai world: too short");
		std::memcpy(&h, bytes.data(), sizeof(h));
		std::vector<Info> infos;
		bool ok = sizeof(h) + std::uint64_t(h.table_count) * sizeof(wf::TableEntry) <= bytes.size(), any = false;
		for (std::uint32_t i = 0; ok && i < h.table_count; ++i)
		{
			wf::TableEntry t;
			std::memcpy(&t, bytes.data() + sizeof(h) + i * sizeof(t), sizeof(t));
			const auto take = [&](auto& to)
			{
				any = true;
				if (t.stride != sizeof(to[0]) || t.offset > bytes.size() || t.count > (bytes.size() - t.offset) / t.stride)
					return false;
				to.resize(std::size_t(t.count));
				if (t.count)
					std::memcpy(to.data(), bytes.data() + t.offset, std::size_t(t.count) * t.stride);
				return true;
			};
			switch (static_cast<Table>(t.kind))
			{
			case Table::info: ok = take(infos); break;
			case Table::tiles: ok = take(tiles); break;
			case Table::regions: ok = take(regions); break;
			case Table::edges: ok = take(edges); break;
			case Table::heights: ok = take(heights); break;
			default: break;
			}
		}
		if (ok && !any)
			return true;
		ok = ok && infos.size() == 1;
		if (ok && infos[0].version != version)
		{
			*this = {};
			return wf::fail(error, "ai world: version " + std::to_string(infos[0].version) + ", this build reads " + std::to_string(version));
		}
		if (ok)
		{
			info = infos[0];
			min_x = h.min_x, min_z = h.min_z, pages_x = h.pages_x, pages_z = h.pages_z;
			ok = fits(h);
		}
		if (!ok)
			*this = {};
		return ok || wf::fail(error, "ai world: bad tables");
	}

	// nullptr: no such page
	const TileEntry* tile(std::int32_t x, std::int32_t z) const
	{
		const auto i = std::int64_t(x) - min_x, j = std::int64_t(z) - min_z;
		return present() && i >= 0 && j >= 0 && i < pages_x && j < pages_z ? &tiles[std::size_t(j * pages_x + i)] : nullptr;
	}

	// known_vertex_id: a place in a tile of this world, loaded or not. Blocked cells and wrong storeys are not seen here.
	bool known(std::uint32_t id) const
	{
		const auto* t = id == none || (!is_storey(id) && !is_ground(id)) ? nullptr : tile(page_x(id), page_z(id));
		return t && t->kind != TileKind::absent;
	}

	std::uint32_t region_count(const TileEntry& t) const { return (&t)[1].first_region - t.first_region; }
	std::uint32_t edge_count(const Region& r) const { return (&r)[1].first_edge - r.first_edge; }

	// Position in `tiles` of the page that a region belongs to
	std::size_t page_of_region(std::uint32_t region) const
	{
		return std::size_t(std::upper_bound(tiles.begin(), tiles.end(), region,
			[](std::uint32_t r, const TileEntry& t) { return r < t.first_region; }) - tiles.begin()) - 1;
	}

	// Ground height where no page is loaded: straight between the stored ones, held at the rim. World metres.
	float height(double x, double z) const
	{
		const auto split = [&](double metres, std::uint32_t count, std::uint32_t& i)
		{
			const double at = (std::max)(0.0, (std::min)(double(count - 1), metres / info.height_step));
			i = (std::min)(count - 2, std::uint32_t(at));
			return at - i;
		};
		std::uint32_t i = 0, j = 0;
		const double u = split(x - double(min_x) * page_metres, info.heights_x, i), v = split(z - double(min_z) * page_metres, info.heights_z, j);
		const auto* row = heights.data() + std::size_t(i) * info.heights_z + j;
		const auto* next = row + info.heights_z;
		return float(info.height_low + info.height_unit * ((row[0] * (1 - v) + row[1] * v) * (1 - u) + (next[0] * (1 - v) + next[1] * v) * u));
	}

private:
	bool fits(const wf::IndexHeader& h) const
	{
		const auto posts = [&](std::uint32_t pages) { return std::uint64_t(pages) * page_metres / info.height_step + 1; };
		if (h.page_size != page_metres || info.side_cells != side_cells || !info.height_step || page_metres % info.height_step ||
			!page_known(h.min_x, h.min_z) || !page_known(h.min_x + std::int32_t(h.pages_x) - 1, h.min_z + std::int32_t(h.pages_z) - 1) ||
			info.heights_x != posts(h.pages_x) || info.heights_z != posts(h.pages_z) || heights.size() != std::uint64_t(info.heights_x) * info.heights_z ||
			tiles.size() != std::size_t(h.pages_x) * h.pages_z + 1 || regions.empty())
			return false;
		const auto last_region = std::uint32_t(regions.size() - 1);
		if (tiles.front().first_region || tiles.back().first_region != last_region || regions.front().first_edge || regions.back().first_edge != edges.size())
			return false;
		for (std::size_t i = 0; i + 1 < tiles.size(); ++i)
			if (tiles[i + 1].first_region < tiles[i].first_region || tiles[i + 1].first_region - tiles[i].first_region > no_region)
				return false;
		for (std::size_t i = 0; i + 1 < regions.size(); ++i)
			if (regions[i + 1].first_edge < regions[i].first_edge || regions[i].centre >= tile_cells)
				return false;
		for (const auto& e : edges)
			if (e.to >= last_region || e.cell >= tile_cells)
				return false;
		return true;
	}
};
}
