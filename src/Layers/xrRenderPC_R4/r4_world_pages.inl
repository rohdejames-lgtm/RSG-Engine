// Included by r4_R_render.cpp. Draws the ground of the paged world (xrCDB/world_pager.h) into the G-buffer.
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
	ID3DIndexBuffer* shared = nullptr;
	u32 pass = 0, uploads = 0, next_report = 0;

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
		return true;
	}
};

void CRender::release_world_pages()
{
	xr_delete(m_world_pages);
}

void CRender::render_world_pages(CBackend& commands)
{
	const auto set = g_pGameLevel->ObjectSpace.GetStaticModel()->world_drawn();
	if (!set || set->pages.empty() || !m_junction_materials[0]._get())
		return;
	if (!m_world_pages)
		m_world_pages = xr_new<WorldPages>();
	auto& world = *m_world_pages;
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
			// Everything at once behind the loading screen, a few in a frame later
			if (fresh >= (Device.dwPrecacheFrame || world.pass == 1 ? 1000u : 6u))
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
		const float dx = _max(_max(page->box.min.x - eye.x, eye.x - page->box.max.x), 0.f);
		const float dy = _max(_max(page->box.min.y - eye.y, eye.y - page->box.max.y), 0.f);
		const float dz = _max(_max(page->box.min.z - eye.z, eye.z - page->box.max.z), 0.f);
		const float distance = _sqrt(dx * dx + dy * dy + dz * dz);
		u32 lod = distance < 160.f ? 0 : distance < 400.f ? 1 : distance < 800.f ? 2 : 3;
		while (lod && page->lods[lod].ranges.empty())
			--lod;
		while (lod + 1 < std::size(page->lods) && page->lods[lod].ranges.empty())
			++lod;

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
	// Do not leave the last page's buffers bound to the immediate context.
	commands.set_xform_world(Fidentity);
	commands.set_xform_world_prev(Fidentity);
	commands.set_Vertices(nullptr, 0);
	commands.set_Indices(nullptr);
	commands.set_CullMode(CULL_CCW);
	for (auto it = world.pages.begin(); it != world.pages.end();)
		it = it->second.seen == world.pass ? std::next(it) : world.pages.erase(it);
	if (Device.dwFrame >= world.next_report)
	{
		world.next_report = Device.dwFrame + 600;
		Msg("[RSG-WORLD-R4] event=state frame=%u pages=%u visible=%u triangles=%u uploads=%u waiting=%u", Device.dwFrame,
			u32(set->pages.size()), visible, triangles, world.uploads, missing);
	}
}
