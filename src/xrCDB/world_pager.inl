// Included by xrCDB.cpp, after OPCODE and CDB allocator definitions.
#include <atomic>
#include <chrono>
#include <map>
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
	std::string error;
};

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

// One owner thread (level load, then CLevel::OnFrame); Stream jobs only fill their own WorldLoad. Queries hold a
// WorldRoots while they walk it. A slot is written again only when every WorldRoots that had it is gone and
// slot_rest_frames have passed, because results keep triangle numbers for a moment after the query.
struct WorldPager
{
	static constexpr u32 slots_max = 128, slot_rest_frames = 120;
	static constexpr float near_load = 320.f, near_keep = 416.f, far_load = 1536.f, far_keep = 1664.f, guard = 24.f;
	static constexpr u32 near_jobs = 4, far_jobs = 12;
	using Key = std::pair<s32, s32>; // x, z
	using Clock = std::chrono::steady_clock;

	struct Request { JobHandle job; std::shared_ptr<WorldLoad> load; bool full; Clock::time_point start; };
	struct Solid { u32 slot, tag; std::shared_ptr<const OPCODE_Model> tree; };
	struct Slot { bool used = false; u32 frame = 0; u64 published = 0; };

	std::shared_ptr<const wf::Index> index;
	std::vector<u16> materials;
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
	Clock::time_point last_update;

	float slowest_percent(const u32 (&count)[1000], u32& over_60fps, float& longest) const
	{
		u32 total = 0, above = 0;
		over_60fps = 0;
		longest = 0.f;
		for (u32 i = 0; i < 1000; ++i)
		{
			total += count[i];
			if (i >= 167) over_60fps += count[i];
			if (count[i]) longest = float(i + 1) * .1f;
		}
		for (u32 i = 1000; i--;)
			if ((above += count[i]) * 100 > total)
				return float(i + 1) * .1f;
		return 0.f;
	}

	~WorldPager()
	{
		u32 slow;
		float longest;
		const float percent = slowest_percent(times[1], slow, longest);
		Msg("[RSG-WORLD] event=frames slowest_1_percent_ms=%.1f longest_ms=%.1f over_16.7ms=%u of=%u", percent, longest, slow, updates);
		jobs_cancel_group(token);
		for (auto& [key, request] : requests)
			jobs_wait(std::move(request.job));
		Msg("[RSG-WORLD] event=close near_loads=%u far_loads=%u evicted=%u guard=%u rejected=%u reused=%u stale=%u held=%u", loaded_near, loaded_far,
			evicted, guarded, u32(rejected.size()), reused, u32(stale), u32(held));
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
		}
		for (const auto& lod : opened->lods)
			if (lod.index_bytes != 2 || lod.byte_offset % 2 || lod.vertices > 65535)
				return refuse("LOD needs 16-bit indices");
		index = opened;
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

	static void work(const wf::Index& index, Key key, bool full, const std::vector<u16>& materials, u16 sector, WorldLoad& out)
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
			work(*index, key, full, materials, sector, *load);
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
		const u32 now = last_generation[number] = last_generation[number] % 511 + 1;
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
		solid[key] = {number, now * world_tris_max, std::move(tree)};
		return true;
	}

	bool resolve(int id, StaticTri& to) const
	{
		const u32 tri = u32(id) % world_tris_max, wanted = u32(id) / world_tris_max, slot = tri / page_tris;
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

	void update(const Fvector& at, u32 now_frame, bool first = false)
	{
		if (!_finite(at.x) || !_finite(at.y) || !_finite(at.z))
			return;
		const auto begin = Clock::now();
		if (now_frame == frame + 1 && ++updates > 300)
		{
			const float ms = std::chrono::duration<float, std::milli>(begin - last_update).count();
			for (auto& count : times)
				++count[_min(u32(ms * 10.f), 999u)];
		}
		last_update = begin;
		frame = _max(now_frame, frame);
		bool solid_changed = false, draw_changed = false;

		// 1. Leave what is too far
		for (auto it = solid.begin(); it != solid.end();)
		{
			if (distance(it->first, at) <= near_keep) { ++it; continue; }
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
			else if (distance(key, at) <= (r.full ? near_keep : far_keep) && !(r.full && solid.count(key)))
			{
				if (r.full && !put_solid(key, *r.load, urgent))
				{
					if (urgent || !waiting_for_slot)
						Msg("! [RSG-WORLD] event=no_slot page=%d,%d resident=%u", key.first, key.second, u32(solid.size()));
					waiting_for_slot = true;
					requests.erase(key); // asked for again later
					return;
				}
				waiting_for_slot = false;
				solid_changed |= r.full;
				if (r.full || !meshes.count(key))
				{
					auto& page = *r.load->draw;
					page.origin.sub(offset);
					page.box.min.add(page.origin);
					page.box.max.add(page.origin);
					meshes[key] = r.load->draw;
					draw_changed = true;
				}
				++(r.full ? loaded_near : loaded_far);
				if (r.full)
					Msg("[RSG-WORLD] event=load page=%d,%d slot=%u frame=%u resident=%u meshes=%u guard=%d ms=%.2f", key.first, key.second,
						solid[key].slot, frame, u32(solid.size()), u32(meshes.size()), urgent ? 1 : 0,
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

		// 4. Ask for the nearest that are missing
		u32 near_open = 0, far_open = 0;
		for (const auto& [key, r] : requests)
			++(r.full ? near_open : far_open);
		if (near_open < near_jobs || far_open < far_jobs)
		{
			wanted.clear();
			for (s32 z = page(wz - far_load); z <= page(wz + far_load); ++z)
				for (s32 x = page(wx - far_load); x <= page(wx + far_load); ++x)
				{
					const Key key{x, z};
					const float d = distance(key, at);
					const bool full = d <= near_load;
					if (d > far_load || !index->find(x, z) || (full ? solid.count(key) : meshes.count(key)))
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

		// 5. Publish at once
		if (solid_changed)
		{
			auto next = std::make_shared<WorldRoots>();
			for (const auto& [key, s] : solid)
			{
				next->trees.push_back({s.tree, s.tag});
				next->pages.push_back(key);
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
		const float ms = std::chrono::duration<float, std::milli>(Clock::now() - begin).count();
		worst_ms = _max(worst_ms, ms);
		if (first || frame >= next_report)
		{
			next_report = frame + 600;
			u32 slow;
			float longest;
			const float percent = slowest_percent(times[0], slow, longest);
			ZeroMemory(times[0], sizeof(times[0]));
			Msg("[RSG-WORLD] event=state frame=%u at=%.1f,%.1f,%.1f world=%.1f,%.1f resident=%u meshes=%u open=%u near_loads=%u far_loads=%u evicted=%u guard=%u rejected=%u worst_update_ms=%.2f frame_1_percent_ms=%.1f longest_ms=%.1f",
				frame, VPUSH(at), wx, wz, u32(solid.size()), u32(meshes.size()), u32(requests.size()), loaded_near, loaded_far, evicted,
				guarded, u32(rejected.size()), worst_ms, percent, longest);
			worst_ms = 0.f;
		}
	}

	std::vector<std::pair<float, Key>> wanted;
	bool waiting_for_slot = false;
};

std::shared_ptr<const WorldRoots> MODEL::world_roots() const
{
	return std::atomic_load(&world->roots);
}

bool MODEL::resolve_world(int id, StaticTri& to) const
{
	return world->resolve(id, to);
}

u32 MODEL::world_ground(float x, float z, bool& missing) const
{
	const auto active = world_roots();
	const float size = float(world->index->header.page_size);
	const WorldPager::Key key{s32(floorf((x + world->offset.x) / size)), s32(floorf((z + world->offset.z) / size))};
	missing = !std::binary_search(active->pages.begin(), active->pages.end(), key) && world->index->find(key.first, key.second);
	world->held += missing;
	return active->number;
}

std::shared_ptr<const WorldDrawSet> MODEL::world_drawn() const
{
	return world ? std::atomic_load(&world->drawn) : nullptr;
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
	return true;
}

void MODEL::update_world(const Fvector& focus, u32 frame, bool first)
{
	if (world)
		world->update(focus, frame, first);
}
}
