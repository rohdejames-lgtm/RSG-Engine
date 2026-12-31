// Included by xrCDB.cpp, after OPCODE and CDB allocator definitions.
#include <chrono>

namespace CDB
{
using JunctionClock = std::chrono::steady_clock;
using JunctionTree = std::shared_ptr<const Opcode::OPCODE_Model>;

struct JunctionState
{
	JunctionLayout layout;
	std::shared_ptr<const JunctionTrees> published = std::make_shared<JunctionTrees>();
	struct Request
	{
		bool pending = false; // frame owner only
		std::atomic<bool> ready{false};
		JunctionTree result;
		JunctionClock::time_point start;
	} requests[junction_max_tiles];
};

// Build real OPCODE acceleration for a contiguous subset. The stock cache uses the same
// Adopt layout: child links are relative distances. Only leaves encode triangle indices.
static JunctionTree build_tile_tree(Fvector* vertices, u32 vertex_count, const TRI* faces, const JunctionTile& tile)
{
	xr_vector<u32> indices(tile.count * 3);
	for (u32 i = 0; i < tile.count; ++i)
		CopyMemory(&indices[i * 3], faces[tile.first + i].verts, 3 * sizeof(u32));

	OPCODECREATE create;
	create.NbTris = tile.count;
	create.NbVerts = vertex_count;
	create.Tris = indices.data();
	create.Verts = reinterpret_cast<Point*>(vertices);
	create.Rules = SPLIT_COMPLETE | SPLIT_SPLATTERPOINTS | SPLIT_GEOMCENTER;
	create.NoLeaf = true;
	create.Quantized = false;
	OPCODE_Model source;
	if (!source.Build(create) || source.HasLeafNodes() || source.IsQuantized() || source.GetNbNodes() != tile.count - 1)
		return {};

	const auto count = source.GetNbNodes();
	auto* nodes = CALLOC(AABBNoLeafNode, count);
	if (!nodes)
		return {};
	CopyMemory(nodes, static_cast<const AABBNoLeafTree*>(source.GetTree())->GetNodes(), count * sizeof(*nodes));
	for (u32 i = 0; i < count; ++i)
	{
		if (nodes[i].HasLeaf()) nodes[i].mData += tile.first << 1;
		if (nodes[i].HasLeaf2()) nodes[i].mData2 += tile.first << 1;
	}
	auto tree = std::make_shared<OPCODE_Model>();
	if (!tree->Adopt(nodes, count))
	{
		CFREE(nodes);
		return {};
	}
	return tree;
}

std::shared_ptr<const JunctionTrees> MODEL::junction_snapshot() const
{
	return std::atomic_load(&junction->published);
}

void MODEL::junction_residency(JunctionMask& out) const
{
	if (junction) out = junction_snapshot()->mask;
	else out.reset();
}

bool MODEL::junction_terrain() const
{
	return junction && junction->layout.terrain();
}

bool MODEL::junction_geometry(u32 tile, const Fvector*& vertices, u32& vertex_count,
	const TRI*& faces, u32& face_count) const
{
	if (!junction || tile >= junction->layout.count || !junction_snapshot()->mask.test(tile))
		return false;
	const auto& range = junction->layout.tiles[tile];
	vertices = verts;
	vertex_count = verts_count;
	faces = tris + range.first;
	face_count = range.count;
	return true;
}

void MODEL::build_junction(const JunctionLayout& layout)
{
	junction = xr_new<JunctionState>();
	junction->layout = layout;
	status = S_READY;
	update_junction(Fvector().set(layout.spawn_x, 32.f, layout.spawn_z), 0);
	// Test the real public CDB path once, without changing residency or moving the actor.
	// At (-24,-8) only the two southern Airfield tiles are within the startup ring.
	const JunctionMask resident = junction_snapshot()->mask;
	CHECK_OR_EXIT(layout.terrain() ? resident.any() : resident == JunctionMask(3), "RSG junction spawn coverage mismatch");
	COLLIDER probe;
	probe.ray_options(OPT_ONLYNEAREST | OPT_CULL);
	probe.box_options(OPT_FULL_TEST);
	for (u32 i = 0; i < layout.count; ++i)
	{
		const auto& tile = layout.tiles[i];
		const int expected = (layout.terrain() ? resident.test(i) : i < 2) ? 1 : 0;
		if (layout.terrain())
		{
			// Terrain tiles: a downward ray must hit this tile's own ground while it is resident.
			probe.ray_query(this, Fvector().set(tile.x * 16.f + 4.3f, 40.f, tile.z * 16.f + 12.1f),
				Fvector().set(0.f, -1.f, 0.f), 1000.f);
			CHECK_OR_EXIT(probe.r_count() == expected && (!expected ||
				(u32(probe.r_begin()->id) >= tile.first && u32(probe.r_begin()->id) < tile.first + tile.count)),
				"RSG junction terrain ray test failed");
			continue;
		}
		const int deck = int(tile.first + tile.count) - 2;
		Fvector position;
		position.set(tile.x * 16.f + 4.f, 33.f, tile.z * 16.f + 12.f);
		probe.ray_query(this, position, Fvector().set(0.f, -1.f, 0.f), 1.1f);
		CHECK_OR_EXIT(probe.r_count() == expected && (!expected ||
			(probe.r_begin()->id == deck && fabsf(probe.r_begin()->range - 1.f) < 0.001f)),
			"RSG junction ray test failed");
		position.y = 32.f;
		probe.box_query(this, position, Fvector().set(.05f, .05f, .05f));
		CHECK_OR_EXIT(probe.r_count() == expected && (!expected || probe.r_begin()->id == deck),
			"RSG junction box test failed");
	}
	if (layout.terrain())
		Msg("[RSG-CDB] event=startup_check mode=terrain tiles=%u rays=%u boxes=0 resident=%u result=PASS", layout.count, layout.count, u32(resident.count()));
	else
		Msg("[RSG-CDB] event=startup_check rays=6 boxes=6 active=2 absent=4 mask=03 result=PASS");
}

// Single writer: level loading, then CLevel::OnFrame. Never wait for an I/O or build
// task on the actor path. The 4 m guard can build a bounded local copy on a late frame.
// A late worker owns only its request and cannot publish after a turn or retirement.
void MODEL::update_junction(const Fvector& actor, u32 frame)
{
	if (!junction || !_finite(actor.x) || !_finite(actor.z))
		return;
	const auto previous = junction_snapshot();
	const auto started = JunctionClock::now();
	// Terrain levels keep a view distance of ground resident; the fixture keeps its 10/14 m test ring.
	const bool terrain = junction->layout.terrain();
	const float load = terrain ? 96.f : 10.f, keep = terrain ? 112.f : 14.f;
	const u32 count = junction->layout.count;
	std::unique_ptr<JunctionTrees> scratch;
	const auto edit = [&]() -> JunctionTrees&
	{
		if (!scratch)
		{
			scratch = std::make_unique<JunctionTrees>(*previous);
			scratch->count = count;
		}
		return *scratch;
	};
	const auto resident = [&](u32 i) { return scratch ? scratch->mask.test(i) : previous->mask.test(i); };	JunctionMask requested, guarded;
	for (u32 i = 0; i < count; ++i)
	{
		const auto& tile = junction->layout.tiles[i];
		const float distance = tile.distance_sq(actor.x, actor.z);
		auto& request = junction->requests[i];
		if (distance > keep * keep && resident(i))
		{
			edit().tiles[i].reset();
			edit().mask.reset(i);
		}
		if (request.pending && request.ready.load(std::memory_order_acquire))
		{
			request.pending = false;
			if (distance <= load * load && !resident(i))
			{
				CHECK_OR_EXIT(request.result, "RSG junction collision prefetch failed");
				edit().tiles[i] = std::move(request.result);
				edit().mask.set(i);
			}
			request.result.reset();
		}
		if (distance > load * load || resident(i))
			continue;
		if (previous->mask.none() || distance <= 4.f * 4.f)
		{
			edit().tiles[i] = build_tile_tree(verts, verts_count, tris, tile);
			CHECK_OR_EXIT(edit().tiles[i], "RSG junction collision guard failed");
			edit().mask.set(i);
			if (previous->mask.any()) guarded.set(i);
			request.start = started;
		}
		else if (!request.pending)
		{
			request.pending = true;
			request.start = started;
			request.ready.store(false, std::memory_order_relaxed);
			requested.set(i);
			async_cform_load.run([this, i]()
			{
				auto& job = junction->requests[i];
				job.result = build_tile_tree(verts, verts_count, tris, junction->layout.tiles[i]);
				job.ready.store(true, std::memory_order_release);
			});
		}
	}
	const JunctionTrees& next = scratch ? *scratch : *previous;
	const JunctionMask changed = next.mask ^ previous->mask;
	if (changed.any())
	{
		scratch->roots.clear();
		for (u32 i = 0; i < count; ++i)
			if (scratch->tiles[i]) scratch->roots.push_back(scratch->tiles[i].get());
		std::shared_ptr<const JunctionTrees> active = std::make_shared<JunctionTrees>(*scratch);
		std::atomic_store(&junction->published, active);
	}
	if (changed.none() && requested.none())
		return;

	const auto now = JunctionClock::now();
	static const char* const owners[] = {"wm03_airfield", "wm03_airfield", "wm06_burnt_flats",
		"wm06_burnt_flats", "wm05_river_valley", "wm08_great_lake"};
	for (u32 i = 0; i < count; ++i)
	{
		if (!changed.test(i) && !requested.test(i)) continue;
		const bool published = next.mask.test(i);
		const char* event = requested.test(i) ? "prefetch" : published ? "publish" : "retire";
		const auto& tile = junction->layout.tiles[i];
		const auto begin = published ? junction->requests[i].start : started;
		const auto us = std::chrono::duration_cast<std::chrono::microseconds>(now - begin).count();
		Msg("[RSG-CDB] event=%s tile=%u ix=%d iz=%d owner=%s frame=%u x=%.3f z=%.3f resident=%u guard=%u us=%lld",
			event, i, tile.x, tile.z, terrain ? "terrain" : owners[i], frame, actor.x, actor.z, u32(next.mask.count()), guarded.test(i) ? 1u : 0u, us);
	}
}
}
