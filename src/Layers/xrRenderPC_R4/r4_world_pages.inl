// Included by r4_R_render.cpp. Draws the ground of the paged world (xrCDB/world_pager.h) into the G-buffer.
#include "../../xrCore/frame_loads.h"
#include "../../xrCDB/world_levels.h"
#include <mutex>
#include <set>
#include "r4_world_objects.inl"

struct CRender::WorldPages
{
	struct Buffers
	{
		std::shared_ptr<const CDB::WorldDrawPage> page; // keeps the address of the key taken
		ID3DVertexBuffer* vertices = nullptr;
		ID3DIndexBuffer* indices = nullptr;
		ID3DVertexBuffer* skin = nullptr;
		ref_geom geometry, skin_geometry;
		u32 seen = 0;
		bool failed = false;

		~Buffers()
		{
			geometry.destroy();
			skin_geometry.destroy();
			_RELEASE(vertices);
			_RELEASE(indices);
			_RELEASE(skin);
		}
	};
	std::map<const CDB::WorldDrawPage*, Buffers> pages;
	// What the shadow maps may draw. Sun, rain and lamps are recorded on other threads, some while the ground is drawn, so they
	// read a finished list; the buffers in it stay for keep_passes after the page is gone.
	struct Caster
	{
		const CDB::WorldDrawPage* page;
		Buffers* buffers;
		u32 lod;
	};
	static constexpr u32 keep_passes = 4;
	std::shared_ptr<const std::vector<Caster>> casters; // std::atomic_load and atomic_store only
	std::atomic<u32> shadow_draws{0}, lamp_draws{0}, rain_draws{0}; // shadow_draws: all passes
	ID3DIndexBuffer* shared = nullptr;
	u32 pass = 0, uploads = 0, next_report = 0;
	u64 upload_ticks = 0; // of this pass
	WorldObjectDraws objects;
	int chunk_step = 0, lod_step = 0; // the steps that are logged
	// Steps below the usual one: the pages within their draw radius. Made anew only when a page comes or goes
	std::shared_ptr<const CDB::WorldDrawSet> whole, near_set;
	std::set<const CDB::WorldDrawPage*> inside;

	~WorldPages()
	{
		pages.clear();
		_RELEASE(shared);
	}

	static HRESULT create(const void* data, size_t bytes, u32 bind, ID3D11Buffer** out)
	{
		D3D11_BUFFER_DESC descriptor = {};
		descriptor.ByteWidth = u32(bytes);
		descriptor.Usage = D3D11_USAGE_IMMUTABLE;
		descriptor.BindFlags = bind;
		D3D11_SUBRESOURCE_DATA initial = {};
		initial.pSysMem = data;
		return HW.pDevice->CreateBuffer(&descriptor, &initial, out);
	}

	bool upload(Buffers& to)
	{
		const u64 started = CPU::QPC();
		const auto& page = *to.page;
		static_assert(sizeof(world_format::Vertex) == sizeof(JunctionVertex));
		HRESULT result = create(page.vertices.data(), page.vertices.size() * sizeof(JunctionVertex), D3D11_BIND_VERTEX_BUFFER, &to.vertices);
		if (SUCCEEDED(result) && page.own_indices)
			result = create(page.indices.data(), page.indices.size() * 2, D3D11_BIND_INDEX_BUFFER, &to.indices);
		if (SUCCEEDED(result) && !page.skin_ranges.empty())
			result = create(page.skin.data(), page.skin.size() * sizeof(JunctionVertex), D3D11_BIND_VERTEX_BUFFER, &to.skin);
		if (FAILED(result))
		{
			Msg("! [RSG-WORLD-R4] event=upload_failed page=%d,%d hresult=%08x", page.x, page.z, u32(result));
			return false;
		}
		to.geometry.create(junction_vertex_declaration, to.vertices, page.own_indices ? to.indices : shared);
		if (to.skin)
			to.skin_geometry.create(junction_vertex_declaration, to.skin, nullptr);
		++uploads;
		upload_ticks += CPU::QPC() - started;
		return true;
	}

	// What of the loaded ground the step draws. The usual step and those above it: all of it, the pager's radius is the limit
	std::shared_ptr<const CDB::WorldDrawSet> within(const std::shared_ptr<const CDB::WorldDrawSet>& all, const Fvector& eye)
	{
		if (world_levels::chunk_step() >= world_levels::usual)
		{
			whole = near_set = nullptr;
			inside.clear();
			return all;
		}
		const auto& step = world_levels::chunk();
		bool changed = whole != all;
		std::set<const CDB::WorldDrawPage*> now;
		for (const auto& page : all->pages)
		{
			const float dx = _max(_max(page->box.min.x - eye.x, eye.x - page->box.max.x), 0.f);
			const float dz = _max(_max(page->box.min.z - eye.z, eye.z - page->box.max.z), 0.f);
			const bool was = inside.count(page.get()) != 0;
			const bool is = _sqrt(dx * dx + dz * dz) <= step.draw + (was ? step.cache : 0.f);
			changed |= was != is;
			if (is)
				now.insert(page.get());
		}
		if (!changed)
			return near_set;
		auto next = std::make_shared<CDB::WorldDrawSet>(*all);
		auto& list = next->pages;
		list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& page) { return !now.count(page.get()); }), list.end());
		inside.swap(now);
		whole = all;
		near_set = next;
		return near_set;
	}

	// Once at the start of a world and after each change of a step
	void take_steps()
	{
		const int chunks = world_levels::chunk_step(), lods = world_levels::lod_step();
		if (chunks == chunk_step && lods == lod_step)
			return;
		chunk_step = chunks;
		lod_step = lods;
		world_levels::drawn = true;
		world_levels::apply();
		const auto& c = world_levels::chunk();
		const auto& l = world_levels::lod();
		Msg("[RSG-WORLD-R4] event=levels chunk=%d lod=%d draw=%.0f cache=%.0f casters=%.0f pages_a_frame=%u ground=%.0f/%.0f/%.0f objects=%.0f geometry_lod=%.3f ssa_discard=%.2f ssa_lod=%.1f/%.1f",
			chunks, lods, c.draw, c.cache, c.casters, c.pages, l.ground[0], l.ground[1], l.ground[2], CDB::world_object_reach, ps_r__LOD,
			ps_r__ssaDISCARD, ps_r2_ssaLOD_A, ps_r2_ssaLOD_B);
	}
};
static u32 world_page_lod(const CDB::WorldDrawPage& page, float distance)
{
	const auto& ground = world_levels::lod().ground; // casters: 1200 m is tweak_COP_initial_offs, how far towards the sun a cascade looks
	u32 lod = distance < ground[0] ? 0 : distance < ground[1] ? 1 : distance < ground[2] ? 2 : 3;
	while (lod && page.lods[lod].ranges.empty())
		--lod;
	while (lod + 1 < std::size(page.lods) && page.lods[lod].ranges.empty())
		++lod;
	return lod;
}

static float world_page_distance(const Fbox& box, const Fvector& from)
{
	const float dx = _max(_max(box.min.x - from.x, from.x - box.max.x), 0.f);
	const float dy = _max(_max(box.min.y - from.y, from.y - box.max.y), 0.f);
	const float dz = _max(_max(box.min.z - from.z, from.z - box.max.z), 0.f);
	return _sqrt(dx * dx + dy * dy + dz * dz);
}

// A lamp lights nothing beyond its range, so no page beyond it throws a shadow that the lamp could show
static bool world_page_casts(const CDB::WorldDrawPage& page, const CFrustum& frustum, const light* lamp)
{
	if (lamp && world_page_distance(page.box, lamp->position) > lamp->range)
		return false;
	Fvector centre;
	page.box.getcenter(centre);
	u32 mask = frustum.getMask();
	return frustum.testSphere(centre, page.box.getradius(), mask) != fcvNone;
}

bool CRender::has_world_casters(const light* lamp) const
{
	if (!m_world_pages)
		return false;
	const auto casters = std::atomic_load(&m_world_pages->casters);
	if (!casters)
		return false;
	return std::any_of(casters->begin(), casters->end(), [lamp](const WorldPages::Caster& caster)
	{
		return !lamp || world_page_casts(*caster.page, lamp->X.S.frustum, lamp);
	});
}

void CRender::render_world_casters(CBackend& commands, const CFrustum& frustum, const light* lamp)
{
	if (!m_world_pages)
		return;
	const auto casters = std::atomic_load(&m_world_pages->casters);
	if (!casters || casters->empty())
		return;
	u32 draws = 0;
	for (const auto& caster : *casters)
	{
		const auto& page = *caster.page;
		if (!world_page_casts(page, frustum, lamp))
			continue;
		Fmatrix place;
		place.translate(page.origin);
		commands.set_xform_world(place);
		commands.set_Geometry(caster.buffers->geometry);
		// All ground is opaque: one material for the whole page
		commands.set_Element(m_junction_materials[0]->E[SE_R2_SHADOW]._get());
		commands.set_CullMode(CULL_NONE);
		const auto& shape = page.lods[caster.lod];
		for (size_t i = 0; i < shape.ranges.size();)
		{
			const u32 first = shape.ranges[i].first;
			u32 triangles = 0;
			for (; i < shape.ranges.size() && shape.ranges[i].first == first + triangles * 3; ++i)
				triangles += shape.ranges[i].triangles;
			if (!triangles)
			{
				++i;
				continue;
			}
			commands.Render(D3DPT_TRIANGLELIST, shape.first_vertex, 0, shape.vertices, first, triangles);
			++draws;
		}
	}
	if (const auto scene = std::atomic_load(&m_world_pages->objects.scene))
	{
		const auto count = m_world_pages->objects.draw(commands, *scene, frustum, true, lamp);
		m_world_pages->objects.shadow_draws.fetch_add(count.draws, std::memory_order_relaxed);
		m_world_pages->objects.shadow_objects.fetch_add(count.objects, std::memory_order_relaxed);
	}
	commands.set_xform_world(Fidentity);
	commands.set_Vertices(nullptr, 0);
	commands.set_Indices(nullptr);
	commands.set_CullMode(CULL_CCW);
	m_world_pages->shadow_draws.fetch_add(draws, std::memory_order_relaxed);
	if (lamp)
		m_world_pages->lamp_draws.fetch_add(draws, std::memory_order_relaxed);
	else if (&frustum == &rainwet_cull_frustum)
		m_world_pages->rain_draws.fetch_add(draws, std::memory_order_relaxed);
}

void CRender::release_world_pages()
{
	if (m_world_pages)
	{
		world_levels::drawn = false;
		world_levels::apply();
	}
	xr_delete(m_world_pages);
}

void CRender::render_world_pages(CBackend& commands)
{
	const auto loaded = g_pGameLevel->ObjectSpace.GetStaticModel()->world_drawn();
	if (!loaded || loaded->pages.empty() || !m_junction_materials[0]._get())
		return;
	if (!m_world_pages)
		m_world_pages = xr_new<WorldPages>();
	frame_loads::scope step(frame_loads::step, "world ground draw");
	auto& world = *m_world_pages;
	world.take_steps();
	const auto set = world.within(loaded, Device.vCameraPosition);
	world.upload_ticks = 0;
	if (!world.shared && FAILED(WorldPages::create(set->indices->data(), set->indices->size() * 2, D3D11_BIND_INDEX_BUFFER, &world.shared)))
		return;
	++world.pass;

	// World materials: ground, asphalt, concrete, dirt, gravel (tools/worldcook/export_v5.py)
	static constexpr u32 finish[] = {0, 2, 1, 3, 3};
	const auto element = [&](u32 material) -> ShaderElement*
	{
		return m_junction_materials[material < std::size(finish) ? finish[material] : 0]->E[SE_R2_NORMAL_LQ]._get();
	};
	Target->bind_scene_targets(commands);
	rmNormal(commands);
	const Fvector& eye = Device.vCameraPosition;
	u32 fresh = 0, visible = 0, triangles = 0, missing = 0;
	// Everything at once behind the loading screen, a few in a frame later
	const u32 budget = Device.dwPrecacheFrame || world.pass == 1 ? 1000u : world_levels::chunk().pages;
	for (const auto& page : set->pages)
	{
		auto& buffers = world.pages[page.get()];
		buffers.seen = world.pass;
		Fvector centre;
		page->box.getcenter(centre);
		u32 mask = 0xffffffff;
		if (buffers.failed || ViewBase.testSphere(centre, page->box.getradius(), mask) == fcvNone)
			continue;
		if (!buffers.page)
		{
			if (fresh >= budget)
			{
				++missing;
				continue;
			}
			++fresh;
			buffers.page = page;
			if (!world.upload(buffers))
			{
				buffers.failed = true;
				continue;
			}
		}
		const u32 lod = world_page_lod(*page, world_page_distance(page->box, eye));

		Fmatrix place;
		place.translate(page->origin);
		commands.set_xform_world(place);
		commands.set_xform_world_prev(place);
		commands.set_Geometry(buffers.geometry);
		const auto& shape = page->lods[lod];
		for (const auto& range : shape.ranges)
		{
			commands.set_Element(element(range.material));
			commands.set_CullMode(CULL_NONE);
			commands.apply_lmaterial();
			commands.Render(D3DPT_TRIANGLELIST, shape.first_vertex, 0, shape.vertices, range.first, range.triangles);
			triangles += range.triangles;
		}
		if (lod == 0 && buffers.skin)
		{
			commands.set_Geometry(buffers.skin_geometry);
			for (const auto& range : page->skin_ranges)
			{
				commands.set_Element(element(range.material));
				commands.set_CullMode(CULL_NONE);
				commands.apply_lmaterial();
				commands.Render(D3DPT_TRIANGLELIST, range.first, range.triangles);
				triangles += range.triangles;
			}
		}
		++visible;
	}
	world.objects.prepare(set);
	if (const auto scene = std::atomic_load(&world.objects.scene))
		world.objects.last = world.objects.draw(commands, *scene, ViewBase, false, nullptr);
	// Do not leave the last page's buffers bound to the immediate context.
	commands.set_xform_world(Fidentity);
	commands.set_xform_world_prev(Fidentity);
	commands.set_Vertices(nullptr, 0);
	commands.set_Indices(nullptr);
	commands.set_CullMode(CULL_CCW);

	// Hills behind the camera and out of view throw shadows into it: they need buffers too, after the seen ones
	auto casters = std::make_shared<std::vector<WorldPages::Caster>>();
	casters->reserve(set->pages.size());
	for (const auto& page : set->pages)
	{
		auto& buffers = world.pages[page.get()];
		const float distance = world_page_distance(page->box, eye);
		if (buffers.failed || distance > world_levels::chunk().casters)
			continue;
		if (!buffers.page)
		{
			if (fresh >= budget)
				continue;
			++fresh;
			buffers.page = page;
			if (!world.upload(buffers))
			{
				buffers.failed = true;
				continue;
			}
		}
		casters->push_back({page.get(), &buffers, world_page_lod(*page, distance)});
	}
	const auto textures_ready = [this]
	{
		const ShaderElement* shadow = m_junction_materials[0]->E[SE_R2_SHADOW]._get();
		if (!shadow || shadow->passes.empty())
			return false;
		if (const STextureList* textures = shadow->passes[0]->T._get())
			for (const auto& entry : *textures)
				if (auto* texture = entry.second._get(); texture && !texture->can_bind_async())
					return false;
		return true;
	};
	if (!textures_ready())
		casters->clear();
	frame_loads::add(frame_loads::step, "world page uploads", world.upload_ticks);
	const u32 caster_count = u32(casters->size());
	std::atomic_store(&world.casters, std::shared_ptr<const std::vector<WorldPages::Caster>>(std::move(casters)));

	for (auto it = world.pages.begin(); it != world.pages.end();)
		it = world.pass - it->second.seen < WorldPages::keep_passes ? std::next(it) : world.pages.erase(it);
	if (Device.dwFrame >= world.next_report)
	{
		world.next_report = Device.dwFrame + 600;
		Msg("[RSG-WORLD-R4] event=state frame=%u pages=%u visible=%u triangles=%u uploads=%u waiting=%u casters=%u shadow_draws=%u lamp_draws=%u rain_draws=%u loaded=%u", Device.dwFrame,
			u32(set->pages.size()), visible, triangles, world.uploads, missing, caster_count, world.shadow_draws.exchange(0), world.lamp_draws.exchange(0), world.rain_draws.exchange(0), u32(loaded->pages.size()));
		auto& o = world.objects;
		if (!o.materials.empty())
			Msg("[RSG-WORLD-R4] event=objects frame=%u visible=%u draws=%u triangles=%u models=%u materials_wanted=%u shadow_draws=%u shadow_objects=%u", Device.dwFrame,
				o.last.objects, o.last.draws, o.last.triangles, o.uploads, u32(o.wanted.size()), o.shadow_draws.exchange(0), o.shadow_objects.exchange(0));
	}
}
