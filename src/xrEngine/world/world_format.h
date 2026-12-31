#pragma once
// Waymark paged world, format version 1. See docs/WORLD_FORMAT.md; written by tools/worldcook.
// Needs only the C++17 standard library. The engine passes its own LZO decompressor (Decompress).
// Everything is little-endian. All geometry in a page is relative to that page's whole-metre origin.
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace world_format
{
constexpr std::uint32_t version = 1;
constexpr char index_magic[8] = {'W', 'M', 'W', 'O', 'R', 'L', 'D', '1'};
constexpr char pack_magic[8] = {'W', 'M', 'P', 'A', 'C', 'K', '0', '1'};
constexpr std::uint32_t page_magic = 0x47504D57; // "WMPG"
constexpr float half_size_limit = 16384.f;       // c_spatial_bounds_max, xrCDB/ISpatial.h
constexpr std::uint32_t max_lods = 4;
constexpr float tree_unit = 1.f / 64.f;          // step of TreeSpan heights, metres
constexpr std::uint32_t max_section_bytes = 64u << 20;

enum class Codec : std::uint16_t
{
	raw = 0,
	lzo = 1,        // LZO1X, rt_lzo1x_* in xrCore
	lzo_planes = 2, // bytes regrouped by their position in the record (stride), then LZO1X
};

// Page sections. An absent section means "nothing of this kind here", never an error.
enum class Kind : std::uint16_t
{
	none = 0,
	terrain_vb = 1,      // Vertex[], per LOD: grid, then skirt
	terrain_ib = 2,      // u16/u32[], per LOD; only when the LOD has more than one material. Same layout rules as the template
	terrain_ranges = 3,  // DrawRange[], per LOD, with terrain_ib
	overlay_vb = 4,      // Vertex[], triangle list: road skins, drawn over LOD 0
	overlay_ranges = 5,  // DrawRange[] (first and count are vertices)
	heights = 6,         // float[(quads+1)^2], x-major; collision vertices, same values as LOD 0
	tree_spans = 7,      // TreeSpan[nodes], y extent of each template collision node
	tri_materials = 8,   // u8[triangles]; absent = PageHeader::base_material everywhere
	// Slots: defined now, empty until their task fills them.
	mesh_verts = 16,     // float3[]: static collision other than terrain (buildings)
	mesh_tris = 17,      // CollisionTri[]; the low 14 bits hold the world material id until loaded
	mesh_nodes = 18,     // CollisionNode[], ready to adopt
	instances = 19,      // Instance[]
	ai_tile = 20,        // opaque
	grass = 21,          // opaque
	sectors = 22,        // opaque
	occluders = 23,      // opaque (level.hom)
	sound_occluders = 24, // opaque (level.som)
	sound_static = 25,   // opaque (level.snd_static)
	particles = 26,      // opaque (level.ps_static)
	fog_volumes = 27,    // opaque (level.fog_vol)
	lights = 28,         // opaque
	graph_points = 29,   // opaque
	spawns = 30,         // opaque
};

enum class Table : std::uint32_t
{
	pages = 1,     // PageEntry[pages_x * pages_z], z-major: (z - min_z) * pages_x + (x - min_x)
	packs = 2,     // PackEntry[]
	materials = 3, // Material[], position = id
	lods = 4,      // Lod[]
	indices = 5,   // template index buffer of all LODs
	tris = 6,      // u32[3][]: template collision triangles
	nodes = 7,     // CollisionNode[], template tree, y left at zero
	assets = 8,    // slot: names used by Instance::asset, zero-terminated
};

struct IndexHeader
{
	char magic[8];
	std::uint32_t version, header_bytes;
	std::uint64_t file_bytes;
	std::uint32_t crc; // of the whole file with this field zero
	std::uint32_t table_count;
	std::uint32_t page_size, quads, quad_size, lod_count; // metres, per side, metres
	std::int32_t min_x, min_z;                            // page numbers
	std::uint32_t pages_x, pages_z;
	std::int32_t source_min_x, source_min_z, source_max_x, source_max_z; // real ground; beyond it pages repeat the edge height
	float box_min[3], box_max[3]; // the level bounding box (whole source world, also when a window was cooked)
	std::uint8_t world_id[16];    // of the content; a save can record it
	std::uint32_t region_pages;   // pages per side of one pack file
	std::uint32_t reserved[5];
};
static_assert(sizeof(IndexHeader) == 144);

struct TableEntry
{
	std::uint32_t kind, stride;
	std::uint64_t offset, count;
};
static_assert(sizeof(TableEntry) == 24);

struct PageEntry
{
	std::uint64_t offset; // in the pack file, 4096-aligned
	std::uint32_t pack, bytes;     // bytes == 0: no page here
	std::uint32_t far_bytes;       // reading this much from offset gives every LOD but the finest
	std::uint32_t header_crc;      // equals PageHeader::crc; catches a pack that does not belong to the index
	float min_y, max_y;            // world
	float lod_error[max_lods - 1]; // LOD 1.. : largest height error, metres
	std::uint32_t flags;           // PageFlags
};
static_assert(sizeof(PageEntry) == 48);

enum PageFlags : std::uint32_t
{
	page_edge_fill = 1, // partly outside the source; ground repeats the edge height
};

struct PackEntry
{
	char name[32]; // next to the index file
	std::uint64_t bytes;
	std::int32_t region_x, region_z;
	std::uint8_t input_hash[16];
};
static_assert(sizeof(PackEntry) == 64);

struct PackHeader // followed by PageEntry[page_count] and their s32 x, z; tools only, the index has it all
{
	char magic[8];
	std::uint32_t version, page_count;
	std::int32_t region_x, region_z;
	std::uint32_t crc, reserved;
	std::uint8_t input_hash[32];
};
static_assert(sizeof(PackHeader) == 64);

struct Material
{
	char name[24];
	char game_material[56]; // GMLib.GetMaterialIdx(name) at world open
	char texture[56], detail[56];
};
static_assert(sizeof(Material) == 192);

struct Lod
{
	std::uint32_t step;         // metres between vertices
	std::uint32_t grid_vertices, vertices; // vertices includes the skirt
	std::uint32_t first_index, grid_indices, skirt_indices; // skirt follows the grid
	std::uint32_t index_bytes;  // 2 or 4
	std::uint32_t byte_offset;  // in Table::indices
};
static_assert(sizeof(Lod) == 32);

// The same bytes as rsg_r4::JunctionVertex, junction_vertex_declaration (deferred static ground shaders).
struct Vertex
{
	float x, y, z;
	std::uint32_t normal, tangent, binormal, color;
	std::int16_t u, v; // 256 per metre, zero at the page centre; the texture repeats every 4 m
};
static_assert(sizeof(Vertex) == 32);

struct DrawRange
{
	std::uint32_t material, first, count, skirt_count; // the skirt part follows directly
};

struct TreeSpan
{
	std::uint16_t low, high; // tree_unit above PageHeader::min_y, rounded outward
};

// The same bytes as Opcode::AABBNoLeafNode: links are relative, so a node array can be moved and adopted as it is.
struct CollisionNode
{
	float center[3], extents[3];
	std::uint32_t pos, neg; // bit 0 set: triangle << 1 | 1; else half-node distance
};
static_assert(sizeof(CollisionNode) == 32);

// The same bytes as CDB::TRI. data = material:14, suppress_shadows:1, suppress_wm:1, sector:16.
struct CollisionTri
{
	std::uint32_t verts[3], data;
};
static_assert(sizeof(CollisionTri) == 16);

struct Instance
{
	std::uint32_t asset, flags;
	float position[3]; // page-local
	float rotation[4]; // quaternion x y z w
	float scale;
	std::uint32_t material_set, id; // id is stable across cooks
};
static_assert(sizeof(Instance) == 48);

struct PageHeader
{
	std::uint32_t magic;
	std::uint16_t version, section_count;
	std::int32_t x, z;      // page number; the page covers [x, x + 1) * page_size
	std::int32_t origin[3]; // world metres; world = origin + local
	std::uint32_t flags, base_material;
	float min_y, max_y;     // local
	float skirt_depth;
	float lod_error[max_lods - 1];
	std::uint32_t crc;      // of header and section table with this field zero
};
static_assert(sizeof(PageHeader) == 64);

struct Section
{
	Kind kind;
	std::uint16_t lod;
	Codec codec;
	std::uint16_t stride;
	std::uint32_t offset, stored, raw, count; // offset from the page header
	std::uint32_t crc;                        // of the stored bytes: checked before any decompression
	std::uint32_t reserved;
};
static_assert(sizeof(Section) == 32);
static_assert(std::is_trivially_copyable_v<IndexHeader> && std::is_trivially_copyable_v<PageHeader>);

// zlib CRC-32, slicing by 8 (about 2 GB/s).
inline std::uint32_t crc32(const void* data, std::size_t size, std::uint32_t crc = 0)
{
	static const auto table = []
	{
		std::array<std::array<std::uint32_t, 256>, 8> t{};
		for (std::uint32_t i = 0; i < 256; ++i)
		{
			std::uint32_t c = i;
			for (int k = 0; k < 8; ++k)
				c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			t[0][i] = c;
		}
		for (std::uint32_t i = 0; i < 256; ++i)
			for (int k = 1; k < 8; ++k)
				t[k][i] = t[0][t[k - 1][i] & 255] ^ (t[k - 1][i] >> 8);
		return t;
	}();
	auto* p = static_cast<const std::uint8_t*>(data);
	crc = ~crc;
	for (; size >= 8; size -= 8, p += 8)
	{
		std::uint32_t a, b;
		std::memcpy(&a, p, 4);
		std::memcpy(&b, p + 4, 4);
		a ^= crc;
		crc = table[7][a & 255] ^ table[6][(a >> 8) & 255] ^ table[5][(a >> 16) & 255] ^ table[4][a >> 24] ^
			table[3][b & 255] ^ table[2][(b >> 8) & 255] ^ table[1][(b >> 16) & 255] ^ table[0][b >> 24];
	}
	for (; size; --size, ++p)
		crc = table[0][(crc ^ *p) & 255] ^ (crc >> 8);
	return ~crc;
}

// Returns the number of bytes written, or 0 on failure. The data has passed its checksum by then.
using Decompress = std::size_t (*)(void* to, std::size_t to_size, const void* from, std::size_t from_size);

inline bool fail(std::string& error, const std::string& text)
{
	error = text;
	return false;
}

class Index // immutable after open: share it between threads
{
public:
	IndexHeader header{};
	std::vector<PageEntry> pages;
	std::vector<PackEntry> packs;
	std::vector<Material> materials;
	std::vector<Lod> lods;
	std::vector<std::uint8_t> indices, assets;
	std::vector<std::array<std::uint32_t, 3>> tris;
	std::vector<CollisionNode> nodes;
	std::string folder; // with a trailing slash, or empty

	bool open(const std::string& path, std::string& error)
	{
		*this = {};
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		if (!file)
			return fail(error, "world index: cannot open " + path);
		const auto size = static_cast<std::uint64_t>(file.tellg());
		if (size < sizeof(IndexHeader) || size > (std::uint64_t(1) << 31))
			return fail(error, "world index: bad file size");
		std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
		file.seekg(0);
		if (!file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size)))
			return fail(error, "world index: read failed");
		const auto cut = path.find_last_of("/\\");
		folder = cut == std::string::npos ? std::string() : path.substr(0, cut + 1);
		return parse(bytes, error);
	}

	bool parse(std::vector<std::uint8_t>& bytes, std::string& error)
	{
		if (bytes.size() < sizeof(header))
			return fail(error, "world index: too short");
		std::memcpy(&header, bytes.data(), sizeof(header));
		if (std::memcmp(header.magic, index_magic, 8))
			return fail(error, "world index: wrong magic");
		if (header.version != version || header.header_bytes != sizeof(header))
			return fail(error, "world index: version " + std::to_string(header.version) + ", this build reads " + std::to_string(version));
		if (header.file_bytes != bytes.size())
			return fail(error, "world index: truncated");
		std::memset(bytes.data() + offsetof(IndexHeader, crc), 0, 4);
		if (crc32(bytes.data(), bytes.size()) != header.crc)
			return fail(error, "world index: checksum mismatch");
		const auto& h = header;
		if (!h.page_size || !h.quads || h.quads > 128 || h.quads * h.quad_size != h.page_size || !h.lod_count || h.lod_count > max_lods ||
			!h.pages_x || !h.pages_z || h.pages_x > 4096 || h.pages_z > 4096 || h.table_count > 64)
			return fail(error, "world index: bad layout");
		for (int axis = 0; axis < 3; axis += 2)
			if (!(h.box_min[axis] >= -half_size_limit) || !(h.box_max[axis] <= half_size_limit))
				return fail(error, "world index: world box leaves the 16384 m limit around the origin");
		if (std::uint64_t(sizeof(h)) + h.table_count * sizeof(TableEntry) > bytes.size())
			return fail(error, "world index: bad table list");
		bool ok = true;
		for (std::uint32_t i = 0; ok && i < h.table_count; ++i)
		{
			TableEntry t;
			std::memcpy(&t, bytes.data() + sizeof(h) + i * sizeof(t), sizeof(t));
			if (!t.stride || t.offset > bytes.size() || t.count > (bytes.size() - t.offset) / t.stride)
				return fail(error, "world index: table outside the file");
			switch (static_cast<Table>(t.kind))
			{
			case Table::pages: ok = take(pages, bytes, t); break;
			case Table::packs: ok = take(packs, bytes, t); break;
			case Table::materials: ok = take(materials, bytes, t); break;
			case Table::lods: ok = take(lods, bytes, t); break;
			case Table::indices: ok = take(indices, bytes, t); break;
			case Table::tris: ok = take(tris, bytes, t); break;
			case Table::nodes: ok = take(nodes, bytes, t); break;
			case Table::assets: ok = take(assets, bytes, t); break;
			default: break; // a later addition this build does not need
			}
		}
		const std::size_t triangles = std::size_t(h.quads) * h.quads * 2, vertices = std::size_t(h.quads + 1) * (h.quads + 1);
		if (!ok || pages.size() != std::size_t(h.pages_x) * h.pages_z || lods.size() != h.lod_count || materials.empty() ||
			materials.size() > 256 || tris.size() != triangles || nodes.size() != triangles - 1)
			return fail(error, "world index: table sizes do not fit");
		for (const auto& t : tris)
			if (t[0] >= vertices || t[1] >= vertices || t[2] >= vertices)
				return fail(error, "world index: bad template triangle");
		for (std::size_t i = 0; i < nodes.size(); ++i)
			for (const auto link : {nodes[i].pos, nodes[i].neg})
				if (link & 1 ? (link >> 1) >= triangles : !link || i + link / 2 >= nodes.size())
					return fail(error, "world index: bad template tree");
		for (const auto& l : lods)
			if ((l.index_bytes != 2 && l.index_bytes != 4) || l.grid_vertices > l.vertices ||
				std::uint64_t(l.byte_offset) + (std::uint64_t(l.grid_indices) + l.skirt_indices) * l.index_bytes > indices.size())
				return fail(error, "world index: bad LOD table");
		for (const auto& p : pages)
			if (p.bytes && (p.pack >= packs.size() || p.bytes < sizeof(PageHeader) || p.far_bytes > p.bytes ||
				p.offset > packs[p.pack].bytes || p.bytes > packs[p.pack].bytes - p.offset))
				return fail(error, "world index: page outside its pack");
		for (const auto& m : materials)
			for (const auto* text : {m.game_material, m.texture, m.detail})
				if (std::memchr(m.name, 0, sizeof(m.name)) == nullptr || std::memchr(text, 0, sizeof(m.texture)) == nullptr)
					return fail(error, "world index: bad material name");
		for (auto& p : packs)
			if (std::memchr(p.name, 0, sizeof(p.name)) == nullptr || std::strpbrk(p.name, "/\\:"))
				return fail(error, "world index: bad pack name");
		return true;
	}

	// Page number of a world coordinate.
	std::int32_t page_of(double metres) const { return static_cast<std::int32_t>(std::floor(metres / header.page_size)); }

	// Null outside the grid and where there is no page.
	const PageEntry* find(std::int32_t x, std::int32_t z) const
	{
		const auto column = std::int64_t(x) - header.min_x, row = std::int64_t(z) - header.min_z;
		if (column < 0 || row < 0 || column >= header.pages_x || row >= header.pages_z)
			return nullptr;
		const auto& entry = pages[std::size_t(row) * header.pages_x + std::size_t(column)];
		return entry.bytes ? &entry : nullptr;
	}

private:
	template <class T>
	static bool take(std::vector<T>& to, const std::vector<std::uint8_t>& bytes, const TableEntry& t)
	{
		if (t.stride != sizeof(T))
			return false;
		to.resize(static_cast<std::size_t>(t.count));
		if (t.count)
			std::memcpy(to.data(), bytes.data() + t.offset, to.size() * sizeof(T));
		return true;
	}
};

// One page as read from disk. parse() checks the header; section() checks and unpacks one section at a time,
// so a far page never pays for its collision and a physics-only page never pays for its vertices.
class Page
{
public:
	PageHeader header{};
	std::vector<Section> sections;
	std::vector<std::uint8_t> bytes; // PageEntry::bytes, or far_bytes

	bool parse(const PageEntry& entry, std::int32_t x, std::int32_t z, std::string& error)
	{
		const auto where = "world page " + std::to_string(x) + "," + std::to_string(z) + ": ";
		sections.clear();
		if (bytes.size() < sizeof(header))
			return fail(error, where + "too short");
		std::memcpy(&header, bytes.data(), sizeof(header));
		if (header.magic != page_magic)
			return fail(error, where + "wrong magic");
		if (header.version != version)
			return fail(error, where + "wrong version");
		const std::size_t table = header.section_count * sizeof(Section);
		if (bytes.size() - sizeof(header) < table)
			return fail(error, where + "truncated section table");
		PageHeader clean = header;
		clean.crc = 0;
		const auto crc = crc32(bytes.data() + sizeof(header), table, crc32(&clean, sizeof(clean)));
		if (crc != header.crc || crc != entry.header_crc)
			return fail(error, where + "header checksum mismatch");
		if (header.x != x || header.z != z)
			return fail(error, where + "is another page");
		sections.resize(header.section_count);
		if (table)
			std::memcpy(sections.data(), bytes.data() + sizeof(header), table);
		for (const auto& s : sections)
			if (!s.stride || s.raw > max_section_bytes || std::uint64_t(s.count) * s.stride != s.raw ||
				std::uint64_t(s.offset) + s.stored > entry.bytes || (s.codec == Codec::raw && s.stored != s.raw))
				return fail(error, where + "bad section table");
		return true;
	}

	const Section* find(Kind kind, std::uint32_t lod = 0) const
	{
		for (const auto& s : sections)
			if (s.kind == kind && s.lod == lod)
				return &s;
		return nullptr;
	}

	// Absent section: true and an empty result. Corrupt or not loaded: false.
	template <class T>
	bool section(Kind kind, std::uint32_t lod, Decompress decompress, std::vector<T>& to, std::string& error) const
	{
		static_assert(std::is_trivially_copyable_v<T>);
		to.clear();
		const auto* s = find(kind, lod);
		if (!s)
			return true;
		const auto where = "world page " + std::to_string(header.x) + "," + std::to_string(header.z) + " section " +
			std::to_string(int(kind)) + " lod " + std::to_string(lod) + ": ";
		if (s->raw % sizeof(T) || (sizeof(T) != 1 && sizeof(T) != s->stride))
			return fail(error, where + "wrong record size");
		if (std::uint64_t(s->offset) + s->stored > bytes.size())
			return fail(error, where + "not in the part that was read");
		const auto* from = bytes.data() + s->offset;
		if (crc32(from, s->stored) != s->crc)
			return fail(error, where + "checksum mismatch");
		to.resize(s->raw / sizeof(T));
		if (!s->raw)
			return true;
		if (s->codec == Codec::raw)
		{
			std::memcpy(to.data(), from, s->raw);
			return true;
		}
		if (s->codec != Codec::lzo && s->codec != Codec::lzo_planes)
			return fail(error, where + "unknown codec");
		std::vector<std::uint8_t> planes;
		void* target = to.data();
		if (s->codec == Codec::lzo_planes)
		{
			planes.resize(s->raw);
			target = planes.data();
		}
		if (decompress(target, s->raw, from, s->stored) != s->raw)
		{
			to.clear();
			return fail(error, where + "decompression failed");
		}
		if (s->codec == Codec::lzo_planes)
		{
			auto* out = reinterpret_cast<std::uint8_t*>(to.data());
			const std::size_t stride = s->stride, count = s->count;
			for (std::size_t b = 0; b < stride; ++b)
			{
				const auto* plane = planes.data() + b * count;
				for (std::size_t i = 0; i < count; ++i)
					out[i * stride + b] = plane[i];
			}
		}
		return true;
	}
};

// Not thread-safe: one per loading thread. Keeps the last pack file open.
class Reader
{
public:
	explicit Reader(const Index& index) : index(index) {}

	bool read(std::int32_t x, std::int32_t z, bool far_only, Page& page, std::string& error)
	{
		const auto* entry = index.find(x, z);
		if (!entry)
			return fail(error, "world page " + std::to_string(x) + "," + std::to_string(z) + ": not in this world");
		if (!file.is_open() || open_pack != entry->pack)
		{
			file.close();
			file.clear();
			file.open(index.folder + index.packs[entry->pack].name, std::ios::binary);
			open_pack = entry->pack;
		}
		page.bytes.resize(far_only ? entry->far_bytes : entry->bytes);
		if (!file.is_open() || !file.seekg(static_cast<std::streamoff>(entry->offset)) ||
			!file.read(reinterpret_cast<char*>(page.bytes.data()), std::streamsize(page.bytes.size())))
		{
			file.close();
			return fail(error, "world page " + std::to_string(x) + "," + std::to_string(z) + ": cannot read " + index.packs[entry->pack].name);
		}
		return page.parse(*entry, x, z, error);
	}

private:
	const Index& index;
	std::ifstream file;
	std::uint32_t open_pack = 0;
};

// Terrain collision of one page, in the exact form of CDB::MODEL (verts, tris) and OPCODE_Model::Adopt (nodes).
// No tree is built: the template tree gets this page's heights.
struct Collision
{
	std::vector<std::array<float, 3>> verts; // page-local
	std::vector<CollisionTri> tris;
	std::vector<CollisionNode> nodes;
};

// Where a page goes when many pages share one vertex and one triangle array (the way CDB::MODEL works).
// With world_space, vertices and nodes are in world metres. Ground loses nothing by that: heights are multiples
// of 1/1024 m and tree boxes of 1/128 m, which a float still holds exactly at 16384 m.
struct Placement
{
	bool world_space = false;
	std::uint32_t first_vertex = 0, first_triangle = 0;
};

// materials: one per Index::materials entry, the low 16 bits of CDB::TRI::dummy: GMLib index:14, suppress_shadows:1, suppress_wm:1.
inline bool hydrate_collision(const Index& index, const Page& page, Decompress decompress, const std::uint16_t* materials,
	std::uint16_t sector, Collision& out, std::string& error, const Placement& place = {})
{
	std::vector<float> heights;
	std::vector<TreeSpan> spans;
	std::vector<std::uint8_t> kinds;
	if (!page.section(Kind::heights, 0, decompress, heights, error) || !page.section(Kind::tree_spans, 0, decompress, spans, error) ||
		!page.section(Kind::tri_materials, 0, decompress, kinds, error))
		return false;
	const std::uint32_t side = index.header.quads + 1;
	const auto where = "world page " + std::to_string(page.header.x) + "," + std::to_string(page.header.z) + ": ";
	if (heights.size() != std::size_t(side) * side || spans.size() != index.nodes.size() ||
		(!kinds.empty() && kinds.size() != index.tris.size()) || page.header.base_material >= index.materials.size())
		return fail(error, where + "collision sizes do not fit");
	const auto shift = [&](int axis) { return place.world_space ? float(page.header.origin[axis]) : 0.f; };
	const float dx = shift(0), dy = shift(1), dz = shift(2);
	out.verts.resize(heights.size());
	for (std::uint32_t i = 0; i < heights.size(); ++i)
		out.verts[i] = {dx + float(i / side * index.header.quad_size), dy + heights[i], dz + float(i % side * index.header.quad_size)};
	out.tris.resize(index.tris.size());
	for (std::size_t i = 0; i < out.tris.size(); ++i)
	{
		const std::uint32_t kind = kinds.empty() ? page.header.base_material : kinds[i];
		if (kind >= index.materials.size())
			return fail(error, where + "unknown material");
		const auto& t = index.tris[i];
		out.tris[i] = {{t[0] + place.first_vertex, t[1] + place.first_vertex, t[2] + place.first_vertex},
			materials[kind] | std::uint32_t(sector) << 16};
	}
	out.nodes = index.nodes;
	const float base = dy + page.header.min_y;
	for (std::size_t i = 0; i < spans.size(); ++i)
	{
		auto& node = out.nodes[i];
		node.center[0] += dx;
		node.center[2] += dz;
		for (auto* link : {&node.pos, &node.neg})
			if (*link & 1)
				*link += place.first_triangle << 1;
		node.center[1] = base + float(spans[i].low + spans[i].high) * (tree_unit / 2);
		node.extents[1] = float(spans[i].high - spans[i].low) * (tree_unit / 2);
	}
	return true;
}
}
