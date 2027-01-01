// Included by xrCDB.cpp, after OPCODE and CDB allocator definitions.
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include "../xrCore/frame_loads.h"
#include "../xrCore/jobs.h"
#include "../xrCore/rt_lzo1x.h"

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

struct WorldLoad
{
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
}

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
	static constexpr u32 slots_max = 256, slot_rest_frames = 120;
	static constexpr float near_load = 320.f, near_keep = 416.f, far_load = 1536.f, far_keep = 1664.f, guard = 24.f;
	static constexpr u32 near_jobs = 4, far_jobs = 12;
	// Pages far from the actor that are kept for the objects on them: at most so many, held so long after the last
	// object left. Slots: some 60 near pages, as many that rest after a teleport, the pins and those that rest
	static constexpr u32 pin_max = 64, pin_jobs = 4, pin_frames = 300;
	static constexpr float pin_reach = 8.f;
	static constexpr u32 coarse_generation = 511; // triangle numbers of the coarse world; pages have 1..510
	using Key = std::pair<s32, s32>; // x, z
	using Clock = std::chrono::steady_clock;

	struct Request { JobHandle job; std::shared_ptr<WorldLoad> load; bool full; Clock::time_point start; };
	struct Solid { u32 slot, tag; std::shared_ptr<const OPCODE_Model> tree; u32 since; std::shared_ptr<const WorldGrass> grass; };
	struct Pin { u32 count = 0, seen = 0; }; // objects now; the last frame there was one
	struct Slot { bool used = false; u32 frame = 0; u64 published = 0; };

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
	std::map<Key, Pin> pins;
	std::map<Key, u32> pin_count; // scratch
	u32 pin_refused = 0, pin_loads = 0, pin_most = 0;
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
			jobs_wait(std::move(request.job));
		Msg("[RSG-WORLD] event=close near_loads=%u far_loads=%u evicted=%u guard=%u rejected=%u reused=%u stale=%u held=%u pin_loads=%u pins_most=%u", loaded_near, loaded_far,
			evicted, guarded, u32(rejected.size()), reused, u32(stale), u32(held), pin_loads, pin_most);
	}

	bool open(LPCSTR path)
	{
		CInifile ini(path, TRUE, TRUE, FALSE);
		const auto refuse = [](LPCSTR why) { Msg("! [RSG-WORLD] event=open result=FAIL reason=%s", why); return false; };
		if (!ini.line_exist("world", "index") || !ini.line_exist("world", "offset"))
			return refuse("level.rsgworld needs index and offset");
		offset = ini.r_fvector3("world", "offset");
		if (offset.x != floorf(offset.x) || offset.z != floorf(offset.z))
			return refuse("offset x and z must be whole metres");
		auto opened = std::make_shared<wf::Index>();
		std::string error;
		const shared_str file = ini.r_string_wb("world", "index"); // in quotes: a plain value loses its spaces
		if (!opened->open(file.c_str(), error))
			return refuse(error.c_str());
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
		if (!page_tris || page_tris > world_tris_max / slots_max)
			return refuse("too many triangles in a page");
		const auto* shared = reinterpret_cast<const u16*>(index->indices.data());
		template_indices = std::make_shared<const std::vector<u16>>(shared, shared + index->indices.size() / 2);
		drawn = std::make_shared<WorldDrawSet>(WorldDrawSet{template_indices, {}});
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

	float distance(const Key& key, const Fvector& at) const
	{
		const float size = float(index->header.page_size);
		const float x0 = float(key.first) * size - offset.x, z0 = float(key.second) * size - offset.z;
		const float dx = _max(_max(x0 - at.x, at.x - x0 - size), 0.f), dz = _max(_max(z0 - at.z, at.z - z0 - size), 0.f);
		return sqrtf(dx * dx + dz * dz);
	}

	static void work(const wf::Index& index, Key key, bool full, const std::vector<u16>& materials,
		const std::vector<u16>& grass_materials, u16 sector, WorldLoad& out)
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
		draw->x = key.first;
		draw->z = key.second;
		draw->origin.set(float(page.header.origin[0]), float(page.header.origin[1]), float(page.header.origin[2]));
		draw->box.min.set(0.f, page.header.min_y - page.header.skirt_depth, 0.f);
		draw->box.max.set(float(index.header.page_size), page.header.max_y + 1.f, float(index.header.page_size));
		if (full && !grass_materials.empty() && index.header.page_size % WorldGrass::step == 0)
			out.grass = world_grass_slots(index, page, out.solid, grass_materials);
		out.draw = std::move(draw);
	}

	void request(const Key& key, bool full)
	{
		auto& r = requests[key];
		r.full = full;
		r.start = Clock::now();
		r.load = std::make_shared<WorldLoad>();
		r.job = jobs_run([index = index, key, full, load = r.load, this]()
		{
			work(*index, key, full, materials, grass_materials, sector, *load);
		}, {JobPriority::Stream, &token, "world page"});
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
		const u32 tri = u32(id) % world_tris_max, wanted = u32(id) / world_tris_max, slot = tri / page_tris;
		if (id >= 0 && wanted == coarse_generation && coarse && tri / 2 < coarse->material.size())
		{
			coarse_tri(tri, to.v, to.dummy);
			to.verts[0] = to.verts[1] = to.verts[2] = 0;
			to.id = id;
			return true;
		}
		if (id >= 0 && wanted && slot < slots_max && generation[slot].load(std::memory_order_acquire) == wanted)
		{
			static_cast<TRI&>(to) = tris[tri];
			for (int i = 0; i < 3; ++i)
				to.v[i] = verts[to.verts[i]];
			to.id = id;
			std::atomic_thread_fence(std::memory_order_acquire);
			if (generation[slot].load(std::memory_order_relaxed) == wanted)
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

	// Where objects with physics or AI are now, or will be shortly: their pages load and stay, wherever the actor is
	void pin(const Fvector* at, u32 count)
	{
		const float size = float(index->header.page_size);
		pin_count.clear();
		for (u32 i = 0; i < count; ++i)
		{
			const float wx = at[i].x + offset.x, wz = at[i].z + offset.z;
			if (!_finite(wx) || !_finite(wz) || fabsf(wx) > 1e6f || fabsf(wz) > 1e6f)
				continue;
			for (s32 z = s32(floorf((wz - pin_reach) / size)); z <= s32(floorf((wz + pin_reach) / size)); ++z)
				for (s32 x = s32(floorf((wx - pin_reach) / size)); x <= s32(floorf((wx + pin_reach) / size)); ++x)
					if (index->find(x, z))
						++pin_count[{x, z}];
		}
		for (auto& [key, pin] : pins)
			pin.count = 0;
		// Those that have a page keep it, whoever comes later
		u32 far_pins = 0, refused = 0;
		for (const auto& [key, pin] : pins)
			far_pins += distance(key, focus) > near_load;
		for (const auto& [key, objects] : pin_count)
		{
			auto it = pins.find(key);
			if (it == pins.end())
			{
				const bool away = distance(key, focus) > near_load;
				if (away && far_pins >= pin_max)
				{
					++refused;
					continue;
				}
				far_pins += away;
				it = pins.emplace(key, Pin()).first;
			}
			it->second = {objects, frame};
		}
		pin_most = _max(pin_most, far_pins);
		if (refused != pin_refused)
			Msg("%s[RSG-WORLD] event=pin_limit pages_without_place=%u pinned=%u limit=%u: bodies there are held still", refused ? "! " : "", refused, far_pins, pin_max);
		pin_refused = refused;
	}

	// The finest mesh of a page that was far, pinned or not, is not read yet
	bool complete(const Key& key) const
	{
		const auto it = meshes.find(key);
		return it != meshes.end() && !it->second->lods[0].ranges.empty() && solid.count(key);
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
		u32 far_pins = 0;
		for (auto it = pins.begin(); it != pins.end();)
		{
			const bool away = distance(it->first, at) > near_load;
			if (frame > it->second.seen + pin_frames || (away && far_pins >= pin_max))
				it = pins.erase(it);
			else
				far_pins += away, ++it;
		}

		// 1. Leave what is too far
		for (auto it = solid.begin(); it != solid.end();)
		{
			if (distance(it->first, at) <= near_keep || pins.count(it->first)) { ++it; continue; }
			auto& slot = slots[it->second.slot];
			slot = {false, _max(frame, 1u), published + 1};
			Msg("[RSG-WORLD] event=evict page=%d,%d slot=%u", it->first.first, it->first.second, it->second.slot);
			it = solid.erase(it);
			++evicted;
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
					requests.erase(key); // asked for again later
					return;
				}
				waiting_for_slot = false;
				solid_changed |= new_solid;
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
			requests.erase(key);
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

		const float take_ms = lap();

		// 3. Ground right here must be there now, whatever it costs
		const auto page = [&](float v) { return s32(floorf(v / float(index->header.page_size))); };
		const float wx = at.x + offset.x, wz = at.z + offset.z;
		for (s32 z = page(wz - guard); z <= page(wz + guard); ++z)
			for (s32 x = page(wx - guard); x <= page(wx + guard); ++x)
			{
				const Key key{x, z};
				if (solid.count(key) || rejected.count(key) || !index->find(x, z))
					continue;
				auto it = requests.find(key);
				if (it != requests.end() && !it->second.full)
				{
					jobs_wait(std::move(it->second.job));
					requests.erase(it);
					it = requests.end();
				}
				if (it == requests.end())
				{
					request(key, true);
					it = requests.find(key);
				}
				take(it, true);
				++guarded;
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
			if (distance(key, at) > near_load && !solid.count(key) && !requests.count(key) && !rejected.count(key))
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

		const float ask_ms = lap();

		// 5. Publish at once
		if (solid_changed)
		{
			auto next = std::make_shared<WorldRoots>();
			for (const auto& [key, s] : solid)
			{
				next->trees.push_back({s.tree, s.tag});
				next->pages.push_back(key);
				next->since.push_back(s.since);
				next->grass.push_back(s.grass);
			}
			next->number = u32(published) + 1;
			old_roots.push_back({published, std::atomic_load(&roots)});
			std::atomic_store(&roots, std::shared_ptr<const WorldRoots>(std::move(next)));
			++published;
			// Only now: until here a query could still find the pages that left
			for (u32 i = 0; i < slots_max; ++i)
				if (!slots[i].used)
					generation[i].store(0, std::memory_order_release);
		}
		if (draw_changed)
		{
			auto next = std::make_shared<WorldDrawSet>();
			next->indices = template_indices;
			for (const auto& [key, m] : meshes)
				next->pages.push_back(m);
			std::atomic_store(&drawn, std::shared_ptr<const WorldDrawSet>(std::move(next)));
		}
		const float publish_ms = lap();
		const float ms = std::chrono::duration<float, std::milli>(Clock::now() - begin).count();
		worst_ms = _max(worst_ms, ms);
		if (ms > 5.f && !first)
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
		}
	}

	std::vector<std::pair<float, Key>> wanted;
	bool waiting_for_slot = false;
	Fvector focus{};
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
	const wf::PageEntry* entry = std::binary_search(active->pages.begin(), active->pages.end(), key) ? nullptr : world->index->find(key.first, key.second);
	missing = entry != nullptr;
	if (missing)
		top = world->top_at(x, z, *entry);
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
	verts_count = int(WorldPager::slots_max * world->page_verts);
	tris_count = int(WorldPager::slots_max * world->page_tris);
	verts = CALLOC(Fvector, verts_count);
	tris = CALLOC(TRI, tris_count);
	ZeroMemory(verts, verts_count * sizeof(Fvector));
	ZeroMemory(tris, tris_count * sizeof(TRI));
	world->verts = verts;
	world->tris = tris;
	box = world->box;
	status = S_READY;
	frame_loads::paged = true;
	return true;
}

void MODEL::update_world(const Fvector& focus, u32 frame, bool first)
{
	if (world)
		world->update(focus, frame, first);
}
}
