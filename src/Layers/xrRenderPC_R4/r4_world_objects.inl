// Included by r4_world_pages.inl. Draws the objects of the paged world (buildings, props; job E12b): all that is seen of one model
// in one call for each of its materials. Shaders are those of the game for static geometry; world_object_shaders makes the vertex
// shader take its matrices from a buffer with one entry for each object (dx10ResourceManager_Resources.cpp).
extern thread_local bool world_object_shaders;
extern std::atomic<bool> world_object_shaders_failed;
extern const char world_object_shader[];

struct WorldObjectDraws
{
	struct Mesh
	{
		std::shared_ptr<const CDB::WorldModel> model;
		ID3DVertexBuffer* vertices = nullptr;
		ID3DIndexBuffer* indices = nullptr;
		ref_geom geometry; // none: could not be made

		~Mesh()
		{
			geometry.destroy();
			_RELEASE(vertices);
			_RELEASE(indices);
		}
	};
	// What the threads that record shadow maps read. Never changes; the last ones stay for keep_scenes frames
	struct Scene
	{
		std::shared_ptr<const CDB::WorldDrawSet> set;
		std::vector<std::shared_ptr<Mesh>> meshes; // by asset
		std::vector<u8> ready; // by material: its textures for the shadow can be bound on any thread
	};
	struct Row { float x[4], y[4], z[4]; }; // of one object: the first three rows of its matrix
	struct Instances
	{
		ID3D11Buffer* buffer = nullptr;
		ID3D11ShaderResourceView* view = nullptr;
		u32 room = 0;
	};
	struct Count { u32 objects = 0, draws = 0, triangles = 0; };

	static constexpr u32 keep_scenes = 4;
	static constexpr float shadow_reach = 60.f, shadow_distance = 300.f, hq_distance = 40.f;

	std::shared_ptr<const Scene> scene; // std::atomic_load and atomic_store only
	std::vector<std::pair<u32, std::shared_ptr<const Scene>>> old; // pass it was replaced in
	std::vector<std::shared_ptr<Mesh>> meshes;
	std::vector<ref_shader> materials; // by row of Index::asset_materials. Its size never changes
	std::vector<u8> known; // 1: wanted, 2: made
	std::vector<u32> wanted;
	std::shared_ptr<const std::vector<std::shared_ptr<const CDB::WorldModel>>> seen; // everything in it is uploaded
	std::mutex instances_lock;
	std::map<u32, Instances> instances; // by context
	std::atomic<u32> shadow_draws{0}, shadow_objects{0};
	Count last;
	u32 pass = 0, uploads = 0;
	bool failed = false;

	~WorldObjectDraws()
	{
		scene = nullptr;
		old.clear();
		meshes.clear();
		for (auto& material : materials)
			material.destroy();
		for (auto& [context, i] : instances)
		{
			_RELEASE(i.view);
			_RELEASE(i.buffer);
		}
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

	std::shared_ptr<Mesh> upload(u32 asset, std::shared_ptr<const CDB::WorldModel> model)
	{
		auto mesh = std::make_shared<Mesh>();
		mesh->model = std::move(model);
		const auto& m = *mesh->model;
		if (m.ranges.empty())
			return mesh;
		HRESULT result = create(m.vertices.data(), m.vertices.size() * sizeof(JunctionVertex), D3D11_BIND_VERTEX_BUFFER, &mesh->vertices);
		if (SUCCEEDED(result))
			result = create(m.indices.data(), m.indices.size() * 2, D3D11_BIND_INDEX_BUFFER, &mesh->indices);
		if (FAILED(result))
		{
			Msg("! [RSG-WORLD-R4] event=upload_failed model=%u hresult=%08x", asset, u32(result));
			return mesh;
		}
		mesh->geometry.create(junction_vertex_declaration, mesh->vertices, mesh->indices);
		++uploads;
		for (const auto& r : m.ranges)
			if (!known[r.material])
			{
				known[r.material] = 1;
				wanted.push_back(r.material);
			}
		return mesh;
	}

	static bool shadow_ready(const ref_shader& material)
	{
		const ShaderElement* shadow = material._get() ? material->E[SE_R2_SHADOW]._get() : nullptr;
		if (!shadow || shadow->passes.empty())
			return false;
		if (const STextureList* textures = shadow->passes[0]->T._get())
			for (const auto& entry : *textures)
				if (auto* texture = entry.second._get(); texture && !texture->can_bind_async())
					return false;
		return true;
	}

	// Render thread, once per frame: buffers and materials for models that came, a few in a frame
	void prepare(const std::shared_ptr<const CDB::WorldDrawSet>& set)
	{
		++pass;
		while (!old.empty() && pass - old.front().first > keep_scenes)
			old.erase(old.begin());
		if (failed || !set->index || !set->index->has_objects() || !set->models)
			return;
		const bool whole = Device.dwPrecacheFrame || pass == 1;
		if (materials.empty())
		{
			materials.resize(set->index->asset_materials.size());
			known.resize(materials.size());
			meshes.resize(set->models->size());
		}
		auto next = std::make_shared<Scene>();
		const auto now = std::atomic_load(&scene);
		bool changed = !now || now->set != set;
		if (seen != set->models)
		{
			size_t bytes = 0;
			bool all = true;
			for (u32 i = 0; i < u32(meshes.size()); ++i)
			{
				const auto& model = (*set->models)[i];
				if (meshes[i] ? meshes[i]->model == model : !model)
					continue;
				if (!model)
				{
					meshes[i] = nullptr;
					changed = true;
					continue;
				}
				if (bytes > size_t(world_levels::chunk().object_mb) << 20 && !whole)
				{
					all = false;
					break;
				}
				bytes += model->vertices.size() * sizeof(JunctionVertex) + model->indices.size() * 2;
				meshes[i] = upload(i, model);
				changed = true;
			}
			if (all)
				seen = set->models;
		}
		const u64 begin = CPU::QPC(), most = CPU::qpc_freq / 1000; // 1 ms
		while (!wanted.empty() && (whole || CPU::QPC() - begin < most))
		{
			const u32 row = wanted.back();
			wanted.pop_back();
			const auto& from = set->index->asset_materials[row];
			world_object_shaders = true;
			materials[row].create(CDB::world_surface(from) == CDB::WorldSurface::holes ? "def_shaders\\def_aref_v" : "def_shaders\\def_vertex", from.texture);
			world_object_shaders = false;
			known[row] = 2;
			// With any other vertex shader all objects would be drawn in one place
			for (const u32 e : {SE_R2_NORMAL_HQ, SE_R2_NORMAL_LQ, SE_R2_SHADOW})
				if (const ShaderElement* element = materials[row]._get() ? materials[row]->E[e]._get() : nullptr)
					for (const auto& drawn : element->passes)
						if (!strstr(drawn->vs->cName.c_str(), world_object_shader))
						{
							Msg("! [RSG-WORLD-R4] event=object_shader result=FAIL shader=%s", drawn->vs->cName.c_str());
							world_object_shaders_failed = true;
						}
			if (world_object_shaders_failed)
			{
				Msg("! [RSG-WORLD-R4] event=objects_off reason=vertex_shader: the objects are solid, but not drawn");
				failed = true;
				std::atomic_store(&scene, std::shared_ptr<const Scene>());
				return;
			}
		}
		next->ready.resize(materials.size());
		for (size_t i = 0; i < materials.size(); ++i)
			next->ready[i] = known[i] == 2 && shadow_ready(materials[i]);
		if (!changed && now->ready == next->ready)
			return;
		next->set = set;
		next->meshes = meshes;
		if (now)
			old.push_back({pass, now});
		std::atomic_store(&scene, std::shared_ptr<const Scene>(std::move(next)));
	}

	// The buffer of a context; one thread records a context at a time
	Instances* room_for(u32 context, u32 count)
	{
		Instances* to;
		{
			std::lock_guard guard(instances_lock);
			to = &instances[context];
		}
		if (to->room >= count)
			return to;
		_RELEASE(to->view);
		_RELEASE(to->buffer);
		to->room = _max(count + count / 2, 4096u);
		D3D11_BUFFER_DESC descriptor = {};
		descriptor.ByteWidth = to->room * sizeof(Row);
		descriptor.Usage = D3D11_USAGE_DYNAMIC;
		descriptor.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		descriptor.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		descriptor.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
		descriptor.StructureByteStride = sizeof(Row);
		if (FAILED(HW.pDevice->CreateBuffer(&descriptor, nullptr, &to->buffer)) ||
			FAILED(HW.pDevice->CreateShaderResourceView(to->buffer, nullptr, &to->view)))
		{
			_RELEASE(to->buffer);
			to->room = 0;
			return nullptr;
		}
		return to;
	}

	// From any thread. lamp: only what it can light
	Count draw(CBackend& commands, const Scene& from, const CFrustum& frustum, bool shadow, const light* lamp)
	{
		struct Hit { const CDB::WorldObject* object; };
		struct Batch { u32 asset, first, count; float nearest; };
		static thread_local std::vector<Hit> hits;
		static thread_local std::vector<Batch> batches;
		static thread_local std::vector<s32> batch_of; // by asset; -1 between calls
		hits.clear();
		batches.clear();
		batch_of.resize(from.meshes.size(), -1);
		Count count;
		const Fvector eye = Device.vCameraPosition;
		const float reach = shadow ? _min(CDB::world_object_reach, shadow_reach) : CDB::world_object_reach;
		const auto away = [](const Fbox& box, const Fvector& at)
		{
			const float dx = _max(_max(box.min.x - at.x, at.x - box.max.x), 0.f), dy = _max(_max(box.min.y - at.y, at.y - box.max.y), 0.f);
			const float dz = _max(_max(box.min.z - at.z, at.z - box.max.z), 0.f);
			return _sqrt(dx * dx + dy * dy + dz * dz);
		};
		for (const auto& page : from.set->pages)
		{
			const auto* objects = page->objects.get();
			if (!objects)
				continue;
			const float distance = away(objects->box, eye);
			if (objects->items.front().radius * reach < distance || (shadow && distance > shadow_distance) ||
				(lamp && away(objects->box, lamp->position) > lamp->range))
				continue;
			Fvector centre;
			objects->box.getcenter(centre);
			u32 mask = frustum.getMask();
			if (frustum.testSphere(centre, objects->box.getradius(), mask) == fcvNone)
				continue;
			for (const auto& o : objects->items)
			{
				if (o.radius * reach < distance)
					break; // the others are smaller
				const float to_eye = o.centre.distance_to(eye) - o.radius;
				if (to_eye > o.radius * reach || (shadow && to_eye > shadow_distance) ||
					(lamp && o.centre.distance_to(lamp->position) > lamp->range + o.radius))
					continue;
				const auto* mesh = from.meshes[o.asset].get();
				if (!mesh || !mesh->geometry._get())
					continue;
				Fvector middle = o.centre;
				u32 planes = mask;
				if (planes && frustum.testSphere(middle, o.radius, planes) == fcvNone)
					continue;
				s32& batch = batch_of[o.asset];
				if (batch < 0)
				{
					batch = s32(batches.size());
					batches.push_back({o.asset, 0, 0, to_eye});
				}
				++batches[batch].count;
				batches[batch].nearest = _min(batches[batch].nearest, to_eye);
				hits.push_back({&o});
			}
		}
		if (hits.empty())
			return count;
		u32 first = 0;
		for (auto& b : batches)
		{
			b.first = first;
			first += b.count;
			b.count = 0;
		}
		Instances* buffer = room_for(commands.context_id, first);
		auto* context = HW.get_context(commands.context_id);
		D3D11_MAPPED_SUBRESOURCE mapped;
		if (!buffer || FAILED(context->Map(buffer->buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		{
			for (const auto& b : batches)
				batch_of[b.asset] = -1;
			return count;
		}
		// Places are given from near the eye, so that they keep their millimetres far from the middle of the world
		const Fvector origin{floorf(eye.x), floorf(eye.y), floorf(eye.z)};
		auto* rows = static_cast<Row*>(mapped.pData);
		for (const auto& hit : hits)
		{
			const auto& o = *hit.object;
			auto& b = batches[batch_of[o.asset]];
			rows[b.first + b.count++] = {
				{o.turn[0][0], o.turn[1][0], o.turn[2][0], o.place.x - origin.x},
				{o.turn[0][1], o.turn[1][1], o.turn[2][1], o.place.y - origin.y},
				{o.turn[0][2], o.turn[1][2], o.turn[2][2], o.place.z - origin.z}};
		}
		context->Unmap(buffer->buffer, 0);

		static shared_str base_name("rsg_object_base");
		Fmatrix place;
		place.translate(origin);
		commands.set_xform_world(place);
		commands.set_xform_world_prev(place);
		for (const auto& b : batches)
		{
			batch_of[b.asset] = -1;
			auto& mesh = *from.meshes[b.asset];
			const auto& model = *mesh.model;
			commands.set_Geometry(mesh.geometry);
			for (const auto& range : shadow ? model.shadow : model.ranges)
			{
				if (shadow ? !from.ready[range.material] : !materials_made(range.material))
					continue;
				auto* element = materials[range.material]->E[shadow ? SE_R2_SHADOW : b.nearest < hq_distance ? SE_R2_NORMAL_HQ : SE_R2_NORMAL_LQ]._get();
				if (!element || element->passes.empty())
					continue;
				commands.set_Element(element);
				commands.set_CullMode(shadow || (from.set->index->asset_materials[range.material].flags & 1) ? CULL_NONE : CULL_CCW);
				if (!shadow)
					commands.apply_lmaterial();
				commands.set_VS_Buffer(0, buffer->view);
				commands.set_c(base_name, float(b.first), 0.f, 0.f, 0.f);
				commands.RenderInstancedIndexed(D3DPT_TRIANGLELIST, range.base, 0, range.vertices, range.first, range.triangles, b.count, 0);
				++count.draws;
				count.triangles += range.triangles * b.count;
			}
		}
		commands.set_VS_Buffer(0, nullptr);
		count.objects = u32(hits.size());
		return count;
	}

	bool materials_made(u32 row) const { return known[row] == 2; } // render thread only
};
