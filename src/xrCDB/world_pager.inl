// Included by xrCDB.cpp, after OPCODE and CDB allocator definitions.
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include "../xrCore/frame_loads.h"
#include "../xrCore/jobs.h"
#include "../xrCore/rt_lzo1x.h"
#include "world_levels.h"

namespace CDB
{
WorldMaterial* world_material = nullptr;

namespace
{
namespace wf = world_format;

size_t world_decompress(void* to, size_t to_size, const void* from, size_t from_size)
{
	lzo_uint size = to_size;
	const int result = lzo1x_decompress_safe(static_cast<const lzo_bytep>(from), from_size, static_cast<lzo_bytep>(to), &size, nullptr);
	return result == LZO_E_OK ? size : 0;
}

// Of the vertices the first 2^21 places belong to the ground
constexpr u32 world_ground_slots = 256, world_ground_verts = 1u << 21;

struct WorldLoad
{
	u32 ai_slot = 0; // taken for this load, 0: no AI nodes wanted
	u32 ai_nodes = 0, ai_crc = 0;
	std::string ai_error;
	u32 ai_user = 0; // WorldAi::number() when it began
	bool ai_done = false;
	std::shared_ptr<WorldAiWork> ai_work;
	wf::Collision solid; // only of a near page
	std::shared_ptr<WorldDrawPage> draw;
	std::shared_ptr<WorldGrass> grass; // only of a near page, and only if the level has grass
	std::string error;
};

// Height of the ground in each grass slot, and at which corners of it grass may grow: not where a triangle of
// another material than grass touches. World metres
std::shared_ptr<WorldGrass> world_grass_slots(const wf::Index& index, const wf::Page& page, const wf::Collision& solid,
	const std::vector<u16>& grass_materials)
{
	constexpr float step = float(WorldGrass::step);
	auto out = std::make_shared<WorldGrass>();
	const s32 side = s32(index.header.page_size) / WorldGrass::step;
	out->x = s32(page.header.origin[0]);
	out->z = s32(page.header.origin[2]);
	out->side = u32(side);
	out->base = float(page.header.origin[1]) + page.header.min_y;
	out->slots.resize(size_t(side) * side);
	std::vector<u8> bare(size_t(side + 1) * (side + 1));
	for (const auto& t : solid.tris)
	{
		float low[3] = {flt_max, flt_max, flt_max}, high[3] = {-flt_max, -flt_max, -flt_max};
		for (const u32 id : t.verts)
			for (int axis = 0; axis < 3; ++axis)
			{
				low[axis] = _min(low[axis], solid.verts[id][axis]);
				high[axis] = _max(high[axis], solid.verts[id][axis]);
			}
		const float x0 = (low[0] - float(out->x)) / step, x1 = (high[0] - float(out->x)) / step;
		const float z0 = (low[2] - float(out->z)) / step, z1 = (high[2] - float(out->z)) / step;
		const u16 y0 = u16(clampr(floorf((low[1] - out->base) / WorldGrass::unit), 0.f, 65535.f));
		const u16 y1 = u16(clampr(ceilf((high[1] - out->base) / WorldGrass::unit), 0.f, 65535.f));
		for (s32 z = _max(s32(floorf(z0)), 0); z < _min(s32(ceilf(z1)), side); ++z)
			for (s32 x = _max(s32(floorf(x0)), 0); x < _min(s32(ceilf(x1)), side); ++x)
			{
				auto& slot = out->slots[size_t(z) * side + x];
				slot.low = _min(slot.low, y0);
				slot.high = _max(slot.high, y1);
			}
		if (std::find(grass_materials.begin(), grass_materials.end(), u16(t.data)) == grass_materials.end())
			for (s32 z = _max(s32(ceilf(z0)), 0); z <= _min(s32(floorf(z1)), side); ++z)
				for (s32 x = _max(s32(ceilf(x0)), 0); x <= _min(s32(floorf(x1)), side); ++x)
					bare[size_t(z) * (side + 1) + x] = 1;
	}
	for (s32 z = 0; z < side; ++z)
		for (s32 x = 0; x < side; ++x)
		{
			auto& slot = out->slots[size_t(z) * side + x];
			if (slot.low > slot.high)
				slot = {0, 0, 0}; // no ground
			for (int corner = 0; corner < 4; ++corner)
				if (bare[size_t(z + corner / 2) * (side + 1) + x + corner % 2])
					slot.grows &= ~(1 << corner);
		}
	return out;
}

bool world_ranges(const wf::Index& index, const std::vector<wf::DrawRange>& from, u32 base, u32 limit, bool skirt,
	std::vector<WorldDrawPage::Range>& to)
{
	for (const auto& r : from)
	{
		const u64 count = u64(r.count) + (skirt ? r.skirt_count : 0);
		if (r.material >= index.materials.size() || r.first + count > limit || count % 3)
			return false;
		if (count)
			to.push_back({r.material, base + r.first, u32(count / 3)});
	}
	return true;
}

// The mesh of a page as one vertex buffer with all LODs that were read
bool world_draw(const wf::Index& index, const wf::Page& page, u32 first_lod, WorldDrawPage& out, std::string& error)
{
	const auto bad = [&](LPCSTR what)
	{
		error = "world page " + std::to_string(page.header.x) + "," + std::to_string(page.header.z) + ": " + what;
		return false;
	};
	if (page.header.base_material >= index.materials.size())
		return bad("unknown base material");
	const u32 lods = u32(index.lods.size());
	std::vector<u16> own[wf::max_lods];
	std::vector<wf::DrawRange> ranges[wf::max_lods];
	for (u32 lod = first_lod; lod < lods; ++lod)
	{
		if (!page.section(wf::Kind::terrain_ib, lod, world_decompress, own[lod], error) ||
			!page.section(wf::Kind::terrain_ranges, lod, world_decompress, ranges[lod], error))
			return false;
		out.own_indices |= !own[lod].empty();
	}
	std::vector<wf::Vertex> vertices;
	for (u32 lod = first_lod; lod < lods; ++lod)
	{
		const auto& shape = index.lods[lod];
		const u32 shape_indices = shape.grid_indices + shape.skirt_indices;
		if (!page.section(wf::Kind::terrain_vb, lod, world_decompress, vertices, error))
			return false;
		if (vertices.size() != shape.vertices)
			return bad("vertex count does not fit");
		auto& to = out.lods[lod];
		to.first_vertex = u32(out.vertices.size());
		to.vertices = shape.vertices;
		out.vertices.insert(out.vertices.end(), vertices.begin(), vertices.end());
		u32 base = shape.byte_offset / 2;
		if (out.own_indices)
		{
			base = u32(out.indices.size());
			const auto* shared = reinterpret_cast<const u16*>(index.indices.data() + shape.byte_offset);
			if (own[lod].empty())
				out.indices.insert(out.indices.end(), shared, shared + shape_indices);
			else
				out.indices.insert(out.indices.end(), own[lod].begin(), own[lod].end());
			for (size_t i = base; i < out.indices.size(); ++i)
				if (out.indices[i] >= shape.vertices)
					return bad("index outside the vertices");
		}
		if (own[lod].empty())
			to.ranges.push_back({page.header.base_material, base, shape_indices / 3});
		else if (ranges[lod].empty() || !world_ranges(index, ranges[lod], base, u32(own[lod].size()), true, to.ranges))
			return bad("bad draw range");
	}
	if (first_lod == 0)
	{
		std::vector<wf::DrawRange> skin;
		if (!page.section(wf::Kind::overlay_vb, 0, world_decompress, out.skin, error) ||
			!page.section(wf::Kind::overlay_ranges, 0, world_decompress, skin, error))
			return false;
		if (!world_ranges(index, skin, 0, u32(out.skin.size()), false, out.skin_ranges))
			return bad("bad road range");
	}
	return true;
}

// The normal of an AI node. Level ground has the slope 0, that is -0 as a normal, and pvCompress makes a wall of a -0: paths then
// led up and down instead of ahead. Not by "== 0": /fp:fast does not keep the sign of a zero apart
static u16 pack_ai_plane(float a, float b, float c)
{
	return pvCompress(Fvector().set(fabsf(a) > 1e-6f ? a : 0.f, b, fabsf(c) > 1e-6f ? c : 0.f));
}
// In a job: the AI nodes of a page that was read in full, into the slot that was taken for it
void world_ai_nodes(const wf::Index& index, const wf::Page& page, const WorldAi& ai, WorldLoad& out)
{
	std::vector<u8> bytes;
	std::vector<float> heights;
	world_ai::Tile tile;
	if (!page.section(wf::Kind::ai_tile, 0, world_decompress, bytes, out.ai_error) ||
		!page.section(wf::Kind::heights, 0, world_decompress, heights, out.ai_error) || !tile.parse(bytes, out.ai_error))
		return;
	const s32 x = page.header.x, z = page.header.z;
	const auto* entry = ai.world.tile(x, z);
	const u32 posts = index.header.quads + 1;
	if (!entry || entry->kind != tile.header.kind || entry->free_cells != tile.header.free_cells || heights.size() != size_t(posts) * posts)
	{
		out.ai_error = "the tile does not fit its index";
		return;
	}
	world_ai::Ground ground;
	ground.heights = heights.data();
	ground.quads = index.header.quads;
	ground.quad_size = float(index.header.quad_size);
	ground.origin_y = float(page.header.origin[1]);
	auto* nodes = ai.nodes() + size_t(out.ai_slot) * world_ai::slot_nodes;
	world_ai::expand_tile(tile, x, z, ground, ai.range, pack_ai_plane, nodes);
	out.ai_nodes = tile.header.free_cells;
	out.ai_crc = wf::crc32(nodes, WorldAi::slot_bytes);
	out.ai_done = ai.run(out.ai_user, *out.ai_work, nodes, tile);
}
}

WorldAi::~WorldAi()
{
	if (block)
		VirtualFree(block, 0, MEM_RELEASE);
}

bool WorldAi::reserve()
{
	if (!block)
	{
		// The addresses of all slots, memory for the empty one; the others get theirs when they are first used
		auto* memory = static_cast<world_ai::Node*>(VirtualAlloc(nullptr, slots * slot_bytes, MEM_RESERVE, PAGE_READWRITE));
		if (!memory)
			return false;
		if (!VirtualAlloc(memory, slot_bytes, MEM_COMMIT, PAGE_READWRITE))
		{
			VirtualFree(memory, 0, MEM_RELEASE);
			return false;
		}
		world_ai::Tile nothing;
		nothing.header.kind = world_ai::TileKind::absent;
		world_ai::expand_tile(nothing, 0, 0, {}, range, pack_ai_plane, memory);
		block = memory;
	}
	return true;
}

void WorldAi::attach(WorldAiUser* to, u32 frame)
{
	R_ASSERT2(!user, "two level graphs on one paged world");
	std::unique_lock<std::shared_mutex> lock(user_lock);
	for (const auto& [key, tile] : tiles)
		state[tile.slot] = {false, _max(frame, 1u)};
	tiles.clear();
	any_leaving = false;
	user = to;
	++user_number;
	online.clear();
	std::lock_guard<std::mutex> asking(ask_lock);
	asks.clear();
}

void WorldAi::detach(WorldAiUser* from)
{
	std::unique_lock<std::shared_mutex> lock(user_lock);
	if (user == from)
		user = nullptr;
}

bool WorldAi::run(u32 for_number, WorldAiWork& work, const world_ai::Node* nodes, const world_ai::Tile& tile) const
{
	std::shared_lock<std::shared_mutex> lock(user_lock);
	if (!user || user_number != for_number)
		return false;
	work.run(nodes, &tile);
	return true;
}

u32 WorldAi::free_slot(u32 frame, bool urgent) const
{
	u32 best = 0;
	for (u32 i = 1; i < slots; ++i)
		if (!state[i].used && (!state[i].frame || frame > state[i].frame + (urgent ? 2 : rest_frames)) &&
			(!best || state[i].frame < state[best].frame))
			best = i;
	return best;
}

u32 WorldAi::take(u32 frame, bool urgent)
{
	const u32 slot = block ? free_slot(frame, urgent) : 0;
	if (!slot)
		return 0;
	no_memory = !VirtualAlloc(block + size_t(slot) * world_ai::slot_nodes, slot_bytes, MEM_COMMIT, PAGE_READWRITE);
	if (no_memory)
		return 0;
	state[slot].used = true;
	return slot;
}

void WorldAi::publish(const Key& key, u32 slot, WorldAiWork& work)
{
	tiles[key] = {slot, false};
	if (user)
		user->ai_tile_in(entry(key), slot, work);
}

void WorldAi::leave(const Key& key)
{
	if (const auto it = tiles.find(key); it != tiles.end())
		it->second.leaving = any_leaving = true;
}

void WorldAi::stay(const Key& key)
{
	if (const auto it = tiles.find(key); it != tiles.end())
		it->second.leaving = false;
}

void WorldAi::drop_leaving(u32 frame)
{
	if (!any_leaving)
		return;
	any_leaving = false;
	for (auto it = tiles.begin(); it != tiles.end();)
	{
		if (!it->second.leaving) { ++it; continue; }
		const u32 slot = it->second.slot;
		if (user)
			user->ai_tile_out(entry(it->first), slot);
		state[slot] = {false, _max(frame, 1u)};
		++dropped;
		Msg("[RSG-WORLD] event=ai_drop page=%d,%d slot=%u frame=%u", it->first.first, it->first.second, slot, frame);
		it = tiles.erase(it);
	}
}

void WorldAi::around(const Fvector& at, std::vector<Key>& to) const
{
	const float size = float(world_ai::page_metres), x = at.x + offset.x, z = at.z + offset.z;
	if (!_finite(x) || !_finite(z) || fabsf(x) > 1e6f || fabsf(z) > 1e6f)
		return;
	const s32 page_x = s32(floorf(x / size)), page_z = s32(floorf(z / size));
	for (s32 j = page_z - 1; j <= page_z + 1; ++j)
		for (s32 i = page_x - 1; i <= page_x + 1; ++i)
			to.push_back({i, j});
}

WorldAiReply WorldAi::ask(u32 who, const std::vector<Fvector>& at, u32 frame)
{
	using Is = WorldAiReply::Is;
	std::vector<Key> pages;
	for (const auto& p : at)
		around(p, pages);
	std::sort(pages.begin(), pages.end());
	pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
	// Pages without an AI map, or outside the world, are not waited for
	const bool here = std::all_of(pages.begin(), pages.end(), [&](const Key& key)
	{
		const auto* const tile = world.tile(key.first, key.second);
		return !tile || tile->kind == world_ai::TileKind::absent || (resident(key) && !leaves(key));
	});
	std::lock_guard<std::mutex> lock(ask_lock);
	const auto it = asks.find(who);
	if (it == asks.end())
	{
		if (here)
			return {};
		asks[who] = {std::move(pages), frame, frame, Is::asked, false};
		return {Is::asked, 0, true};
	}
	Ask& a = it->second;
	a.seen = frame;
	if (a.pages != pages) // A-Life moved him meanwhile
	{
		a.pages = std::move(pages);
		a.answer = Is::asked;
	}
	WorldAiReply reply{here ? Is::ready : a.answer, frame - a.first, false};
	if (reply.is == Is::ready)
	{
		reply.news = true;
		asks.erase(it); // his pages stay for pin_frames, by then he is among those that are online
	}
	else if (reply.is == Is::full && !a.told)
		reply.news = a.told = true;
	return reply;
}

bool open_world_files(LPCSTR level_rsgworld, WorldFiles& to, std::string& error)
{
	to = {};
	CInifile ini(level_rsgworld, TRUE, TRUE, FALSE);
	if (!ini.line_exist("world", "index") || !ini.line_exist("world", "offset"))
		return wf::fail(error, "level.rsgworld needs index and offset");
	to.offset = ini.r_fvector3("world", "offset");
	if (to.offset.x != floorf(to.offset.x) || to.offset.z != floorf(to.offset.z))
		return wf::fail(error, "offset x and z must be whole metres");
	const shared_str file = ini.r_string_wb("world", "index"); // in quotes: a plain value loses its spaces
	to.name = file.c_str();

	// The second of the two that open it gets what the first one has, as long as that is alive
	static std::mutex lock;
	static std::string last_name, last_ai_error;
	static bool last_had_ai = false;
	static Fvector last_offset;
	static std::weak_ptr<const wf::Index> last_index;
	static std::weak_ptr<WorldAi> last_ai;
	std::lock_guard<std::mutex> guard(lock);
	// The level graph keeps the AI map only, not the index. If it opens first, the index is gone when the pager comes: it is read
	// again then, but the AI map has to stay the same one, or the pager fills one that nobody reads and nobody gets his ground
	std::shared_ptr<WorldAi> known_ai;
	if (to.name == last_name && to.offset.x == last_offset.x && to.offset.y == last_offset.y && to.offset.z == last_offset.z)
	{
		to.index = last_index.lock();
		to.ai = last_ai.lock();
		to.ai_error = last_ai_error;
		if (to.index && (to.ai || !last_had_ai))
		{
			Msg("[RSG-WORLD] event=files index=shared ai=%s", to.ai ? "shared" : "none");
			return true;
		}
		known_ai = to.ai;
		to.index = nullptr;
		to.ai = nullptr;
		to.ai_error.clear();
	}

	std::ifstream stream(to.name, std::ios::binary | std::ios::ate);
	if (!stream)
		return wf::fail(error, "world index: cannot open " + to.name);
	const u64 size = u64(stream.tellg());
	if (size < sizeof(wf::IndexHeader) || size > (u64(1) << 31))
		return wf::fail(error, "world index: bad file size");
	std::vector<u8> bytes(static_cast<size_t>(size));
	stream.seekg(0);
	if (!stream.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size)))
		return wf::fail(error, "world index: read failed");
	auto index = std::make_shared<wf::Index>();
	const auto cut = to.name.find_last_of("/\\");
	index->folder = cut == std::string::npos ? std::string() : to.name.substr(0, cut + 1);
	if (!index->parse(bytes, error))
		return false;
	auto ai = known_ai ? nullptr : std::make_shared<WorldAi>();
	if (known_ai)
		to.ai = known_ai;
	else if (ai->world.parse(bytes, to.ai_error) && ai->world.present())
	{
		ai->offset = to.offset;
		ai->range.low = index->header.box_min[1] - 1.f;
		ai->range.size = _max(index->header.box_max[1] + 1.f - ai->range.low, 1.f);
		to.ai = ai;
	}
	to.index = index;
	last_name = to.name;
	last_offset = to.offset;
	last_index = to.index;
	last_ai = to.ai;
	last_had_ai = to.ai != nullptr;
	Msg("[RSG-WORLD] event=files index=new ai=%s", known_ai ? "shared" : to.ai ? "new" : "none");
	last_ai_error = to.ai_error;
	return true;
}
}
#include "world_objects.inl"
namespace CDB
{

// The whole world in cells of some 32 m, always in memory (world.wmh next to the index, tools/worldcook/coarse.py):
// the answer to rays beyond the loaded pages, and how high ground can be where a page is not loaded.
struct WorldCoarse
{
	struct Header
	{
		char magic[8];
		u8 world_id[16]; // that of the index
		s32 x0, z0; // world metres of the first post
		u32 step, posts_x, posts_z, crc; // crc: of all that follows
	};
	static_assert(sizeof(Header) == 48);
	Header head{};
	std::vector<float> y, top; // of the posts; the highest ground in a cell. Rows run along x
	std::vector<u8> material; // of the cells
	float low = 0.f, high = 0.f;

	u32 cells_x() const { return head.posts_x - 1; }
	u32 cells_z() const { return head.posts_z - 1; }

	LPCSTR load(const std::string& path, const wf::Index& index)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file.is_open())
			return "no world.wmh";
		if (!file.read(reinterpret_cast<char*>(&head), sizeof(head)) || memcmp(head.magic, "RSGWMH1", 8))
			return "not a coarse world";
		if (memcmp(head.world_id, index.header.world_id, sizeof(head.world_id)))
			return "of another world";
		if (!head.step || index.header.page_size % head.step || head.posts_x < 2 || head.posts_z < 2 || head.posts_x > 4096 ||
			head.posts_z > 4096 || cells_x() * cells_z() * 2 > world_tris_max)
			return "bad size";
		y.resize(size_t(head.posts_x) * head.posts_z);
		top.resize(size_t(cells_x()) * cells_z());
		material.resize(top.size());
		u32 crc = 0;
		const auto part = [&](void* to, size_t bytes)
		{
			if (!file.read(static_cast<char*>(to), std::streamsize(bytes)))
				return false;
			crc = wf::crc32(to, bytes, crc);
			return true;
		};
		if (!part(y.data(), y.size() * sizeof(float)) || !part(top.data(), top.size() * sizeof(float)) ||
			!part(material.data(), material.size()) || crc != head.crc)
			return "truncated or damaged";
		for (const u8 m : material)
			if (m >= index.materials.size())
				return "unknown material";
		low = *std::min_element(y.begin(), y.end()) - 1.f;
		high = *std::max_element(top.begin(), top.end()) + 1.f;
		return nullptr;
	}

	// Two triangles to a cell, parted from its corner of least x and z, facing up. World metres
	void corners(u32 tri, Fvector (&v)[3]) const
	{
		const u32 cell = tri / 2, cx = cell % cells_x(), cz = cell / cells_x();
		const auto post = [&](u32 x, u32 z)
		{
			return Fvector().set(float(head.x0 + s32(x * head.step)), y[size_t(z) * head.posts_x + x], float(head.z0 + s32(z * head.step)));
		};
		v[0] = post(cx, cz);
		v[1] = tri & 1 ? post(cx + 1, cz + 1) : post(cx, cz + 1);
		v[2] = tri & 1 ? post(cx + 1, cz) : post(cx + 1, cz + 1);
	}
};

// One owner thread (level load, then CLevel::OnFrame); Stream jobs only fill their own WorldLoad. Queries hold a
// WorldRoots while they walk it. A slot is written again only when every WorldRoots that had it is gone and
// slot_rest_frames have passed, because results keep triangle numbers for a moment after the query.
struct WorldPager
{
	static constexpr u32 slots_max = world_ground_slots, slot_rest_frames = 120;
	static constexpr float guard = 24.f;
	static constexpr u32 near_jobs = 4;
	// From world_levels.h, set by take_levels() at the start of each update
	float near_load = world_levels::collision_least, near_keep = near_load + world_levels::collision_cache;
	float far_load = world_levels::chunk().draw, far_keep = far_load + world_levels::chunk().cache;
	u32 far_jobs = world_levels::chunk().jobs;
	bool tight = false, levels_told = false;
	// Pages far from the actor that are kept for the objects on them: at most so many, held so long after the last
	// object left. Slots: some 100 near pages (world_levels.h), as many that rest after a teleport, the pins. 9 pages for a squad far from all
	// others: 14 of those
	static constexpr u32 pin_max = 128, pin_jobs = 4, pin_frames = 300;
	static constexpr float pin_reach = 8.f, held_reach = 2.f;
	static constexpr u32 coarse_generation = world_coarse_generation;
	// Objects: solid within object_load (5 x 5 pages and more) as far as the places go round, the nearest first; whoever is
	// nearer by object_gain takes the place of another. Models: read when one of them is to be drawn
	static constexpr float object_load = 256.f, object_keep = 352.f, object_gain = 64.f;
	static constexpr u32 object_jobs = 3, model_jobs = 8, model_keep = 3600, model_step = 8;
	using Key = std::pair<s32, s32>; // x, z
	using Clock = std::chrono::steady_clock;

	struct Request { JobHandle job; std::shared_ptr<WorldLoad> load; bool full; Clock::time_point start; };
	struct Solid { u32 slot, tag; std::shared_ptr<const OPCODE_Model> tree; u32 since; std::shared_ptr<const WorldGrass> grass; };
	struct Pin { u32 count = 0, seen = 0; }; // objects on it now, 0: AI next to it needs it; the last frame it was needed
	struct Slot { bool used = false; u32 frame = 0; u64 published = 0; };
	struct Objects { ObjectPool::Place place; u32 tag; std::shared_ptr<const OPCODE_Model> tree; u32 since; }; // no tree: nothing solid
	struct ObjectRequest { JobHandle job; std::shared_ptr<ObjectLoad> load; ObjectPool::Place place; Clock::time_point start; };
	struct ModelLoad { WorldModel model; std::string error; bool good = false; };
	struct ModelRequest { JobHandle job; std::shared_ptr<ModelLoad> load; };
	struct Model { std::shared_ptr<const WorldModel> mesh; u32 seen = 0; bool rejected = false; };

	std::shared_ptr<const wf::Index> index;
	std::vector<u16> materials;
	std::vector<u16> grass_materials; // those of them on which grass grows; empty: a level without grass
	u16 sector = 0;
	Fvector offset{}; // world = level + offset
	Fbox box;
	Fvector* verts = nullptr;
	TRI* tris = nullptr;
	u32 page_verts = 0, page_tris = 0;

	std::shared_ptr<const WorldRoots> roots = std::make_shared<WorldRoots>(); // atomic access
	std::shared_ptr<const WorldDrawSet> drawn; // atomic access
	std::shared_ptr<const std::vector<u16>> template_indices;
	std::map<Key, Solid> solid;
	std::map<Key, std::shared_ptr<const WorldDrawPage>> meshes;
	std::map<Key, Request> requests;
	std::map<Key, bool> rejected;
	std::unique_ptr<ObjectPool> pool; // null: a world without objects
	SolidCache solid_models;
	std::vector<u16> object_materials; // by Index::game_materials
	std::map<Key, Objects> objects;
	std::map<Key, ObjectRequest> object_requests;
	std::map<Key, u32> objects_rejected; // the number of the set since which nobody waits for them
	wf::ObjectOwners owners; // whose objects are near a point
	std::vector<Model> models; // by asset
	std::map<u32, ModelRequest> model_requests;
	std::vector<std::pair<float, u32>> models_wanted;
	u32 objects_loaded = 0, objects_evicted = 0, objects_waiting = 0, models_loaded = 0, models_missing = 0, next_models = 0;
	size_t model_bytes = 0;
	float object_ms = 0.f;
	std::map<Key, Pin> pins;
	std::map<Key, u32> pin_count; // scratch
	u32 pin_refused = 0, pin_loads = 0, pin_most = 0;
	std::map<Key, u32> ai_pin_count; // the pages around everybody who is online with AI
	std::vector<Key> ai_pages; // scratch
	u32 ai_pin_refused = 0;
	std::map<Key, Pin> object_pins; // pages whose objects are kept: their box is near a body, the page itself may not be
	std::map<Key, u32> object_pin_count;
	u32 object_pin_refused = 0, object_pin_most = 0;
	std::shared_ptr<WorldAi> ai; // null: a world without an AI map. Filled only when a level graph uses it
	std::map<Key, u32> ai_seen; // the checksum of the nodes of every page that was ever loaded
	std::map<Key, bool> ai_rejected;
	u32 ai_loaded = 0, ai_again = 0, ai_different = 0, ai_no_slot = 0;
	u32 ai_known_user = 0; // WorldAi::number() that the last update saw
	u32 ai_bare = 0; // how often ground was found without its AI nodes
	std::unique_ptr<const WorldCoarse> coarse;
	Slot slots[slots_max];
	// Of the page whose triangles lie in a slot; 0: none, or being written. A triangle number is good only with this
	std::atomic<u32> generation[slots_max] = {};
	u32 last_generation[slots_max] = {};
	mutable std::atomic<u32> stale = 0, held = 0; // numbers asked for after their page left; bodies held without ground
	std::vector<std::pair<u64, std::weak_ptr<const WorldRoots>>> old_roots;
	u64 published = 1;
	CancelToken token;
	u32 loaded_near = 0, loaded_far = 0, evicted = 0, guarded = 0, reused = 0, frame = 0, next_report = 0;
	float worst_ms = 0.f;

	// Time from one update to the next in steps of 0.1 ms: of this report, and of all since the first 300 frames
	u32 times[2][1000] = {}, updates = 0;
	float longest[2] = {};
	Clock::time_point last_update;

	float slowest_percent(const u32 (&count)[1000], u32& over_60fps) const
	{
		u32 total = 0, above = 0;
		over_60fps = 0;
		for (u32 i = 0; i < 1000; ++i)
		{
			total += count[i];
			if (i >= 167) over_60fps += count[i];
		}
		for (u32 i = 1000; i--;)
			if ((above += count[i]) * 100 > total)
				return float(i + 1) * .1f;
		return 0.f;
	}

	~WorldPager()
	{
		frame_loads::paged = false;
		u32 slow;
		const float percent = slowest_percent(times[1], slow);
		Msg("[RSG-WORLD] event=frames slowest_1_percent_ms=%.1f longest_ms=%.1f over_16.7ms=%u of=%u", percent, longest[1], slow, updates);
		jobs_cancel_group(token);
		for (auto& [key, request] : requests)
		{
			jobs_wait(std::move(request.job));
			if (request.load->ai_slot)
				ai->give_back(request.load->ai_slot);
		}
		for (auto& [key, request] : object_requests)
			jobs_wait(std::move(request.job));
		for (auto& [asset, request] : model_requests)
			jobs_wait(std::move(request.job));
		if (ai)
		{
			for (const auto& [key, s] : solid)
				ai->leave(key);
			const u32 resident = ai->count();
			ai->drop_leaving(frame);
			if (ai_loaded)
				ai_report("ai_close", resident);
		}
		if (pool)
			Msg("[RSG-WORLD] event=close_objects loads=%u evicted=%u rejected=%u models=%u pins_most=%u", objects_loaded, objects_evicted, u32(objects_rejected.size()), models_loaded, object_pin_most);
		Msg("[RSG-WORLD] event=close near_loads=%u far_loads=%u evicted=%u guard=%u rejected=%u reused=%u stale=%u held=%u pin_loads=%u pins_most=%u", loaded_near, loaded_far,
			evicted, guarded, u32(rejected.size()), reused, u32(stale), u32(held), pin_loads, pin_most);
	}

	bool open(LPCSTR path)
	{
		const auto refuse = [](LPCSTR why) { Msg("! [RSG-WORLD] event=open result=FAIL reason=%s", why); return false; };
		WorldFiles files;
		std::string error;
		if (!open_world_files(path, files, error))
			return refuse(error.c_str());
		offset = files.offset;
		const auto opened = files.index;
		const std::string& file = files.name;
		if (!files.ai_error.empty())
			Msg("! [RSG-WORLD] event=ai result=FAIL reason=%s", files.ai_error.c_str());
		ai = files.ai;
		for (const auto& m : opened->materials)
		{
			u16 bits = 0;
			if (!memchr(m.name, 0, sizeof(m.name)) || !memchr(m.game_material, 0, sizeof(m.game_material)))
				return refuse("unterminated material name");
			if (!world_material || !world_material(m.game_material, bits))
			{
				Msg("! [RSG-WORLD] event=material name=%s reason=unknown", m.game_material);
				if (!world_material || !world_material("default", bits))
					return refuse("no default material");
			}
			materials.push_back(bits);
			if (strstr(m.game_material, "grass") && FS.exist("$level$", "level.details"))
				grass_materials.push_back(bits);
		}
		for (const auto& lod : opened->lods)
			if (lod.index_bytes != 2 || lod.byte_offset % 2 || lod.vertices > 65535)
				return refuse("LOD needs 16-bit indices");
		index = opened;
		auto far_ground = std::make_unique<WorldCoarse>();
		std::string far_file = file.c_str();
		far_file.replace(far_file.size() > 4 ? far_file.size() - 4 : 0, std::string::npos, ".wmh");
		if (LPCSTR why = far_ground->load(far_file, *index))
			Msg("! [RSG-WORLD] event=coarse result=FAIL reason=%s file=%s: rays end at the loaded pages", why, far_file.c_str());
		else
		{
			Msg("[RSG-WORLD] event=coarse step=%um cells=%ux%u", far_ground->head.step, far_ground->cells_x(), far_ground->cells_z());
			coarse = std::move(far_ground);
		}
		page_verts = (index->header.quads + 1) * (index->header.quads + 1);
		page_tris = u32(index->tris.size());
		if (!page_tris || page_tris > world_ground_tris / slots_max || page_verts > world_ground_verts / slots_max)
			return refuse("too many triangles in a page");
		const auto* shared = reinterpret_cast<const u16*>(index->indices.data());
		template_indices = std::make_shared<const std::vector<u16>>(shared, shared + index->indices.size() / 2);
		drawn = std::make_shared<WorldDrawSet>(WorldDrawSet{template_indices, {}, index, {}});
		open_objects();
		const auto& h = index->header;
		box.min.set(h.box_min[0], h.box_min[1], h.box_min[2]).sub(offset);
		box.max.set(h.box_max[0], h.box_max[1], h.box_max[2]).sub(offset);
		// Room for whoever stands or flies above the highest ground, and the limit of the spatial tree
		box.min.y -= 100.f;
		box.max.y += 500.f;
		for (int axis = 0; axis < 3; axis += 2)
		{
			box.min[axis] = _max(box.min[axis], -wf::half_size_limit + 64.f);
			box.max[axis] = _min(box.max[axis], wf::half_size_limit - 64.f);
		}
		Msg("[RSG-WORLD] event=open index=%s pages=%ux%u page=%um offset=%.3f,%.3f,%.3f box=%.0f,%.0f,%.0f..%.0f,%.0f,%.0f",
			file.c_str(), h.pages_x, h.pages_z, h.page_size, VPUSH(offset), VPUSH(box.min), VPUSH(box.max));
		return true;
	}

	void open_objects()
	{
		if (!index->has_objects())
			return;
		for (const auto& m : index->game_materials)
		{
			u16 bits = 0;
			if (!world_material || (!world_material(m.name, bits) && !world_material("default", bits)))
				bits = 0;
			object_materials.push_back(u16(bits | (m.flags & 3) << 14));
		}
		pool = std::make_unique<ObjectPool>();
		models.resize(index->asset_info.size());
		owners.build(*index);
		u64 count = 0;
		for (const auto& p : index->page_objects)
			count += p.count;
		Msg("[RSG-WORLD] event=objects count=%u models=%u materials=%u places=%u reach=%.0f", u32(count), u32(models.size()),
			u32(index->asset_materials.size()), ObjectPool::tri_pieces * ObjectPool::piece, world_object_reach);
	}

	// The index says that something on the page may be solid, and it can be read
	const wf::PageObjects* solid_objects(const Key& key) const
	{
		const auto* on = pool ? index->objects(key.first, key.second) : nullptr;
		return on && on->solid && on->solid_tris && !objects_rejected.count(key) ? on : nullptr;
	}

	// Pages that have solid objects within reach of a place, level metres. Any thread. The same page may come more than once
	template <class Found>
	void objects_near(float x, float z, float reach, Found&& found) const
	{
		owners.near_point(*index, double(x) + offset.x, double(z) + offset.z, reach, [&](s32 px, s32 pz, float d) { found(Key{px, pz}, d); });
	}

	// From the box of its objects and not from the page: a building reaches over the rim
	float object_distance(const Key& key, const Fvector& at) const
	{
		return wf::ObjectOwners::distance(*index->objects(key.first, key.second), double(at.x) + offset.x, double(at.z) + offset.z);
	}

	bool lacks_objects(const Key& key) const { return solid_objects(key) && !objects.count(key); }

	void retire_objects(std::map<Key, Objects>::iterator it)
	{
		if (it->second.tree)
			pool->rest(it->second.place, _max(frame, 1u), published + 1);
		objects.erase(it);
		++objects_evicted;
	}

	// False: no place. Then those of a page much further away become free, in some frames or at once if it must be
	bool request_objects(const Key& key, const Fvector& at, bool urgent, bool& changed)
	{
		const auto* on = solid_objects(key);
		ObjectPool::Place place;
		while (!pool->take(on->solid_tris, on->solid_vertices, place))
		{
			// The furthest of those no body needs; if there is none, of the others: bodies there are held still then
			auto furthest = objects.end();
			const float least = object_distance(key, at) + (urgent ? 1.f : object_gain);
			std::pair<bool, float> most{false, 0.f};
			for (auto it = objects.begin(); it != objects.end(); ++it)
				if (const float d = object_distance(it->first, at); it->second.tree && d > least)
					if (const std::pair<bool, float> now{!object_pins.count(it->first), d}; furthest == objects.end() || now > most)
					{
						most = now;
						furthest = it;
					}
			if (furthest == objects.end() || (!urgent && !pool->resting.empty()))
				return false; // what rests already may do
			retire_objects(furthest);
			changed = true;
			return false;
		}
		auto& r = object_requests[key];
		r.place = place;
		r.start = Clock::now();
		r.load = std::make_shared<ObjectLoad>();
		r.job = jobs_run([index = index, key, place, load = r.load, this, now = sector]()
		{
			world_solid_objects(*index, key, solid_models, object_materials.data(), now, offset, verts, tris, place, *load);
		}, {JobPriority::Stream, &token, "world objects"});
		return true;
	}

	bool take_objects(std::map<Key, ObjectRequest>::iterator it, const Fvector& at)
	{
		const Key key = it->first;
		auto& r = it->second;
		jobs_wait(std::move(r.job));
		const auto done = Clock::now();
		auto& load = *r.load;
		bool added = false;
		if (!load.error.empty())
		{
			Msg("! [RSG-WORLD] event=reject_objects page=%d,%d reason=%s", key.first, key.second, load.error.c_str());
			objects_rejected[key] = u32(published) + 1;
			added = true; // nobody waits for them any more
		}
		else if (object_distance(key, at) <= object_keep || object_pins.count(key))
		{
			std::shared_ptr<OPCODE_Model> tree;
			u32 tag = 0;
			if (load.nodes)
			{
				tree = std::make_shared<OPCODE_Model>();
				if (tree->Adopt(load.nodes, load.count))
				{
					load.nodes = nullptr;
					tag = pool->give_generation(r.place) * world_tris_max;
				}
				else
					tree = nullptr;
			}
			const float ms = std::chrono::duration<float, std::milli>(done - r.start).count();
			object_ms = _max(object_ms, ms);
			++objects_loaded;
			Msg("[RSG-WORLD] event=load_objects page=%d,%d triangles=%u distance=%.0f pages=%u places_used=%u ms=%.1f", key.first, key.second,
				tree ? load.count + 1 : 0, object_distance(key, at), u32(objects.size()) + 1, pool->used_tris(), ms);
			if (!tree)
				pool->mark(r.place, 0);
			objects[key] = {r.place, tag, tree, u32(published) + 1};
			object_requests.erase(it);
			return true;
		}
		pool->mark(r.place, 0); // never published
		object_requests.erase(it);
		return added;
	}

	// The objects right here must be solid now, whatever it costs
	void guard_objects(const Key& key, const Fvector& at, bool& changed)
	{
		if (!pool || !lacks_objects(key))
			return;
		for (u32 turn = 0; turn < 64 && !object_requests.count(key); ++turn)
		{
			bool gave = false;
			if (request_objects(key, at, true, gave) || (!gave && pool->resting.empty()))
				break;
			// What was given up is free as soon as no query looks at a set that had it
			if (gave)
				publish_roots();
			wake_places(0);
		}
		if (const auto it = object_requests.find(key); it != object_requests.end())
			changed |= take_objects(it, at);
		else
			Msg("! [RSG-WORLD] event=no_place page=%d,%d objects are not solid, pages=%u", key.first, key.second, u32(objects.size()));
	}

	void wake_places(u32 rest_frames)
	{
		old_roots.erase(std::remove_if(old_roots.begin(), old_roots.end(), [](const auto& r) { return r.second.expired(); }), old_roots.end());
		u64 oldest = published;
		for (const auto& r : old_roots)
			oldest = _min(oldest, r.first);
		pool->wake(oldest, frame, rest_frames);
	}

	void publish_roots()
	{
		auto next = std::make_shared<WorldRoots>();
		for (const auto& [key, s] : solid)
		{
			next->trees.push_back({s.tree, s.tag});
			next->pages.push_back(key);
			next->since.push_back(s.since);
			next->grass.push_back(s.grass);
		}
		std::map<Key, u32> in = objects_rejected;
		for (const auto& [key, o] : objects)
		{
			in[key] = o.since;
			if (o.tree)
				next->trees.push_back({o.tree, o.tag});
		}
		for (const auto& [key, since] : in)
		{
			next->objects.push_back(key);
			next->objects_since.push_back(since);
		}
		next->number = u32(published) + 1;
		old_roots.push_back({published, std::atomic_load(&roots)});
		std::atomic_store(&roots, std::shared_ptr<const WorldRoots>(std::move(next)));
		++published;
		// Only now: until here a query could still find the pages that left
		for (u32 i = 0; i < slots_max; ++i)
			if (!slots[i].used)
				generation[i].store(0, std::memory_order_release);
		if (pool)
			pool->forget();
	}

	// Models: takes what was read, asks for the nearest that are to be drawn, drops what was not wanted for a minute.
	// True: the renderer needs to know
	bool update_models(const Fvector& at, bool pages_changed)
	{
		bool changed = false;
		for (auto it = model_requests.begin(); it != model_requests.end();)
		{
			if (!jobs_done(it->second.job)) { ++it; continue; }
			jobs_wait(std::move(it->second.job));
			auto& model = models[it->first];
			auto& load = *it->second.load;
			if (load.good)
			{
				model.mesh = std::shared_ptr<const WorldModel>(it->second.load, &load.model);
				model_bytes += load.model.vertices.size() * sizeof(wf::Vertex) + load.model.indices.size() * 2;
				++models_loaded;
				changed = true;
			}
			else
			{
				Msg("! [RSG-WORLD] event=reject_model number=%u reason=%s", it->first, load.error.c_str());
				model.rejected = true;
			}
			it = model_requests.erase(it);
		}
		if (!pages_changed && frame < next_models && !(changed && !models_wanted.empty()))
			return changed;
		if (pages_changed || frame >= next_models)
		{
			next_models = frame + model_step;
			models_wanted.clear();
			const u32 now = frame + 1;
			for (const auto& [key, page] : meshes)
			{
				if (!page->objects)
					continue;
				const float d = _max(distance(key, at) - 160.f, 0.f); // an object may reach so far over the rim of its page
				for (const auto& o : page->objects->items)
				{
					if (o.radius * world_object_reach * 1.15f < d)
						break; // the others are smaller
					auto& model = models[o.asset];
					if (model.seen == now || model.rejected)
						continue;
					const float away = o.centre.distance_to(at);
					if (away > o.radius * (world_object_reach * 1.15f + 1.f))
						continue;
					model.seen = now;
					if (!model.mesh && !model_requests.count(o.asset))
						models_wanted.push_back({away - o.radius, o.asset});
				}
			}
			std::sort(models_wanted.begin(), models_wanted.end(), [](const auto& a, const auto& b) { return a > b; });
			for (auto& model : models)
				if (model.mesh && model.seen + model_keep < now)
				{
					model_bytes -= model.mesh->vertices.size() * sizeof(wf::Vertex) + model.mesh->indices.size() * 2;
					model.mesh = nullptr;
					changed = true;
				}
		}
		while (!models_wanted.empty() && model_requests.size() < model_jobs)
		{
			const u32 asset = models_wanted.back().second;
			models_wanted.pop_back();
			if (models[asset].mesh || model_requests.count(asset))
				continue;
			auto& r = model_requests[asset];
			r.load = std::make_shared<ModelLoad>();
			r.job = jobs_run([index = index, asset, load = r.load]()
			{
				load->good = world_model(*index, asset, load->model, load->error);
			}, {JobPriority::Stream, &token, "world model"});
		}
		models_missing = u32(models_wanted.size() + model_requests.size());
		return changed;
	}

	float distance(const Key& key, const Fvector& at) const
	{
		const float size = float(index->header.page_size);
		const float x0 = float(key.first) * size - offset.x, z0 = float(key.second) * size - offset.z;
		const float dx = _max(_max(x0 - at.x, at.x - x0 - size), 0.f), dz = _max(_max(z0 - at.z, at.z - z0 - size), 0.f);
		return sqrtf(dx * dx + dz * dz);
	}

	static void work(const wf::Index& index, Key key, bool full, const std::vector<u16>& materials,
		const std::vector<u16>& grass_materials, u16 sector, const Fvector& offset, const WorldAi* ai, WorldLoad& out)
	{
		wf::Reader reader(index);
		wf::Page page;
		auto draw = std::make_shared<WorldDrawPage>();
		if (!reader.read(key.first, key.second, !full, page, out.error))
			return;
		if (full && !wf::hydrate_collision(index, page, world_decompress, materials.data(), sector, out.solid, out.error, {true, 0, 0}))
			return;
		if (!world_draw(index, page, full ? 0 : 1, *draw, out.error))
			return;
		if (std::string fault; !world_draw_objects(index, page, offset, draw->objects, fault))
			Msg("! [RSG-WORLD] event=reject_placements page=%d,%d reason=%s", key.first, key.second, fault.c_str()); // the ground is good
		draw->x = key.first;
		draw->z = key.second;
		draw->origin.set(float(page.header.origin[0]), float(page.header.origin[1]), float(page.header.origin[2]));
		draw->box.min.set(0.f, page.header.min_y - page.header.skirt_depth, 0.f);
		draw->box.max.set(float(index.header.page_size), page.header.max_y + 1.f, float(index.header.page_size));
		if (full && !grass_materials.empty() && index.header.page_size % WorldGrass::step == 0)
			out.grass = world_grass_slots(index, page, out.solid, grass_materials);
		if (out.ai_slot)
			world_ai_nodes(index, page, *ai, out); // the ground is good without it
		out.draw = std::move(draw);
	}

	void request(const Key& key, bool full, bool urgent = false)
	{
		auto& r = requests[key];
		r.full = full;
		r.start = Clock::now();
		r.load = std::make_shared<WorldLoad>();
		if (full && (!nobody_waits() || graph_seen()) && (wants_ai(key) || (ai && ai->used() && ai->leaves(key)))) // those that leave may be gone when this is read
		{
			r.load->ai_slot = ai->take(frame, urgent);
			if (r.load->ai_slot)
			{
				r.load->ai_user = ai->number();
				r.load->ai_work = ai->reader()->ai_tile_work(WorldAi::entry(key));
			}
			else if (!ai_no_slot++)
				Msg("! [RSG-WORLD] event=ai_no_slot page=%d,%d resident=%u", key.first, key.second, ai->count());
		}
		r.job = jobs_run([index = index, key, full, load = r.load, this]()
		{
			work(*index, key, full, materials, grass_materials, sector, offset, ai.get(), *load);
		}, {JobPriority::Stream, &token, "world page"});
	}

	// The page has AI nodes, somebody reads them, and they are not here
	bool wants_ai(const Key& key) const
	{
		if (!ai || !ai->used() || ai->resident(key) || ai_rejected.count(key))
			return false;
		const auto* tile = ai->world.tile(key.first, key.second);
		return tile && tile->kind != world_ai::TileKind::absent;
	}

	// The same for a page whose ground is here: it is read once more, as soon as there is a slot
	bool lacks_ai(const Key& key) const { return wants_ai(key) && ai->has_free(frame); }

	// RSG_AI_NODES=10 plants a fault: nobody waits for the AI nodes of ground that came before the level graph. And the ground
	// does come first then, whoever was first: until the update after the first ground the level graph is not seen
	static bool nobody_waits()
	{
		static const bool planted = []
		{
			char text[16] = {};
			const DWORD length = GetEnvironmentVariableA("RSG_AI_NODES", text, sizeof(text));
			return length && length < sizeof(text) && atoi(text) == 10;
		}();
		return planted;
	}

	// An update has seen the level graph that reads now. Before that, ground without nodes is no fault: they come in that update
	bool graph_seen() const { return ai && ai->used() && ai->number() == ai_known_user; }

	// Somebody is about to stand on the page: what it lacks has to come now
	bool needs_ai(const Key& key) const { return !nobody_waits() && lacks_ai(key); }

	// Ground is never without its nodes as long as somebody reads them. Each time it is, is counted, the first is told
	void bare_ground(const Key& key, LPCSTR where)
	{
		if (!graph_seen() || !solid.count(key) || !wants_ai(key))
			return;
		if (!ai_bare++)
			Msg("! [RSG-WORLD] event=ai_bare page=%d,%d at=%s frame=%u: ground without AI nodes", key.first, key.second, where, frame);
	}

	// The ground of the page is solid: its AI nodes too
	void take_ai(const Key& key, WorldLoad& load)
	{
		if (!ai)
			return;
		ai->stay(key);
		const u32 slot = load.ai_slot;
		if (!slot)
			return;
		load.ai_slot = 0;
		if (!load.ai_done || ai->resident(key) || !ai->used() || ai->number() != load.ai_user)
		{
			ai->give_back(slot);
			if (!load.ai_error.empty())
			{
				Msg("! [RSG-WORLD] event=ai_reject page=%d,%d reason=%s", key.first, key.second, load.ai_error.c_str());
				ai_rejected[key] = true;
			}
			return;
		}
		// What came to the page since the load began is worked out in a job too; seldom, so it is waited for
		while (!ai->reader()->ai_tile_ready(WorldAi::entry(key), *load.ai_work))
			jobs_wait(jobs_run([work = load.ai_work, nodes = ai->nodes() + size_t(slot) * world_ai::slot_nodes]() { work->run(nodes, nullptr); },
				{JobPriority::Stream, nullptr, "world ai borders"}));
		ai->publish(key, slot, *load.ai_work);
		++ai_loaded;
		const auto [seen, first_time] = ai_seen.emplace(key, load.ai_crc);
		const bool same = seen->second == load.ai_crc;
		ai_again += !first_time;
		ai_different += !same;
		Msg("%s[RSG-WORLD] event=ai_load page=%d,%d slot=%u nodes=%u frame=%u resident=%u again=%d same=%d", same ? "" : "! ", key.first, key.second,
			slot, load.ai_nodes, frame, ai->count(), first_time ? 0 : 1, same ? 1 : 0);
	}

	void ai_report(LPCSTR event, u32 resident) const
	{
		Msg("[RSG-WORLD] event=%s frame=%u resident=%u loads=%u drops=%u again=%u different=%u rejected=%u no_slot=%u bare=%u empty_reads=%u outside_reads=%u",
			event, frame, resident, ai_loaded, ai->dropped, ai_again, ai_different, u32(ai_rejected.size()), ai_no_slot, ai_bare, u32(ai->empty_reads), u32(ai->outside_reads));
	}

	Slot* free_slot(bool urgent)
	{
		old_roots.erase(std::remove_if(old_roots.begin(), old_roots.end(), [](const auto& r) { return r.second.expired(); }), old_roots.end());
		u64 oldest = published;
		for (const auto& r : old_roots)
			oldest = _min(oldest, r.first);
		Slot* best = nullptr;
		for (auto& slot : slots)
			if (!slot.used && slot.published <= oldest && (!slot.frame || frame > slot.frame + (urgent ? 2 : slot_rest_frames)) &&
				(!best || slot.frame < best->frame))
				best = &slot;
		return best;
	}

	// Copies the collision of a page into a slot. False: no slot is free yet
	bool put_solid(const Key& key, WorldLoad& load, bool urgent)
	{
		Slot* slot = free_slot(urgent);
		if (!slot)
			return false;
		const u32 number = u32(slot - slots), first_vertex = number * page_verts, first_tri = number * page_tris;
		static_assert(sizeof(wf::CollisionTri) == sizeof(TRI) && sizeof(wf::CollisionNode) == sizeof(AABBNoLeafNode));
		const u32 count = u32(load.solid.nodes.size());
		auto* nodes = CALLOC(AABBNoLeafNode, count);
		if (!nodes)
			return false;
		for (auto& node : load.solid.nodes)
		{
			node.center[0] -= offset.x;
			node.center[1] -= offset.y;
			node.center[2] -= offset.z;
			node.extents[1] += 0.002f; // the height offset need not be a multiple of the box step
			for (auto* link : {&node.pos, &node.neg})
				if (*link & 1)
					*link += first_tri << 1;
		}
		CopyMemory(nodes, load.solid.nodes.data(), count * sizeof(*nodes));
		auto tree = std::make_shared<OPCODE_Model>();
		if (!tree->Adopt(nodes, count))
		{
			CFREE(nodes);
			return false;
		}
		// A slow reader of the old page (resolve) sees the generation change
		generation[number].store(0, std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_seq_cst);
		for (u32 i = 0; i < page_verts; ++i)
		{
			const auto& v = load.solid.verts[i];
			verts[first_vertex + i].set(v[0] - offset.x, v[1] - offset.y, v[2] - offset.z);
		}
		for (u32 i = 0; i < page_tris; ++i)
		{
			const auto& t = load.solid.tris[i];
			TRI& to = tris[first_tri + i];
			for (int k = 0; k < 3; ++k)
				to.verts[k] = t.verts[k] + first_vertex;
			to.dummy = t.data;
		}
		slot->used = true;
		const u32 generation_before = last_generation[number];
		const u32 now = last_generation[number] = last_generation[number] % (coarse_generation - 1) + 1;
		generation[number].store(now, std::memory_order_release);
		if (generation_before)
		{
			StaticTri gone;
			++reused;
			if (resolve(int(generation_before * world_tris_max + first_tri), gone))
				Msg("! [RSG-WORLD] event=reuse result=FAIL slot=%u: a triangle of the old page is still found", number);
			else
				--stale; // this question does not count
		}
		if (load.grass)
		{
			load.grass->x -= s32(offset.x);
			load.grass->z -= s32(offset.z);
			load.grass->base -= offset.y;
		}
		solid[key] = {number, now * world_tris_max, std::move(tree), u32(published) + 1, std::move(load.grass)};
		return true;
	}

	bool resolve(int id, StaticTri& to) const
	{
		const u32 tri = u32(id) % world_tris_max, wanted = u32(id) / world_tris_max;
		if (id >= 0 && wanted == coarse_generation && coarse && tri / 2 < coarse->material.size())
		{
			coarse_tri(tri, to.v, to.dummy);
			to.verts[0] = to.verts[1] = to.verts[2] = 0;
			to.id = id;
			return true;
		}
		const std::atomic<u32>* now = nullptr; // the generation of the place
		if (tri < slots_max * page_tris)
			now = &generation[tri / page_tris];
		else if (pool && tri >= ObjectPool::first_tri)
			now = &pool->generation[(tri - ObjectPool::first_tri) / ObjectPool::piece];
		if (id >= 0 && wanted && now && now->load(std::memory_order_acquire) == wanted)
		{
			static_cast<TRI&>(to) = tris[tri];
			for (int i = 0; i < 3; ++i)
				to.v[i] = verts[to.verts[i]];
			to.id = id;
			std::atomic_thread_fence(std::memory_order_acquire);
			if (now->load(std::memory_order_relaxed) == wanted)
				return true;
		}
		stale += id >= 0;
		to = StaticTri();
		return false;
	}

	void coarse_tri(u32 tri, Fvector (&v)[3], u32& data) const
	{
		coarse->corners(tri, v);
		for (auto& p : v)
			p.sub(offset);
		data = materials[coarse->material[tri / 2]] | u32(sector) << 16;
	}

	// Cell by cell along the ray, only where no page is loaded. Ground is met from above only
	bool coarse_ray(const Fvector& from, const Fvector& dir, float range, RESULT& to) const
	{
		if (!coarse)
			return false;
		const auto& h = coarse->head;
		const float step = float(h.step), size_x = step * float(coarse->cells_x()), size_z = step * float(coarse->cells_z());
		const Fvector p{from.x + offset.x - float(h.x0), from.y + offset.y, from.z + offset.z - float(h.z0)};
		float t = 0.f, end = range;
		const auto clip = [&](float at, float d, float lo, float hi)
		{
			if (fabsf(d) < 1e-9f)
				return at >= lo && at <= hi;
			const float a = (lo - at) / d, b = (hi - at) / d;
			t = _max(t, _min(a, b));
			end = _min(end, _max(a, b));
			return t < end;
		};
		if (!clip(p.x, dir.x, 0.f, size_x) || !clip(p.z, dir.z, 0.f, size_z) || !clip(p.y, dir.y, coarse->low, coarse->high))
			return false;
		const auto active = std::atomic_load(&roots);
		const s32 pages_per = s32(index->header.page_size / h.step);
		s32 cx = clampr(s32((p.x + dir.x * t) / step), 0, s32(coarse->cells_x()) - 1), cz = clampr(s32((p.z + dir.z * t) / step), 0, s32(coarse->cells_z()) - 1);
		const s32 sx = dir.x > 0.f ? 1 : -1, sz = dir.z > 0.f ? 1 : -1;
		const auto border = [step](float at, float d, s32 cell) { return fabsf(d) < 1e-9f ? flt_max : (float(cell + (d > 0.f)) * step - at) / d; };
		const s32 first_x = s32(floorf(float(h.x0) / float(index->header.page_size))), first_z = s32(floorf(float(h.z0) / float(index->header.page_size)));
		Key page{INT_MAX, INT_MAX};
		bool loaded = false;
		while (t < end)
		{
			const float next_x = border(p.x, dir.x, cx), next_z = border(p.z, dir.z, cz), next = _min(end, _min(next_x, next_z));
			const Key here{first_x + cx / pages_per, first_z + cz / pages_per}; // the first post lies on a page corner
			if (here != page)
			{
				page = here;
				loaded = std::binary_search(active->pages.begin(), active->pages.end(), page);
			}
			const u32 cell = u32(cz) * coarse->cells_x() + u32(cx);
			if (!loaded && _min(p.y + dir.y * t, p.y + dir.y * next) <= coarse->top[cell] + .1f)
				for (u32 half = 0; half < 2; ++half)
				{
					Fvector v[3], e1, e2, pv, tv, qv;
					u32 data;
					coarse_tri(cell * 2 + half, v, data);
					e1.sub(v[1], v[0]);
					e2.sub(v[2], v[0]);
					pv.crossproduct(dir, e2);
					const float det = e1.dotproduct(pv);
					if (det < 1e-9f)
						continue;
					tv.sub(from, v[0]);
					const float a = tv.dotproduct(pv) / det;
					qv.crossproduct(tv, e1);
					const float b = dir.dotproduct(qv) / det, r = e2.dotproduct(qv) / det;
					if (a < -1e-4f || b < -1e-4f || a + b > 1.0002f || r <= 0.f || r > range)
						continue;
					to.id = int(coarse_generation * world_tris_max + cell * 2 + half);
					to.range = r;
					to.u = a;
					to.v = b;
					for (int i = 0; i < 3; ++i)
						to.verts[i] = v[i];
					to.dummy = data;
					return true;
				}
			if (next_x <= next_z)
				cx += sx;
			else
				cz += sz;
			if (cx < 0 || cz < 0 || cx >= s32(coarse->cells_x()) || cz >= s32(coarse->cells_z()))
				break;
			t = _max(t, next);
		}
		return false;
	}

	// Level metres: ground can not be higher here
	float top_at(float x, float z, const wf::PageEntry& entry) const
	{
		if (coarse)
		{
			const auto& h = coarse->head;
			const s32 cx = s32(floorf((x + offset.x - float(h.x0)) / float(h.step))), cz = s32(floorf((z + offset.z - float(h.z0)) / float(h.step)));
			if (cx >= 0 && cz >= 0 && cx < s32(coarse->cells_x()) && cz < s32(coarse->cells_z()))
				return coarse->top[size_t(cz) * coarse->cells_x() + size_t(cx)] - offset.y;
		}
		return entry.max_y - offset.y;
	}

	// Where objects with physics or AI are now, or will be shortly: their pages load and stay, wherever the actor is, and so do
	// the objects that reach there from other pages
	void pin(const Fvector* at, u32 count)
	{
		const float size = float(index->header.page_size);
		pin_count.clear();
		object_pin_count.clear();
		for (u32 i = 0; i < count; ++i)
		{
			const float wx = at[i].x + offset.x, wz = at[i].z + offset.z;
			if (!_finite(wx) || !_finite(wz) || fabsf(wx) > 1e6f || fabsf(wz) > 1e6f)
				continue;
			for (s32 z = s32(floorf((wz - pin_reach) / size)); z <= s32(floorf((wz + pin_reach) / size)); ++z)
				for (s32 x = s32(floorf((wx - pin_reach) / size)); x <= s32(floorf((wx + pin_reach) / size)); ++x)
					if (index->find(x, z))
						++pin_count[{x, z}];
			objects_near(at[i].x, at[i].z, pin_reach, [&](const Key& key, float) { ++object_pin_count[key]; });
		}
		const auto away = [&](const Key& key) { return distance(key, focus) > near_load; };
		hold(pins, pin_count, pin_refused, pin_most, "pin_limit", away);
		if (ai && ai->used())
		{
			answer_asks(away);
			ai_pages.clear();
			for (const auto& p : ai->online)
				ai->around(p, ai_pages);
			ai_pin_count.clear();
			for (const Key& key : ai_pages)
				if (index->find(key.first, key.second))
					++ai_pin_count[key];
			hold(pins, ai_pin_count, ai_pin_refused, pin_most, "ai_pin_limit", away, false);
		}
		hold(object_pins, object_pin_count, object_pin_refused, object_pin_most, "object_pin_limit",
			[&](const Key& key) { return object_distance(key, focus) > object_load; });
	}

	// Who in A-Life wants to go online gets all his pages or none. They load like all pinned ones; WorldAi::ask sees them come
	template <class Away>
	void answer_asks(Away away_from)
	{
		static const bool full = strstr(Core.Params, "-rsg_ai_full") != nullptr; // tests: there is never a place far away
		using Is = WorldAiReply::Is;
		std::lock_guard<std::mutex> lock(ai->ask_lock);
		if (ai->asks.empty())
			return;
		u32 far_pins = 0;
		for (const auto& [key, pin] : pins)
			far_pins += away_from(key);
		for (auto it = ai->asks.begin(); it != ai->asks.end();)
		{
			auto& ask = it->second;
			if (frame > ask.seen + WorldAi::ask_frames)
			{
				Msg("[RSG-WORLD] event=ask_forgotten id=%u frame=%u asked=%u seen=%u told=%d", it->first, frame, ask.first, ask.seen, int(ask.told));
				it = ai->asks.erase(it);
				continue;
			}
			++it;
			u32 more = 0;
			bool here = true;
			for (const Key& key : ask.pages)
				if (index->find(key.first, key.second))
				{
					more += !pins.count(key) && away_from(key);
					here &= rejected.count(key) || (solid.count(key) && !wants_ai(key));
				}
			if (more && (full || far_pins + more > pin_max))
			{
				ask.answer = Is::full;
				continue;
			}
			far_pins += more;
			for (const Key& key : ask.pages)
				if (index->find(key.first, key.second))
					pins[key].seen = frame;
			ask.answer = here ? Is::ready : Is::asked;
		}
	}

	// bodies: they stand on those pages. Else AI next to them needs them, and they give way to a body
	template <class Away>
	void hold(std::map<Key, Pin>& to, const std::map<Key, u32>& now, u32& refused_before, u32& most, LPCSTR event, Away away_from, bool bodies = true)
	{
		u32 far_pins = 0, refused = 0;
		for (auto& [key, pin] : to)
		{
			far_pins += away_from(key);
			const auto it = now.find(key);
			if (bodies)
				pin.count = it == now.end() ? 0 : it->second;
			if (it != now.end())
				pin.seen = frame;
		}
		for (const auto& [key, count] : now)
		{
			if (to.count(key))
				continue;
			if (away_from(key))
			{
				if (far_pins >= pin_max)
				{
					// Who has a page keeps it, whoever comes later; but not for nobody
					auto least = to.end();
					for (auto it = to.begin(); it != to.end(); ++it)
						if (!it->second.count && (bodies || it->second.seen < frame) && (least == to.end() || it->second.seen < least->second.seen) && away_from(it->first))
							least = it;
					if (least == to.end())
					{
						++refused;
						continue;
					}
					to.erase(least);
					--far_pins;
				}
				++far_pins;
			}
			to[key] = {bodies ? count : 0, frame};
		}
		most = _max(most, far_pins);
		if (refused != refused_before)
			Msg("%s[RSG-WORLD] event=%s pages_without_place=%u pinned=%u limit=%u: %s", refused ? "! " : "", event, refused, far_pins, pin_max,
				bodies ? "bodies there are held still" : "no AI nodes there for those who are online next to them");
		refused_before = refused;
	}

	template <class Away>
	void let_go(std::map<Key, Pin>& from, Away away_from)
	{
		u32 far_pins = 0;
		for (auto it = from.begin(); it != from.end();)
			if (frame > it->second.seen + pin_frames)
				it = from.erase(it);
			else
				far_pins += away_from((it++)->first);
		// More than there is place for, after a teleport of the actor: first those without a body
		for (const bool with_bodies : {false, true})
			for (auto it = from.begin(); far_pins > pin_max && it != from.end();)
				if ((with_bodies || !it->second.count) && away_from(it->first))
					it = from.erase(it), --far_pins;
				else
					++it;
	}

	// On a load, before a body is made there: the ground around a place and what stands on it are there on return, whatever it
	// costs. They are pinned like those of any body, pin() goes on with it. False: no place left, the body will be held
	bool ensure(const Fvector& from, const Fvector& at, u32 now_frame)
	{
		const float size = float(index->header.page_size), wx = at.x + offset.x, wz = at.z + offset.z;
		if (!_finite(wx) || !_finite(wz) || fabsf(wx) > 1e6f || fabsf(wz) > 1e6f)
			return true; // pin() leaves it out too
		now_frame = _max(now_frame, frame);
		bool has_place = true;
		ensured_pages.clear();
		ensured_objects.clear();
		// Without a place among the pinned, or tried in vain a moment ago: no wait. Each body there would wait again
		const auto keep = [&](std::map<Key, Pin>& to, std::map<Key, u32>& vain, std::vector<Key>& missing_keys, const Key& key, bool missing, auto&& away_from)
		{
			auto it = to.find(key);
			if (it == to.end())
			{
				u32 far_pins = 0;
				if (away_from(key))
					for (const auto& [other, pin] : to)
						far_pins += away_from(other);
				if (far_pins >= pin_max)
				{
					has_place = false;
					return;
				}
				it = to.emplace(key, Pin()).first;
			}
			it->second.seen = now_frame;
			if (!missing)
				return;
			if (const auto tried = vain.find(key); tried != vain.end() && now_frame < tried->second)
				has_place = false;
			else if (std::find(missing_keys.begin(), missing_keys.end(), key) == missing_keys.end())
				missing_keys.push_back(key);
		};
		for (s32 z = s32(floorf((wz - pin_reach) / size)); z <= s32(floorf((wz + pin_reach) / size)); ++z)
			for (s32 x = s32(floorf((wx - pin_reach) / size)); x <= s32(floorf((wx + pin_reach) / size)); ++x)
				if (const Key key{x, z}; index->find(x, z))
				{
					keep(pins, pages_in_vain, ensured_pages, key, !solid.count(key) && !rejected.count(key),
						[&](const Key& k) { return distance(k, from) > near_load; });
					// The ground is here and its AI nodes are not
					if (solid.count(key) && needs_ai(key) && std::find(ensured_pages.begin(), ensured_pages.end(), key) == ensured_pages.end())
						ensured_pages.push_back(key);
				}
		objects_near(at.x, at.z, pin_reach, [&](const Key& key, float)
		{
			keep(object_pins, objects_in_vain, ensured_objects, key, lacks_objects(key), [&](const Key& k) { return object_distance(k, from) > object_load; });
		});
		if (!ensured_pages.empty() || !ensured_objects.empty() || from.distance_to_xz(focus) > guard)
		{
			const auto begin = Clock::now();
			const u32 before = loaded_near, objects_before = objects_loaded;
			ensuring = true;
			update(from, now_frame);
			ensuring = false;
			for (const Key& key : ensured_pages)
				if (!solid.count(key) && !rejected.count(key))
				{
					pages_in_vain[key] = now_frame + pin_frames;
					has_place = false;
				}
			for (const Key& key : ensured_objects)
				if (lacks_objects(key))
				{
					objects_in_vain[key] = now_frame + pin_frames;
					has_place = false;
				}
			++ensure_waits;
			Msg("[RSG-WORLD] event=ensure at=%.1f,%.1f,%.1f distance=%.0f pages=%u objects=%u place=%d ms=%.1f", VPUSH(at), at.distance_to_xz(from),
				loaded_near - before, objects_loaded - objects_before, has_place ? 1 : 0, std::chrono::duration<float, std::milli>(Clock::now() - begin).count());
		}
		ensured_pages.clear();
		ensured_objects.clear();
		bare_ground({s32(floorf(wx / size)), s32(floorf(wz / size))}, "spawn");
		++ensure_bodies;
		ensure_refused += !has_place;
		return has_place;
	}

	// The finest mesh of a page that was far, pinned or not, is not read yet
	bool complete(const Key& key) const
	{
		const auto it = meshes.find(key);
		return it != meshes.end() && !it->second->lods[0].ranges.empty() && solid.count(key) && !lacks_ai(key);
	}

	// The player's step and how far people are online now; both may change at any time
	void take_levels(const Fvector& at)
	{
		const auto& chunk = world_levels::chunk();
		const float online = world_levels::online_distance;
		u32 far_pins = 0;
		for (const auto& pin : pins)
			far_pins += distance(pin.first, at) > world_levels::collision_tight;
		tight = far_pins > (tight ? world_levels::pins_few : world_levels::pins_many);
		const float near_now = world_levels::collision_radius(online, tight), far_now = _max(chunk.draw, near_now);
		const float keep_now = _max(far_now + chunk.cache, near_now + world_levels::collision_cache);
		if (levels_told && near_now == near_load && far_now == far_load && keep_now == far_keep && chunk.jobs == far_jobs)
			return;
		levels_told = true;
		near_load = near_now;
		near_keep = near_now + world_levels::collision_cache;
		far_load = far_now;
		far_keep = keep_now;
		far_jobs = chunk.jobs;
		Msg("[RSG-WORLD] event=reach chunk=%d online=%.0f collision=%.0f/%.0f draw=%.0f/%.0f jobs=%u far_pins=%u", world_levels::chunk_step(), online,
			near_load, near_keep, far_load, far_keep, far_jobs, far_pins);
	}

	void update(const Fvector& at, u32 now_frame, bool first = false)
	{
		if (!_finite(at.x) || !_finite(at.y) || !_finite(at.z))
			return;
		frame_loads::scope step(frame_loads::step, "world pager update");
		const auto begin = Clock::now();
		auto lap_start = begin;
		const auto lap = [&lap_start]
		{
			const auto now = Clock::now();
			const float ms = std::chrono::duration<float, std::milli>(now - lap_start).count();
			lap_start = now;
			return ms;
		};
		const u32 guarded_before = guarded;
		if (now_frame == frame + 1 && ++updates > 300)
		{
			const float ms = std::chrono::duration<float, std::milli>(begin - last_update).count();
			for (u32 i = 0; i < 2; ++i)
			{
				++times[i][_min(u32(ms * 10.f), 999u)];
				longest[i] = _max(longest[i], ms);
			}
		}
		last_update = begin;
		frame = _max(now_frame, frame);
		bool solid_changed = false, draw_changed = false;
		focus = at;
		take_levels(at);
		if (ai)
			ai->kept = near_keep;
		let_go(pins, [&](const Key& key) { return distance(key, at) > near_load; });
		let_go(object_pins, [&](const Key& key) { return object_distance(key, at) > object_load; });

		// 1. Leave what is too far
		for (auto it = solid.begin(); it != solid.end();)
		{
			if (distance(it->first, at) <= near_keep || pins.count(it->first)) { ++it; continue; }
			auto& slot = slots[it->second.slot];
			slot = {false, _max(frame, 1u), published + 1};
			Msg("[RSG-WORLD] event=evict page=%d,%d slot=%u", it->first.first, it->first.second, it->second.slot);
			if (ai)
				ai->leave(it->first);
			it = solid.erase(it);
			++evicted;
			solid_changed = true;
		}
		for (auto it = objects.begin(); it != objects.end();)
		{
			const auto gone = it++;
			if (object_distance(gone->first, at) <= object_keep || object_pins.count(gone->first))
				continue;
			retire_objects(gone);
			solid_changed = true;
		}
		for (auto it = meshes.begin(); it != meshes.end();)
		{
			if (distance(it->first, at) <= far_keep) { ++it; continue; }
			it = meshes.erase(it);
			draw_changed = true;
		}

		const float leave_ms = lap();

		// 2. Take what is ready
		const auto take = [&](std::map<Key, Request>::iterator it, bool urgent)
		{
			const Key key = it->first;
			auto& r = it->second;
			jobs_wait(std::move(r.job)); // ended, or needed now
			const auto done = Clock::now();
			const auto forget = [&]
			{
				if (r.load->ai_slot)
					ai->give_back(r.load->ai_slot);
				requests.erase(it);
			};
			if (!r.load->draw)
			{
				Msg("! [RSG-WORLD] event=reject page=%d,%d reason=%s", key.first, key.second, r.load->error.c_str());
				rejected[key] = true;
			}
			else if (distance(key, at) <= (r.full ? near_keep : far_keep) || (r.full && pins.count(key)))
			{
				const bool new_solid = r.full && !solid.count(key), pinned = distance(key, at) > near_load;
				if (new_solid && !put_solid(key, *r.load, urgent))
				{
					if (urgent || !waiting_for_slot)
						Msg("! [RSG-WORLD] event=no_slot page=%d,%d resident=%u", key.first, key.second, u32(solid.size()));
					waiting_for_slot = true;
					forget(); // asked for again later
					return;
				}
				waiting_for_slot = false;
				solid_changed |= new_solid;
				if (r.full)
					take_ai(key, *r.load);
				if (distance(key, at) <= far_keep && (r.full || !meshes.count(key)))
				{
					auto& page = *r.load->draw;
					page.origin.sub(offset);
					page.box.min.add(page.origin);
					page.box.max.add(page.origin);
					meshes[key] = r.load->draw;
					draw_changed = true;
				}
				++(r.full ? loaded_near : loaded_far);
				pin_loads += new_solid && pinned;
				if (r.full)
					Msg("[RSG-WORLD] event=load page=%d,%d slot=%u frame=%u resident=%u meshes=%u guard=%d pin=%d ms=%.2f", key.first, key.second,
						solid[key].slot, frame, u32(solid.size()), u32(meshes.size()), urgent ? 1 : 0, pinned ? 1 : 0,
						std::chrono::duration<float, std::milli>(done - r.start).count());
			}
			forget();
		};
		u32 taken = 0;
		for (auto it = requests.begin(); it != requests.end();)
		{
			const auto next = std::next(it);
			if (jobs_done(it->second.job) && (first || taken < 4))
			{
				taken += it->second.full ? 2 : 1;
				take(it, false);
			}
			it = next;
		}
		for (auto it = object_requests.begin(); it != object_requests.end();)
		{
			const auto next = std::next(it);
			if (jobs_done(it->second.job))
				solid_changed |= take_objects(it, at);
			it = next;
		}

		const float take_ms = lap();

		// 3. Ground right here must be there now, whatever it costs
		const auto page = [&](float v) { return s32(floorf(v / float(index->header.page_size))); };
		const float wx = at.x + offset.x, wz = at.z + offset.z;
		const auto ground_now = [&](const Key& key)
		{
			if ((solid.count(key) && !needs_ai(key)) || rejected.count(key) || !index->find(key.first, key.second))
				return;
			auto it = requests.find(key);
			if (it != requests.end() && !it->second.full)
			{
				jobs_wait(std::move(it->second.job));
				requests.erase(it);
				it = requests.end();
			}
			if (it == requests.end())
			{
				request(key, true, true);
				it = requests.find(key);
			}
			take(it, true);
			++guarded;
		};
		// The first ground is loaded before there is a level graph. Now there is one: whatever came without AI nodes gets them
		// in this update, before anybody is put on it
		const bool new_reader = ai && ai->used() && !graph_seen() && (!nobody_waits() || !solid.empty());
		if (new_reader)
		{
			ai_known_user = ai->number();
			const auto start = Clock::now();
			std::vector<Key> late;
			for (const auto& [key, r] : requests)
				if (r.full && !r.load->ai_slot && needs_ai(key))
					late.push_back(key); // began without
			for (const Key& key : late)
				take(requests.find(key), false);
			late.clear();
			for (const auto& [key, s] : solid)
				if (needs_ai(key))
					late.push_back(key);
			for (const Key& key : late)
				if (!requests.count(key))
					request(key, true, true); // all at once, then the wait
			for (const Key& key : late)
				ground_now(key);
			u32 without = 0;
			for (const auto& [key, s] : solid)
				without += wants_ai(key);
			Msg("%s[RSG-WORLD] event=ai_start result=%s frame=%u ground=%u without_ai=%u read_again=%u ms=%.1f", without ? "! " : "", without ? "FAIL" : "PASS",
				frame, u32(solid.size()), without, u32(late.size()), std::chrono::duration<float, std::milli>(Clock::now() - start).count());
		}
		for (s32 z = page(wz - guard); z <= page(wz + guard); ++z)
			for (s32 x = page(wx - guard); x <= page(wx + guard); ++x)
				ground_now({x, z});
		for (const Key& key : ensured_pages)
			ground_now(key);
		// And what stands or reaches here, whichever page it belongs to: all are asked for before the first is waited for
		if (pool)
		{
			wanted.clear();
			objects_near(at.x, at.z, guard, [&](const Key& key, float d) { if (lacks_objects(key)) wanted.push_back({d, key}); });
			for (const Key& key : ensured_objects)
				wanted.push_back({object_distance(key, at), key});
			sort_wanted();
			if (wanted.size() > 1)
				for (const auto& [d, key] : wanted)
					if (!object_requests.count(key) && !request_objects(key, at, true, solid_changed))
						break;
			for (const auto& [d, key] : wanted)
				guard_objects(key, at, solid_changed);
		}

		const float guard_ms = lap();

		// 4. Ask for the nearest that are missing
		u32 near_open = 0, far_open = 0, pin_open = 0;
		for (const auto& [key, r] : requests)
			++(!r.full ? far_open : distance(key, at) > near_load ? pin_open : near_open);
		for (const auto& [key, pin] : pins)
		{
			if (pin_open >= pin_jobs)
				break;
			if (distance(key, at) > near_load && (!solid.count(key) || lacks_ai(key)) && !requests.count(key) && !rejected.count(key))
			{
				request(key, true);
				++pin_open;
			}
		}
		if (near_open < near_jobs || far_open < far_jobs)
		{
			wanted.clear();
			for (s32 z = page(wz - far_load); z <= page(wz + far_load); ++z)
				for (s32 x = page(wx - far_load); x <= page(wx + far_load); ++x)
				{
					const Key key{x, z};
					const float d = distance(key, at);
					const bool full = d <= near_load;
					if (d > far_load || !index->find(x, z) || (full ? complete(key) : meshes.count(key) != 0))
						continue;
					if (!requests.count(key) && !rejected.count(key))
						wanted.push_back({d, key});
				}
			std::sort(wanted.begin(), wanted.end());
			for (const auto& [d, key] : wanted)
			{
				const bool full = d <= near_load;
				u32& open = full ? near_open : far_open;
				if (open < (full ? near_jobs : far_jobs))
				{
					request(key, full);
					++open;
				}
			}
		}

		if (pool)
			ask_objects(at, solid_changed);
		draw_changed |= pool && update_models(at, draw_changed);

		const float ask_ms = lap();

		// 5. Publish at once
		if (ai && ai->used() && (solid_changed || new_reader))
			for (const auto& [key, s] : solid)
				bare_ground(key, "update");
		if (solid_changed)
			publish_roots();
		if (draw_changed)
		{
			auto next = std::make_shared<WorldDrawSet>();
			next->indices = template_indices;
			for (const auto& [key, m] : meshes)
				next->pages.push_back(m);
			next->index = index;
			auto meshes_by_asset = std::make_shared<std::vector<std::shared_ptr<const WorldModel>>>(models.size());
			for (size_t i = 0; i < models.size(); ++i)
				(*meshes_by_asset)[i] = models[i].mesh;
			next->models = std::move(meshes_by_asset);
			std::atomic_store(&drawn, std::shared_ptr<const WorldDrawSet>(std::move(next)));
		}
		const float publish_ms = lap();
		const float ms = std::chrono::duration<float, std::milli>(Clock::now() - begin).count();
		worst_ms = _max(worst_ms, ms);
		if (ms > 5.f && !first && !ensuring)
			Msg("[RSG-WORLD] event=slow_update frame=%u ms=%.1f leave=%.1f take=%.1f guard=%.1f guard_pages=%u ask=%.1f publish=%.1f",
				frame, ms, leave_ms, take_ms, guard_ms, guarded - guarded_before, ask_ms, publish_ms);
		if (first || frame >= next_report)
		{
			next_report = frame + 600;
			u32 slow;
			const float percent = slowest_percent(times[0], slow);
			ZeroMemory(times[0], sizeof(times[0]));
			Msg("[RSG-WORLD] event=state frame=%u at=%.1f,%.1f,%.1f world=%.1f,%.1f resident=%u meshes=%u open=%u near_loads=%u far_loads=%u evicted=%u guard=%u rejected=%u pins=%u held=%u worst_update_ms=%.2f frame_1_percent_ms=%.1f longest_ms=%.1f",
				frame, VPUSH(at), wx, wz, u32(solid.size()), u32(meshes.size()), u32(requests.size()), loaded_near, loaded_far, evicted,
				guarded, u32(rejected.size()), u32(pins.size()), u32(held), worst_ms, percent, longest[0]);
			worst_ms = longest[0] = 0.f;
			if (ai && ai->used())
				ai_report("ai_state", ai->count());
			if (pool)
				Msg("[RSG-WORLD] event=objects_state frame=%u pages=%u open=%u waiting=%u places_used=%u of=%u vertex_places=%u loads=%u evicted=%u rejected=%u worst_load_ms=%.0f models=%u models_missing=%u model_mb=%u pins=%u",
					frame, u32(objects.size()), u32(object_requests.size()), objects_waiting, pool->used_tris(), ObjectPool::tri_pieces * ObjectPool::piece,
					pool->used_verts(), objects_loaded, objects_evicted, u32(objects_rejected.size()), object_ms, models_loaded, models_missing, u32(model_bytes >> 20), u32(object_pins.size()));
			object_ms = 0.f;
		}
	}

	void sort_wanted()
	{
		std::sort(wanted.begin(), wanted.end());
		wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
	}

	// Solid objects that reach within object_load and the pinned ones, the nearest first
	void ask_objects(const Fvector& at, bool& changed)
	{
		wake_places(slot_rest_frames);
		objects_waiting = 0;
		wanted.clear();
		const auto want = [&](const Key& key, float d)
		{
			if (lacks_objects(key) && !object_requests.count(key))
				wanted.push_back({d, key});
		};
		objects_near(at.x, at.z, object_load, want);
		for (const auto& [key, pin] : object_pins)
			want(key, object_distance(key, at));
		sort_wanted();
		for (const auto& [d, key] : wanted)
		{
			if (object_requests.size() >= object_jobs || !request_objects(key, at, false, changed))
				break;
			++objects_waiting;
		}
		objects_waiting = u32(wanted.size()) - objects_waiting;
	}

	std::vector<std::pair<float, Key>> wanted;
	bool waiting_for_slot = false;
	Fvector focus{};
	// During ensure(): what it waits for. In vain: no slot or place was free, not tried again before that frame
	bool ensuring = false;
	std::vector<Key> ensured_pages, ensured_objects;
	std::map<Key, u32> pages_in_vain, objects_in_vain;
	u32 ensure_bodies = 0, ensure_waits = 0, ensure_refused = 0;
};

std::shared_ptr<const WorldRoots> MODEL::world_roots() const
{
	return std::atomic_load(&world->roots);
}

bool MODEL::resolve_world(int id, StaticTri& to) const
{
	return world->resolve(id, to);
}

u32 MODEL::world_ground(float x, float z, bool& missing, float& top) const
{
	const auto active = world_roots();
	const float size = float(world->index->header.page_size);
	const WorldPager::Key key{s32(floorf((x + world->offset.x) / size)), s32(floorf((z + world->offset.z) / size))};
	const auto* entry = std::binary_search(active->pages.begin(), active->pages.end(), key) ? nullptr : world->index->find(key.first, key.second);
	missing = entry != nullptr;
	top = entry ? world->top_at(x, z, *entry) : -flt_max;
	// Without the objects what stands on a floor or a roof would fall through it, also where the ground is here and the
	// building belongs to another page. Above all of them it may fly on
	if (world->pool)
		world->objects_near(x, z, WorldPager::held_reach, [&](const WorldPager::Key& owner, float)
		{
			top = _max(top, world->index->objects(owner.first, owner.second)->box_max[1] - world->offset.y);
			missing |= !std::binary_search(active->objects.begin(), active->objects.end(), owner);
		});
	world->held += missing;
	return active->number;
}

void MODEL::world_came(u32& seen, xr_vector<Fbox>& to) const
{
	to.clear();
	const auto active = world_roots();
	if (active->number == seen)
		return;
	const float size = float(world->index->header.page_size);
	for (size_t i = 0; i < active->pages.size(); ++i)
		if (active->since[i] > seen)
		{
			const float x = active->pages[i].first * size - world->offset.x, z = active->pages[i].second * size - world->offset.z;
			to.push_back(Fbox().set(x, -1e4f, z, x + size, 1e4f, z + size));
		}
	for (size_t i = 0; i < active->objects.size(); ++i)
		if (active->objects_since[i] > seen)
		{
			const auto& box = *world->index->objects(active->objects[i].first, active->objects[i].second);
			const float more = WorldPager::held_reach;
			to.push_back(Fbox().set(box.box_min[0] - world->offset.x - more, -1e4f, box.box_min[2] - world->offset.z - more,
				box.box_max[0] - world->offset.x + more, 1e4f, box.box_max[2] - world->offset.z + more));
		}
	seen = active->number;
}

void MODEL::pin_world(const Fvector* at, u32 count)
{
	if (world)
		world->pin(at, count);
}

void MODEL::ray_beyond(COLLIDER& to, const Fvector& from, const Fvector& dir, float range, bool first, bool nearest) const
{
	if (first && to.r_count())
		return;
	if (nearest && to.r_count())
		range = _min(range, to.r_begin()->range);
	RESULT hit;
	if (world->coarse_ray(from, dir, range, hit))
		(nearest && to.r_count() ? *to.r_begin() : to.r_add()) = hit;
}

std::shared_ptr<const WorldDrawSet> MODEL::world_drawn() const
{
	return world ? std::atomic_load(&world->drawn) : nullptr;
}

bool MODEL::world_grass(u32& seen, std::vector<std::shared_ptr<const WorldGrass>>& to) const
{
	if (!world)
		return false;
	const auto active = world_roots();
	if (active->number == seen)
		return false;
	to.clear();
	for (const auto& page : active->grass)
		if (page)
			to.push_back(page);
	seen = active->number;
	return true;
}

// Takes the place of build_arrays and build_tree
bool MODEL::open_world(LPCSTR path, u16 sector, Fbox& box)
{
	R_ASSERT(status == S_INIT && !world);
	world = xr_new<WorldPager>();
	if (!world->open(path))
	{
		xr_delete(world);
		return false;
	}
	world->sector = sector;
	const u32 ground_verts = WorldPager::slots_max * world->page_verts, ground_tris = WorldPager::slots_max * world->page_tris;
	verts_count = int(world->pool ? world_ground_verts + ObjectPool::vert_pieces * ObjectPool::piece : ground_verts);
	tris_count = int(world->pool ? world_tris_max : ground_tris);
	// The part of the objects is not cleared: nothing reads a place before its page is in, and memory never touched costs nothing
	verts = CALLOC_RAW(Fvector, verts_count);
	tris = CALLOC_RAW(TRI, tris_count);
	ZeroMemory(verts, ground_verts * sizeof(Fvector));
	ZeroMemory(tris, ground_tris * sizeof(TRI));
	world->verts = verts;
	world->tris = tris;
	box = world->box;
	status = S_READY;
	frame_loads::paged = true;
	return true;
}

bool MODEL::ensure_world(const Fvector& focus, const Fvector& at, u32 frame)
{
	return !world || world->ensure(focus, at, frame);
}

void MODEL::world_load_begins()
{
	if (!world)
		return;
	world->pages_in_vain.clear();
	world->objects_in_vain.clear();
	world->ensure_bodies = world->ensure_waits = world->ensure_refused = 0;
	world->held = 0;
}

void MODEL::world_load_over(u32 late) const
{
	if (world)
		Msg("[RSG-WORLD] event=load_over bodies=%u waits=%u without_place=%u late=%u held=%u", world->ensure_bodies, world->ensure_waits,
			world->ensure_refused, late, u32(world->held));
}

void MODEL::update_world(const Fvector& focus, u32 frame, bool first)
{
	if (world)
		world->update(focus, frame, first);
}
}
