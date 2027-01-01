// Included by world_pager.inl: the objects of the paged world (docs/WORLD_FORMAT.md section 7, job E12b). Here is what the jobs do
// and who has which place in the arrays; when a page comes and goes says WorldPager.
#include <mutex>

namespace CDB
{
float world_object_reach = 150.f;

WorldSurface world_surface(const world_format::AssetMaterial& material)
{
	const auto is = [&](LPCSTR part) { return strstr(material.shader, part) != nullptr; };
	if (is("wallmark") || is("lightplanes") || is("refl") || (is("trans") && strncmp(material.texture, "glas\\", 5) == 0))
		return WorldSurface::none; // blended over the finished picture: not drawn yet
	// Barbed wire, nets and the mesh of fences are blended too, but what one runs into must be seen: they get holes
	return is("aref") || is("leaf_wave") || is("trans") ? WorldSurface::holes : WorldSurface::solid;
}

namespace
{
// Plants wait for a later job: neither drawn nor solid, or one would run into trees that can not be seen
constexpr u32 world_classes = 1 << wf::class_building | 1 << wf::class_prop | 1 << wf::class_line;

// The collision meshes of the models, shared by the loading jobs. Those used last stay
struct SolidCache
{
	static constexpr size_t limit = 256u << 20;
	struct Item { std::shared_ptr<const wf::AssetSolid> solid; u64 used; };
	std::mutex lock;
	std::map<u32, Item> items;
	size_t bytes = 0;
	u64 clock = 0;

	std::shared_ptr<const wf::AssetSolid> get(const wf::Index& index, wf::Reader& reader, u32 asset, std::string& error)
	{
		{
			std::lock_guard guard(lock);
			if (const auto it = items.find(asset); it != items.end())
			{
				it->second.used = ++clock;
				return it->second.solid;
			}
		}
		auto solid = std::make_shared<wf::AssetSolid>();
		if (!wf::read_asset_solid(index, reader, asset, world_decompress, *solid, error))
			return nullptr;
		std::lock_guard guard(lock);
		if (items.emplace(asset, Item{solid, ++clock}).second)
			bytes += solid->bytes();
		while (bytes > limit)
		{
			auto oldest = items.end();
			for (auto it = items.begin(); it != items.end(); ++it)
				if (it->second.solid.use_count() == 1 && (oldest == items.end() || it->second.used < oldest->second.used))
					oldest = it;
			if (oldest == items.end())
				break;
			bytes -= oldest->second.solid->bytes();
			items.erase(oldest);
		}
		return solid;
	}
};

// Places for the collision of objects, behind those of the ground in the same two arrays: as many pieces of 4096 as a page
// needs, next to each other. A triangle number is good only with the generation of the piece it lies in, as with the ground
struct ObjectPool
{
	static constexpr u32 piece = 4096;
	static constexpr u32 first_tri = world_ground_tris, tri_pieces = (world_tris_max - first_tri) / piece;
	static constexpr u32 vert_pieces = tri_pieces * 3 / 2; // the models have up to 1.6 vertices to a triangle
	struct Place { u32 tri = 0, tris = 0, vert = 0, verts = 0; }; // in pieces
	struct Resting { Place place; u32 frame; u64 published; };

	std::vector<u8> tri_used = std::vector<u8>(tri_pieces), vert_used = std::vector<u8>(vert_pieces);
	std::vector<Resting> resting;
	std::atomic<u32> generation[tri_pieces] = {};
	u32 last_generation[tri_pieces] = {};

	static u32 pieces(u32 count) { return _max((count + piece - 1) / piece, 1u); }

	static bool find(const std::vector<u8>& used, u32 count, u32& first)
	{
		u32 run = 0;
		for (u32 i = 0; i < u32(used.size()); ++i)
			if ((run = used[i] ? 0 : run + 1) == count)
			{
				first = i + 1 - count;
				return true;
			}
		return false;
	}

	bool take(u32 tris, u32 verts, Place& to)
	{
		to.tris = pieces(tris);
		to.verts = pieces(verts);
		if (!find(tri_used, to.tris, to.tri) || !find(vert_used, to.verts, to.vert))
			return false;
		mark(to, 1);
		return true;
	}

	void mark(const Place& place, u8 used)
	{
		std::fill_n(tri_used.begin() + place.tri, place.tris, used);
		std::fill_n(vert_used.begin() + place.vert, place.verts, used);
	}

	void rest(const Place& place, u32 frame, u64 published) { resting.push_back({place, frame, published}); }

	// After the set without these pages is published no query finds them
	void forget()
	{
		for (const auto& r : resting)
			for (u32 i = 0; i < r.place.tris; ++i)
				generation[r.place.tri + i].store(0, std::memory_order_release);
	}

	void wake(u64 oldest, u32 frame, u32 rest_frames)
	{
		resting.erase(std::remove_if(resting.begin(), resting.end(), [&](const Resting& r)
		{
			if (r.published > oldest || frame < r.frame + rest_frames)
				return false;
			mark(r.place, 0);
			return true;
		}), resting.end());
	}

	// One number for the whole place, and not the last one of any piece of it
	u32 give_generation(const Place& place)
	{
		u32 now = 0;
		for (u32 i = 0; i < place.tris; ++i)
			now = _max(now, last_generation[place.tri + i]);
		for (bool again = true; again;)
		{
			now = now % (world_coarse_generation - 1) + 1;
			again = std::find(last_generation + place.tri, last_generation + place.tri + place.tris, now) != last_generation + place.tri + place.tris;
			if (place.tris >= world_coarse_generation - 1)
				break;
		}
		for (u32 i = 0; i < place.tris; ++i)
		{
			last_generation[place.tri + i] = now;
			generation[place.tri + i].store(now, std::memory_order_release);
		}
		return now;
	}

	u32 used_tris() const { return u32(std::count(tri_used.begin(), tri_used.end(), u8(1))) * piece; }
	u32 used_verts() const { return u32(std::count(vert_used.begin(), vert_used.end(), u8(1))) * piece; }
};

struct ObjectLoad
{
	AABBNoLeafNode* nodes = nullptr; // none: nothing here is solid
	u32 count = 0;
	std::string error;

	ObjectLoad() = default;
	ObjectLoad(const ObjectLoad&) = delete;
	~ObjectLoad() { CFREE(nodes); }
};

// Writes straight into the place of the page, which nobody reads before the tree is published
void world_solid_objects(const wf::Index& index, std::pair<s32, s32> key, SolidCache& cache, const u16* materials, u16 sector,
	const Fvector& offset, Fvector* verts, TRI* tris, const ObjectPool::Place& place, ObjectLoad& out)
{
	static_assert(sizeof(Fvector) == sizeof(std::array<float, 3>) && sizeof(wf::CollisionTri) == sizeof(TRI) &&
		sizeof(wf::CollisionNode) == sizeof(AABBNoLeafNode));
	wf::Reader reader(index), models(index);
	wf::Page page;
	std::vector<wf::Placed> objects;
	if (!reader.read(key.first, key.second, false, page, out.error) || !wf::read_objects(index, page, world_decompress, objects, out.error))
		return;
	const auto* origin = page.header.origin;
	const u32 first_vertex = world_ground_verts + place.vert * ObjectPool::piece, first_tri = ObjectPool::first_tri + place.tri * ObjectPool::piece;
	const wf::ObjectTarget target{reinterpret_cast<std::array<float, 3>*>(verts + first_vertex), reinterpret_cast<wf::CollisionTri*>(tris + first_tri),
		first_vertex, first_tri, place.verts * ObjectPool::piece, place.tris * ObjectPool::piece,
		{double(origin[0]) - offset.x, double(origin[1]) - offset.y, double(origin[2]) - offset.z}};
	std::vector<wf::CollisionNode> nodes;
	if (!wf::hydrate_objects(page, objects, world_classes, world_decompress, [&](u32 asset) { return cache.get(index, models, asset, out.error); },
			materials, sector, target, nodes, out.error) || nodes.empty())
		return;
	out.nodes = CALLOC_RAW(AABBNoLeafNode, u32(nodes.size()));
	if (!out.nodes)
	{
		out.error = "no memory for the tree of the objects";
		return;
	}
	out.count = u32(nodes.size());
	CopyMemory(out.nodes, nodes.data(), nodes.size() * sizeof(nodes[0]));
}

// What is to be drawn on a page, in level metres
bool world_draw_objects(const wf::Index& index, const wf::Page& page, const Fvector& offset, std::shared_ptr<const WorldObjects>& to, std::string& error)
{
	std::vector<wf::Placed> from;
	if (!index.has_objects())
		return true;
	if (!wf::read_objects(index, page, world_decompress, from, error))
		return false;
	auto out = std::make_shared<WorldObjects>();
	out->box.invalidate();
	for (const auto& o : from)
	{
		if (!(world_classes >> o.kind & 1))
			continue;
		const auto& info = index.asset_info[o.asset];
		WorldObject item;
		item.asset = o.asset;
		CopyMemory(item.turn, o.turn, sizeof(item.turn));
		float half[3] = {};
		for (int k = 0; k < 3; ++k)
		{
			item.place[k] = float(double(o.place[k]) + page.header.origin[k] - offset[k]);
			item.centre[k] = item.place[k];
			for (int a = 0; a < 3; ++a)
			{
				item.centre[k] += (info.box_min[a] + info.box_max[a]) * .5f * o.turn[a][k];
				half[k] += (info.box_max[a] - info.box_min[a]) * .5f * fabsf(o.turn[a][k]);
			}
		}
		item.radius = sqrtf(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
		const Fvector reach{half[0], half[1], half[2]};
		out->box.modify(Fvector().add(item.centre, reach));
		out->box.modify(Fvector().sub(item.centre, reach));
		out->items.push_back(item);
	}
	std::sort(out->items.begin(), out->items.end(), [](const WorldObject& a, const WorldObject& b) { return a.radius > b.radius; });
	if (!out->items.empty())
		to = std::move(out);
	return true;
}

// The mesh of a model for the renderer: what has no holes first, and indices of 16 bits, for which the 19 largest models are
// cut into parts
bool world_model(const wf::Index& index, u32 asset, WorldModel& out, std::string& error)
{
	const auto bad = [&](LPCSTR what)
	{
		error = "world model " + std::to_string(asset) + ": " + what;
		return false;
	};
	wf::Reader reader(index);
	wf::Page page;
	std::vector<wf::DrawRange> ranges;
	std::vector<u32> wide;
	std::vector<u16> narrow;
	if (!reader.read_asset(asset, page, error) || !page.section(wf::Kind::asset_vb, 0, world_decompress, out.vertices, error) ||
		!page.section(wf::Kind::asset_ranges, 0, world_decompress, ranges, error))
		return false;
	const auto* section = page.find(wf::Kind::asset_ib);
	const bool parts = section && section->stride == 4;
	if (parts ? !page.section(wf::Kind::asset_ib, 0, world_decompress, wide, error) : !page.section(wf::Kind::asset_ib, 0, world_decompress, narrow, error))
		return false;
	if (!parts)
		wide.assign(narrow.begin(), narrow.end());
	for (const u32 i : wide)
		if (i >= out.vertices.size())
			return bad("index outside the vertices");
	for (const auto& r : ranges)
		if (r.material >= index.asset_materials.size() || u64(r.first) + r.count > wide.size() || r.count % 3)
			return bad("bad draw range");
	std::stable_sort(ranges.begin(), ranges.end(), [&](const wf::DrawRange& a, const wf::DrawRange& b)
	{
		return world_surface(index.asset_materials[a.material]) < world_surface(index.asset_materials[b.material]);
	});
	std::vector<wf::Vertex> vertices; // of the parts
	std::vector<u32> moved(parts ? out.vertices.size() : 0, u32(-1));
	u32 base = 0;
	const auto add = [&](std::vector<WorldModel::Range>& to, u32 material, u32 first, u32 triangles, u32 from)
	{
		if (!to.empty() && to.back().material == material && to.back().base == from && to.back().first + to.back().triangles * 3 == first)
			to.back().triangles += triangles;
		else
			to.push_back({material, first, triangles, from, 0});
	};
	for (const auto& r : ranges)
	{
		const auto surface = world_surface(index.asset_materials[r.material]);
		if (surface == WorldSurface::none)
			break;
		for (u32 t = r.first; t < r.first + r.count; t += 3)
		{
			if (parts)
			{
				if (vertices.size() - base > 65535 - 3)
				{
					base = u32(vertices.size());
					std::fill(moved.begin(), moved.end(), u32(-1));
				}
				for (u32 k = 0; k < 3; ++k)
				{
					u32& at = moved[wide[t + k]];
					if (at == u32(-1))
					{
						at = u32(vertices.size()) - base;
						vertices.push_back(out.vertices[wide[t + k]]);
					}
				}
			}
			const u32 first = u32(out.indices.size());
			for (u32 k = 0; k < 3; ++k)
				out.indices.push_back(u16(parts ? moved[wide[t + k]] : wide[t + k]));
			add(out.ranges, r.material, first, 1, base);
			// Shadows do not ask for the texture of what has no holes
			add(out.shadow, surface == WorldSurface::holes ? r.material : ranges.front().material, first, 1, base);
		}
	}
	if (parts)
		out.vertices = std::move(vertices);
	for (auto* list : {&out.ranges, &out.shadow})
		for (auto& r : *list)
			r.vertices = u32(_min(out.vertices.size() - r.base, size_t(65535)));
	return true;
}
}
}
