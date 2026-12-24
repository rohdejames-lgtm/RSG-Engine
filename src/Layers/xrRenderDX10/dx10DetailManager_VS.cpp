#include "stdafx.h"
#include "../xrRender/DetailManager.h"
#include "../xrRender/r__dsgraph_manager.h"

#include "../../xrEngine/igame_persistent.h"
#include "../../xrEngine/environment.h"

#include "../xrRenderDX10/dx10BufferUtils.h"

const int quant = 16384;
extern int r2_detail_instancing_buffer_size;
#ifdef USE_DX11
extern int ps_r2_detail_shared;
#endif
#ifndef USE_DX11
const int c_hdr = 10;
const int c_size = 4;

static D3DVERTEXELEMENT9 dwDecl[] =
{
	{0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0}, // pos
	{0, 12, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0}, // uv
	D3DDECL_END()
};

#pragma pack(push,1)
struct vertHW
{
	float x, y, z;
	short u, v, t, mid;
};
#pragma pack(pop)
#endif

#ifndef USE_DX11
// Matches one float2x4 entry in the DX10 detail shaders' array constant.
struct InstanceDataDX10
{
	Fvector hpb;
	float scale;
	Fvector pos;
	float hemi;
};
static_assert(sizeof(InstanceDataDX10) == 32, "DX10 detail instances must occupy two float4 rows");

short QC(float v);
#endif
constexpr const xr_array<u32, 8> bufferSizes = {64, 128, 256, 512, 1024, 2048, 4096, 8192};

void CDetailManager::hw_Load_Shaders()
{
#ifndef USE_DX11
	// Create shader to access constant storage
	ref_shader S;
	S.create("details\\set");
	R_constant_table& T0 = *(S->E[0]->passes[0]->constants);
	R_constant_table& T1 = *(S->E[1]->passes[0]->constants);
	hwc_consts = T0.get("consts");
	hwc_wave = T0.get("wave");
	hwc_wind = T0.get("dir2D");
	hwc_array = T0.get("array");
	hwc_s_consts = T1.get("consts");
	hwc_s_xform = T1.get("xform");
	hwc_s_array = T1.get("array");
#endif

	//Prepare descs
#ifdef USE_DX11
	D3D11_BUFFER_DESC bufferDesc = {};
	bufferDesc.Usage = D3D11_USAGE_DYNAMIC;
	bufferDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	bufferDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
	bufferDesc.StructureByteStride = sizeof(DetailInstance);

	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.Format = DXGI_FORMAT_UNKNOWN;
	srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;

	// Uploads recorded on different D3D contexts must not share a dynamic buffer.
	for (u32 context_id = 0; context_id < RenderContext::ContextCount; ++context_id)
	{
		// The opaque scene contexts never record detail instances.
		if (context_id >= RenderContext::SceneStaticFirst &&
			context_id < RenderContext::SceneDynamicFirst + RenderContext::SceneDynamicCount)
			continue;

		for (u32 size : bufferSizes)
		{
			bufferDesc.ByteWidth = size * sizeof(DetailInstance);
			ID3D11Buffer* buffer = nullptr;
			R_CHK(HW.pDevice->CreateBuffer(&bufferDesc, nullptr, &buffer));
			if (buffer)
				detailBuffer_map[context_id].insert({size, buffer});

			srvDesc.Buffer.NumElements = size;
			ID3D11ShaderResourceView* srv = nullptr;
			R_CHK(HW.pDevice->CreateShaderResourceView(buffer, &srvDesc, &srv));
			if (srv)
				detailSRV_map[context_id].insert({size, srv});
		}
	}

#endif
}

void CDetailManager::UpdateWind()
{
	if (m_detail_animation_frame != Device.dwFrame)
	{
		m_detail_prev_time = m_time_pos;
		m_detail_prev_dir1.set(_sin(m_time_rot_1), 0, _cos(m_time_rot_1), 0).normalize().mul(swing_current.amp1);
		m_detail_prev_dir2.set(_sin(m_time_rot_2), 0, _cos(m_time_rot_2), 0).normalize().mul(swing_current.amp2);

		// Can't use Device.fTimeDelta since it is smoothed. The unsmoothed global
		// time produces less choppy detail animation.
		float fDelta = Device.fTimeGlobal - m_global_time_old;
		if ((fDelta < 0) || (fDelta > 1)) fDelta = 0.03f;
		m_global_time_old = Device.fTimeGlobal;

		m_time_rot_1 += PI_MUL_2 * fDelta / swing_current.rot1;
		m_time_rot_2 += PI_MUL_2 * fDelta / swing_current.rot2;
		m_time_pos += fDelta * swing_current.speed;
		m_detail_animation_frame = Device.dwFrame;
	}
}

#ifdef USE_DX11
bool CDetailManager::BeginFrame()
{
	// Capture main-view inputs before recording overlaps scene draws. MT_CALC
	// owns the separate instance/model arrays until PrepareFrame joins it.
	auto& frame = m_detail_frame;
	frame.outdoor_visible = false;
	frame.shared = false;
	if (!dtSlots || !psDeviceFlags.is(rsDetails))
		return false;

	frame.blender_mode = g_pGamePersistent->m_pGShaderConstants->m_blender_mode;
	frame.blender_mode.w = 1.f;
	const auto& env = g_pGamePersistent->Environment();
	frame.wind_anim = env.wind_anim;
	frame.wind_anim_prev = Device.wind_anim_prev;
	frame.wind_setup = ps_ssfx_wind_grass;
	frame.wind_params.set(env.CurrentEnv->wind_direction, env.CurrentEnv->wind_velocity, 0.f, 0.f);
	frame.grass_align = ps_ssfx_terrain_grass_align;
	frame.bender_setup = ps_ssfx_int_grass_params_1;
	frame.share = ps_r2_detail_shared != 0;
	// The same condition and distance as in CRender::calculate_sun_cascades.
	frame.sun = psDeviceFlags2.test(rsGrassShadow) && ps_ssfx_grass_shadows.x > 0.f;
	frame.sun_fade_distance = dm_fade * dm_fade * ps_ssfx_grass_shadows.y;
	frame.outdoor_visible = RImplementation.GMBase.is_sector_visible(RImplementation.pOutdoorSector);
	return true;
}

bool CDetailManager::CanRecordAsync() const
{
	return m_detail_frame.outdoor_visible && TexturesReady();
}

bool CDetailManager::TexturesReady() const
{
	if (objects.empty())
		return false;

	// First-use uploads and animated textures can touch the immediate context during
	// binding. The models of a level nearly always share one shader.
	const ShaderElement* checked[2] = {};
	for (const CDetail* object : objects)
	{
		for (u32 lod = 0; lod < 2; ++lod)
		{
			const ShaderElement* element = object->shader->E[lod]._get();
			if (element && element == checked[lod])
				continue;
			checked[lod] = element;
			if (!element || element->passes.empty())
				return false;
			for (u32 n = 0; n < element->passes.size(); ++n)
			{
				if (!element->passes[n])
					return false;
				const auto& textures = element->passes[n]->T;
				if (!textures)
					continue;
				for (const auto& entry : *textures)
				{
					CTexture* texture = entry.second._get();
					if (texture && !texture->can_bind_async())
						return false;
				}
			}
		}
	}
	return true;
}

void CDetailManager::ReleaseSharedInstances()
{
	for (auto& view : m_shared_instances.views)
		_RELEASE(view);
	m_shared_instances.views.clear();
	_RELEASE(m_shared_instances.buffer);
	_RELEASE(m_shared_instances.upload);
	m_shared_instances.capacity = 0;
}

bool CDetailManager::ReserveSharedInstances(u32 count)
{
	auto& shared = m_shared_instances;
	if (count <= shared.capacity)
		return true;

	// Room to grow, so that walking into denser grass does not reallocate every time.
	// Lists of earlier frames keep their own references to the old buffers.
	const u32 capacity = detail_align(_max(count + count / 2, 16384u));
	ReleaseSharedInstances();

	D3D11_BUFFER_DESC desc = {};
	desc.ByteWidth = capacity * sizeof(DetailInstance);
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
	desc.StructureByteStride = sizeof(DetailInstance);
	desc.Usage = D3D11_USAGE_DEFAULT;
	HRESULT result = HW.pDevice->CreateBuffer(&desc, nullptr, &shared.buffer);
	if (SUCCEEDED(result))
	{
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		result = HW.pDevice->CreateBuffer(&desc, nullptr, &shared.upload);
	}
	if (FAILED(result))
	{
		Msg("! Shared grass buffer for %u blades failed: 0x%08x", capacity, static_cast<u32>(result));
		ReleaseSharedInstances();
		return false;
	}
	shared.capacity = capacity;
	shared.views.resize(capacity / DetailViewStep, nullptr);
	return true;
}

bool CDetailManager::CreateSharedView(u32 first)
{
	auto& shared = m_shared_instances;
	ID3D11ShaderResourceView*& view = shared.views[first / DetailViewStep];
	if (view)
		return true;

	D3D11_SHADER_RESOURCE_VIEW_DESC desc = {};
	desc.Format = DXGI_FORMAT_UNKNOWN;
	desc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	desc.Buffer.FirstElement = first;
	desc.Buffer.NumElements = shared.capacity - first;
	return SUCCEEDED(HW.pDevice->CreateShaderResourceView(shared.buffer, &desc, &view));
}

// Fills the buffer that the main view and the sun cascades draw from. On failure
// every pass copies its own instances, as local lights always do.
bool CDetailManager::ShareInstances(CBackend& cmd_list)
{
	PROF_EVENT("Share grass instances", PROF_CAT(Rendering));
	auto& frame = m_detail_frame;
	u32 end = 0;
	for (auto& models : frame.models)
		for (DetailModelRange& range : models)
			if (!range.old_format)
				end = detail_layout(range, detail_align(end), frame.sun, frame.sun_fade_distance);
	PROF_TAG("Grass shared elements", end);
	if (!end || !ReserveSharedInstances(end))
		return false;
	for (const auto& models : frame.models)
		for (const DetailModelRange& range : models)
			if (!range.old_format && (!CreateSharedView(range.first) ||
				(range.sun_faded_count && !CreateSharedView(range.sun_faded_first))))
				return false;

	auto* context = HW.get_context(cmd_list.context_id);
	D3D11_MAPPED_SUBRESOURCE mapped = {};
	const HRESULT result = context->Map(m_shared_instances.upload, 0, D3D_MAP_WRITE_DISCARD, 0, &mapped);
	if (FAILED(result))
	{
		Msg("! Shared grass buffer Map failed: 0x%08x", static_cast<u32>(result));
		return false;
	}
	for (const auto& models : frame.models)
		for (const DetailModelRange& range : models)
			if (!range.old_format)
				detail_fill(static_cast<DetailInstance*>(mapped.pData), range, frame.sun, frame.sun_fade_distance);
	context->Unmap(m_shared_instances.upload, 0);

	// Shadow lists are recorded on other contexts. They read a default buffer, whose
	// contents do not depend on which context mapped it.
	const D3D11_BOX box = {0, 0, 0, end * u32(sizeof(DetailInstance)), 1, 1};
	context->CopySubresourceRegion(m_shared_instances.buffer, 0, 0, 0, 0, m_shared_instances.upload, 0, &box);
	return true;
}

bool CDetailManager::PrepareFrame(CBackend& cmd_list)
{
	PROF_EVENT("Prepare grass frame", PROF_CAT(Rendering));
	auto& frame = m_detail_frame;
	// Join the worker or build fresh instances on the first scene frame after a gap.
	PrepareVisibility();
	m_frame_rendered.store(Device.dwFrame, std::memory_order_release);
	if (m_frame_calc != Device.dwFrame)
	{
		frame.outdoor_visible = false;
		return false;
	}

	swing_current.lerp(swing_desc[0], swing_desc[1], m_detail_wind_strength);
	UpdateWind();
	frame.wind[0].set(_sin(m_time_rot_1), 0, _cos(m_time_rot_1), 0).normalize().mul(swing_current.amp1);
	frame.wind[1].set(_sin(m_time_rot_2), 0, _cos(m_time_rot_2), 0).normalize().mul(swing_current.amp2);
	frame.wave[0].set(1.f / 5.f, 1.f / 7.f, 1.f / 3.f, m_time_pos).div(PI_MUL_2);
	frame.wave[1].set(1.f / 3.f, 1.f / 7.f, 1.f / 5.f, m_time_pos).div(PI_MUL_2);
	frame.prev_wave[0].set(1.f / 5.f, 1.f / 7.f, 1.f / 3.f, m_detail_prev_time).div(PI_MUL_2);
	frame.prev_wave[1].set(1.f / 3.f, 1.f / 7.f, 1.f / 5.f, m_detail_prev_time).div(PI_MUL_2);

	constexpr float scale = 1.f / quant;
	frame.wave_consts.set(scale, scale, ps_r__Detail_l_aniso, ps_r__Detail_l_ambient);
	if (!frame.outdoor_visible || (frame.models[0].empty() && frame.models[1].empty() && frame.models[2].empty()))
		return false;
	frame.shared = frame.share && ShareInstances(cmd_list);
	return true;
}

u32 CDetailManager::Render(CBackend& cmd_list, u32 phase, float fade_distance,
	light* L, CDSGraphManager* shadow_graph) const
{
	PROF_EVENT("Render details", PROF_CAT(Rendering));
	PROF_TAG("Grass render phase", phase);
	PROF_TAG("Grass local light", static_cast<u32>(L != nullptr));
	const auto& frame = m_detail_frame;
	if (!frame.outdoor_visible || objects.empty())
		return 0;

	DetailPass pass{};
	pass.shadow = phase == CRender::PHASE_SMAP;
	pass.local_light = pass.shadow && L;
	pass.fade_distance = fade_distance;
	if (pass.local_light)
	{
		if (!(shadow_graph ? *shadow_graph : L->GMLight).is_sector_visible(RImplementation.pOutdoorSector))
			return 0;
		pass.light_position = L->position;
		pass.range_sqr = _sqr(L->range);
	}

	CStatTimer timer;
	timer.Begin();
	cmd_list.set_CullMode(CULL_NONE);
	cmd_list.set_xform_world(Fidentity);
	u32 submitted = 0;
	{
		PROF_EVENT("Grass waving 1", PROF_CAT(Rendering));
		submitted += hw_Render_dump(cmd_list, frame.wave_consts, frame.wave[0], frame.wind[0],
			frame.prev_wave[0], m_detail_prev_dir1, 1, 0, pass);
	}
	{
		PROF_EVENT("Grass waving 2", PROF_CAT(Rendering));
		submitted += hw_Render_dump(cmd_list, frame.wave_consts, frame.wave[1], frame.wind[1],
			frame.prev_wave[1], m_detail_prev_dir2, 2, 0, pass);
	}
	{
		PROF_EVENT("Grass still", PROF_CAT(Rendering));
		constexpr float scale = 1.f / quant;
		const Fvector4 consts = {scale, scale, scale, 1.f};
		// Preserve the still shader's second wave normalization.
		Fvector4 wave = frame.wave[1], prev_wave = frame.prev_wave[1];
		submitted += hw_Render_dump(cmd_list, consts, wave.div(PI_MUL_2), frame.wind[1],
			prev_wave.div(PI_MUL_2), m_detail_prev_dir2, 0, 1, pass);
	}
	cmd_list.set_CullMode(CULL_CCW);
	timer.End();
	if (cmd_list.context_id == CHW::IMM_CTX_ID)
	{
		Device.Statistic->RenderDUMP_DT_Render.accum += timer.accum;
		Device.Statistic->RenderDUMP_DT_Render.count += timer.count;
	}
	else
	{
		cmd_list.stat.detail_render_ticks += timer.accum;
		cmd_list.stat.detail_render_count += timer.count;
	}
	return submitted;
}

// Binds one pass of a detail shader with everything but the blades.
void CDetailManager::BindShader(CBackend& cmd_list, ShaderElement* element, u32 shader_pass, const Fvector4& consts,
	const Fvector4& wave, const Fvector4& wind, const Fvector4& prev_wave, const Fvector4& prev_wind) const
{
	static shared_str strConsts("consts");
	static shared_str strWave("wave");
	static shared_str strDir2D("dir2D");
	static shared_str strXForm("xform");

	// Vanilla grass/trees wind
	static shared_str strWavePrev("wave_prev");
	static shared_str strDir2DPrev("dir2D_prev");

	// Grass Benders
	static shared_str strPrevPos("benders_prevpos");
	static shared_str strPos("benders_pos");
	static shared_str strGrassSetup("benders_setup");

	static shared_str strGrassAlign("grass_align");
	static shared_str strBlenderMode("m_blender_mode");

    static shared_str strWindAnim("ssfx_wind_anim");
    static shared_str strWindAnimPrev("ssfx_wind_anim_prev");
    static shared_str strWindSetup("ssfx_wsetup_grass");
    static shared_str strWindParams("wind_params");
    const auto& frame = m_detail_frame;
    const int BendersQty = m_detail_benders_count;
    //Render state, shaders & so on
    {
        PROF_EVENT("Grass shader binding", PROF_CAT(Rendering));
        cmd_list.set_Element(element, shader_pass);
    }

    //Bind CBuffers
    {
        PROF_EVENT("Grass constant setup", PROF_CAT(Rendering));
        cmd_list.apply_lmaterial(); //Material ID
        cmd_list.set_c(strBlenderMode, frame.blender_mode);

        cmd_list.set_c(strConsts, consts);
        cmd_list.set_c(strWave, wave);
        cmd_list.set_c(strDir2D, wind);
        cmd_list.set_c(strXForm, m_detail_full_transform);
        cmd_list.set_c(strGrassAlign, frame.grass_align);
        cmd_list.set_c(strWindAnim, frame.wind_anim);
        cmd_list.set_c(strWindAnimPrev, frame.wind_anim_prev);
        cmd_list.set_c(strWindSetup, frame.wind_setup);
        cmd_list.set_c(strWindParams, frame.wind_params);

        cmd_list.set_c(strWavePrev, prev_wave);
        cmd_list.set_c(strDir2DPrev, prev_wind);
    }

    if (BendersQty > 1)
    {
        PROF_EVENT("Grass bender constants", PROF_CAT(Rendering));
        cmd_list.set_c(strGrassSetup, frame.bender_setup);

        Fvector4* c_grass;
        {
            void* GrassData;
            cmd_list.get_ConstantDirect(strPos, sizeof(m_detail_grass_pos) + sizeof(m_detail_grass_dir), &GrassData, 0, 0);
            c_grass = (Fvector4*)GrassData;
        }
        VERIFY(c_grass);

        if (c_grass)
        {
            c_grass[0].set(m_detail_grass_pos[0]);
            c_grass[16].set(m_detail_grass_dir[0]);

            for (int Bend = 1; Bend < BendersQty; Bend++)
            {
                c_grass[Bend].set(m_detail_grass_pos[Bend]);
                c_grass[Bend + 16].set(m_detail_grass_dir[Bend]);
            }
        }

        Fvector4* c_prev_grass;
        {
            void* prev_GrassData;
            cmd_list.get_ConstantDirect(strPrevPos, sizeof(m_detail_grass_prev_pos) + sizeof(m_detail_grass_prev_dir), &prev_GrassData, 0, 0);
            c_prev_grass = (Fvector4*)prev_GrassData;
        }
        VERIFY(c_prev_grass);

        if (c_prev_grass)
        {
            for (int Bend = 0; Bend < BendersQty; Bend++)
            {
                c_prev_grass[Bend].set(m_detail_grass_prev_pos[Bend]);
                c_prev_grass[Bend + 16].set(m_detail_grass_prev_dir[Bend]);
            }
        }
    }
}

// Shaders from before the structured buffer (DetailInstances.h). The blades go through the
// constant buffers of the recording context, which no other context writes, so this is as safe
// on worker threads as the other constants.
u32 CDetailManager::RenderOldFormat(CBackend& cmd_list, const DetailModelRange& model, u32 var_id, const DetailPass& pass) const
{
	PROF_EVENT("Grass old format", PROF_CAT(Rendering));
	static shared_str strArray("array");
	static shared_str strExData("exdata");
	CDetail& Object = *objects[model.model];
	if (!Object.old_Geom)
		return 0;
	cmd_list.set_Geometry(Object.old_Geom);

	u32 submitted = 0;
	detail_old_draw(*model.slots, var_id, Object.old_batch,
		[&](const DetailSlotRef& slot)
		{
			if (pass.local_light)
				return detail_old_light_scale(*slot.old, pass.light_position, pass.range_sqr);
			return pass.shadow ? detail_sun_scale(slot.distance, pass.fade_distance) : 1.f;
		},
		[&](DetailOldInstance*& array, Fvector4*& exdata)
		{
			// Every call marks the buffer for upload, so it is needed for each draw.
			void* data = nullptr;
			cmd_list.get_ConstantDirect(strExData, Object.old_batch * sizeof(Fvector4), &data, nullptr, nullptr);
			exdata = static_cast<Fvector4*>(data);
			cmd_list.get_ConstantDirect(strArray, Object.old_batch * sizeof(DetailOldInstance), &data, nullptr, nullptr);
			array = static_cast<DetailOldInstance*>(data);
			return array != nullptr;
		},
		[&](u32 count)
		{
			const u32 verts = count * Object.number_vertices;
			cmd_list.Render(D3DPT_TRIANGLELIST, 0, 0, verts, 0, count * Object.number_indices / 3);
			cmd_list.stat.r.s_details.add(verts);
			submitted += count;
		});
	return submitted;
}

u32 CDetailManager::hw_Render_dump(CBackend& cmd_list, const Fvector4& consts, const Fvector4& wave, const Fvector4& wind,
	const Fvector4& prev_wave, const Fvector4& prev_wind, u32 var_id, u32 lod_id, const DetailPass& pass) const
#else
void CDetailManager::hw_Render(CBackend& cmd_list, u32 phase, light* L, CDSGraphManager* shadow_graph)
{
	PROF_EVENT("CDetailManager::hw_Render", PROF_CAT(Rendering));
	PROF_TAG("Grass render phase", phase);
	PROF_TAG("Grass local light", static_cast<u32>(L != nullptr));
	UpdateWind();
	//float		tm_rot1		= (PI_MUL_2*Device.fTimeGlobal/swing_current.rot1);
	//float		tm_rot2		= (PI_MUL_2*Device.fTimeGlobal/swing_current.rot2);
	float tm_rot1 = m_time_rot_1;
	float tm_rot2 = m_time_rot_2;

	Fvector4 dir1, dir2;
	dir1.set(_sin(tm_rot1), 0, _cos(tm_rot1), 0).normalize().mul(swing_current.amp1);
	dir2.set(_sin(tm_rot2), 0, _cos(tm_rot2), 0).normalize().mul(swing_current.amp2);

	// Setup geometry and DMA
	cmd_list.set_CullMode(CULL_NONE);
	cmd_list.set_xform_world(Fidentity);
#ifndef USE_DX11
	cmd_list.set_Geometry(hw_Geom);
#endif
	float scale = 1.f / float(quant);
	Fvector4 wave, prev_wave;
	Fvector4 consts;

	// Wave0
	consts.set(scale, scale, ps_r__Detail_l_aniso, ps_r__Detail_l_ambient);
	//wave.set				(1.f/5.f,		1.f/7.f,	1.f/3.f,	Device.fTimeGlobal*swing_current.speed);
	wave.set(1.f / 5.f, 1.f / 7.f, 1.f / 3.f, m_time_pos);
	prev_wave.set(1.f / 5.f, 1.f / 7.f, 1.f / 3.f, m_detail_prev_time);
	//cmd_list.set_c			(&*hwc_consts,	scale,		scale,		ps_r__Detail_l_aniso,	ps_r__Detail_l_ambient);				// consts
	//cmd_list.set_c			(&*hwc_wave,	wave.div(PI_MUL_2));	// wave
	//cmd_list.set_c			(&*hwc_wind,	dir1);																					// wind-dir
	//hw_Render_dump			(&*hwc_array,	1, 0, c_hdr );
	{
		PROF_EVENT("Grass waving 1", PROF_CAT(Rendering));
		hw_Render_dump(cmd_list, consts, wave.div(PI_MUL_2), dir1, prev_wave.div(PI_MUL_2), m_detail_prev_dir1, 1, 0, phase, L, shadow_graph);
	}

	// Wave1
	//wave.set				(1.f/3.f,		1.f/7.f,	1.f/5.f,	Device.fTimeGlobal*swing_current.speed);
	wave.set(1.f / 3.f, 1.f / 7.f, 1.f / 5.f, m_time_pos);
	prev_wave.set(1.f / 3.f, 1.f / 7.f, 1.f / 5.f, m_detail_prev_time);
	//cmd_list.set_c			(&*hwc_wave,	wave.div(PI_MUL_2));	// wave
	//cmd_list.set_c			(&*hwc_wind,	dir2);																					// wind-dir
	//hw_Render_dump			(&*hwc_array,	2, 0, c_hdr );
	{
		PROF_EVENT("Grass waving 2", PROF_CAT(Rendering));
		hw_Render_dump(cmd_list, consts, wave.div(PI_MUL_2), dir2, prev_wave.div(PI_MUL_2), m_detail_prev_dir2, 2, 0, phase, L, shadow_graph);
	}

	// Still
	consts.set(scale, scale, scale, 1.f);
	//cmd_list.set_c			(&*hwc_s_consts,scale,		scale,		scale,				1.f);
	//cmd_list.set_c			(&*hwc_s_xform,	Device.mFullTransform);
	//hw_Render_dump			(&*hwc_s_array,	0, 1, c_hdr );
	{
		PROF_EVENT("Grass still", PROF_CAT(Rendering));
		hw_Render_dump(cmd_list, consts, wave.div(PI_MUL_2), dir2, prev_wave.div(PI_MUL_2), m_detail_prev_dir2, 0, 1, phase, L, shadow_graph);
	}

	cmd_list.set_CullMode(CULL_CCW);
}

void CDetailManager::hw_Render_dump(CBackend& cmd_list, const Fvector4& consts, const Fvector4& wave, const Fvector4& wind,
									const Fvector4& prev_wave, const Fvector4& prev_wind, u32 var_id, u32 lod_id,
									u32 phase, light* L, CDSGraphManager* shadow_graph)
#endif
{
#ifndef USE_DX11
	static shared_str strConsts("consts");
	static shared_str strWave("wave");
	static shared_str strDir2D("dir2D");
	static shared_str strArray("array");
	static shared_str strXForm("xform");

	// Vanilla grass/trees wind
	static shared_str strWavePrev("wave_prev");
	static shared_str strDir2DPrev("dir2D_prev");

	// Grass Benders
	static shared_str strPrevPos("benders_prevpos");
	static shared_str strPos("benders_pos");
	static shared_str strGrassSetup("benders_setup");

	static shared_str strGrassAlign("grass_align");
	static shared_str strBlenderMode("m_blender_mode");
#endif

#ifdef USE_DX11
    const auto& frame = m_detail_frame;
    const auto& models = frame.models[var_id];
    if (models.empty())
        return 0;
    u32 submitted = 0;

    // Models with the same shader follow each other without binding it again.
    const ShaderElement* bound = nullptr;
    u32 bound_pass = 0;
    const auto bind = [&](ShaderElement* element, u32 shader_pass)
    {
        if (element == bound && shader_pass == bound_pass)
            return;
        BindShader(cmd_list, element, shader_pass, consts, wave, wind, prev_wave, prev_wind);
        bound = element;
        bound_pass = shader_pass;
    };
    // The old engine cast no shadows from still grass, and its shaders still get that picture.
    const bool skip_old = pass.shadow && var_id == 0;
    for (const DetailModelRange& model : models)
    {
        ShaderElement* element = objects[model.model]->shader->E[lod_id]._get();
        if (!model.old_format || skip_old || !element)
            continue;
        for (u32 n = 0; n < element->passes.size(); ++n)
        {
            bind(element, n);
            const u32 drawn = RenderOldFormat(cmd_list, model, var_id, pass);
            if (!n)
                submitted += drawn;
        }
    }

    const auto draw = [&](CDetail& Object, u32 instanceCount)
    {
        PROF_EVENT("Grass draw submission", PROF_CAT(Rendering));
        cmd_list.RenderInstancedIndexed(D3DPT_TRIANGLELIST, 0, 0, Object.number_vertices,
            0, Object.number_indices / 3, instanceCount, 0);
        cmd_list.stat.r.s_details.add(Object.number_vertices * instanceCount);
        submitted += instanceCount;
    };

    if (frame.shared && !pass.local_light &&
        (!pass.shadow || (frame.sun && pass.fade_distance == frame.sun_fade_distance)))
    {
        const auto& views = m_shared_instances.views;
        for (const DetailModelRange& range : models)
        {
            CDetail& Object = *objects[range.model];
            ShaderElement* element = Object.shader->E[lod_id]._get();
            const u32 count = pass.shadow ? range.sun_count : range.count;
            const u32 faded = pass.shadow ? range.sun_faded_count : 0;
            if (range.old_format || !element || (!count && !faded))
                continue;
            bind(element, 0);
            cmd_list.set_Geometry(Object.hw_Geom);
            if (count)
            {
                cmd_list.set_VS_Buffer(0, views[range.first / DetailViewStep]);
                draw(Object, count);
            }
            if (faded)
            {
                cmd_list.set_VS_Buffer(0, views[range.sun_faded_first / DetailViewStep]);
                draw(Object, faded);
            }
        }
        return submitted;
    }

    // Local lights shrink and drop blades on their own terms and touch few of them.
    const auto& buffers = detailBuffer_map[cmd_list.context_id];
    u32 largestBufferSize = buffers.rbegin()->first;
    auto it = buffers.lower_bound(static_cast<u32>(r2_detail_instancing_buffer_size));
    if (it != buffers.end())
        largestBufferSize = it->first;

    for (const DetailModelRange& model : models)
    {
        CDetail& Object = *objects[model.model];
        ShaderElement* element = Object.shader->E[lod_id]._get();
        if (model.old_format || !element)
            continue;
        PROF_EVENT("Grass model", PROF_CAT(Rendering));
        PROF_TAG("Grass model index", model.model);
        PROF_TAG("Grass candidates", model.count);
        PROF_TAG("Grass slot lists", model.slots->size());

        const u32 candidates = _min(model.count, largestBufferSize);
        const auto buffer = buffers.lower_bound(candidates);
        const u32 currentSize = buffer->first;
        ID3D11Buffer* currentBuffer = buffer->second;
        PROF_TAG("Grass buffer capacity", currentSize);

        u32 instanceCount = 0;
        [[maybe_unused]] const u32 before = submitted;
        DetailInstance* storage = nullptr;
        const auto flush = [&]()
        {
            {
                PROF_EVENT("Grass instance Unmap", PROF_CAT(Rendering));
                HW.get_context(cmd_list.context_id)->Unmap(currentBuffer, 0);
            }
            // Set here, so that a model without a single blade in the pass binds nothing.
            bind(element, 0);
            cmd_list.set_VS_Buffer(0, detailSRV_map[cmd_list.context_id].find(currentSize)->second);
            cmd_list.set_Geometry(Object.hw_Geom);
            draw(Object, instanceCount);
            instanceCount = 0;
            storage = nullptr;
        };

        {
            PROF_EVENT("Grass cull and fill", PROF_CAT(Rendering));
            bool map_failed = false;
            for (const DetailSlotRef& slot : *model.slots)
            {
                if (pass.local_light && detail_slot_unlit(slot, pass.light_position, pass.range_sqr))
                    continue;
                float shadow_scale = pass.shadow && !pass.local_light
                    ? detail_sun_scale(slot.distance, pass.fade_distance) : 1.f;
                if (shadow_scale <= 0.f)
                    continue;

                for (u32 i = 0; i < slot.count; ++i)
                {
                    if (pass.local_light)
                    {
                        shadow_scale = detail_light_scale(slot.items[i].pos, pass.light_position, pass.range_sqr);
                        if (shadow_scale <= 0.f)
                            continue;
                    }

                    if (!storage)
                    {
                        PROF_EVENT("Grass instance Map", PROF_CAT(Rendering));
                        D3D11_MAPPED_SUBRESOURCE mapped = {};
                        const HRESULT result = HW.get_context(cmd_list.context_id)->Map(currentBuffer, 0,
                            D3D_MAP_WRITE_DISCARD, 0, &mapped);
                        if (FAILED(result))
                        {
                            Msg("! Detail instance buffer Map failed: 0x%08x", static_cast<u32>(result));
                            PROF_TAG("Grass Map failure", static_cast<u32>(result));
                            map_failed = true;
                            break;
                        }
                        storage = static_cast<DetailInstance*>(mapped.pData);
                    }

                    DetailInstance data = slot.items[i];
                    data.scale *= shadow_scale;
                    storage[instanceCount++] = data;
                    if (instanceCount == currentSize)
                        flush();
                }
                if (map_failed)
                    break;
            }
        }
        if (instanceCount)
            flush();

        PROF_TAG("Grass submitted instances", submitted - before);
        PROF_TAG("Grass batches", (submitted - before + currentSize - 1) / currentSize);
    }
    return submitted;
#else
	Fvector4 blender_mode = g_pGamePersistent->m_pGShaderConstants->m_blender_mode;
	blender_mode.w = 1.f;

	const int BendersQty = m_detail_benders_count;
	Device.Statistic->RenderDUMP_DT_Count = 0;

	static shared_str strExData("exdata");

	// Matrices and offsets
	u32 vOffset = 0;
	u32 iOffset = 0;

	vis_list& list = m_visibles[var_id];

	// Iterate
	for (u32 O = 0; O < objects.size(); O++)
	{
		CDetail& Object = *objects[O];
		VisibleSlotList& vis = list[O];
		if (!vis.empty())
		{
			for (u32 iPass = 0; iPass < Object.shader->E[lod_id]->passes.size(); ++iPass)
			{
				// Setup matrices + colors (and flush it as necessary)
				//cmd_list.set_Element				(Object.shader->E[lod_id]);
				cmd_list.set_Element(Object.shader->E[lod_id], iPass);
				cmd_list.apply_lmaterial();
				// Keep grass mode local to this backend. Changing the global value here
				// races with constant binding on the immediate render thread.
				cmd_list.set_c(strBlenderMode, blender_mode);

				//	This could be cached in the corresponding consatant buffer
				//	as it is done for DX9
				cmd_list.set_c(strConsts, consts);
				cmd_list.set_c(strWave, wave);
				cmd_list.set_c(strDir2D, wind);
				cmd_list.set_c(strXForm, m_detail_full_transform);
				cmd_list.set_c(strGrassAlign, ps_ssfx_terrain_grass_align);

				cmd_list.set_c(strWavePrev, prev_wave);
				cmd_list.set_c(strDir2DPrev, prev_wind);

				if (BendersQty > 1)
				{
					cmd_list.set_c(strGrassSetup, ps_ssfx_int_grass_params_1);

					Fvector4* c_grass;
					{
						void* GrassData;
						cmd_list.get_ConstantDirect(strPos, sizeof(m_detail_grass_pos) + sizeof(m_detail_grass_dir),
							&GrassData, 0, 0);
						c_grass = (Fvector4*)GrassData;
					}
					VERIFY(c_grass);

					if (c_grass)
					{
						for (int Bend = 0; Bend < BendersQty; Bend++)
						{
							c_grass[Bend].set(m_detail_grass_pos[Bend]);
							c_grass[Bend + 16].set(m_detail_grass_dir[Bend]);
						}
					}

					Fvector4* c_prev_grass;
					{
						void* prev_GrassData;
						cmd_list.get_ConstantDirect(strPrevPos,
							sizeof(m_detail_grass_prev_pos) + sizeof(m_detail_grass_prev_dir), &prev_GrassData, 0, 0);
						c_prev_grass = (Fvector4*)prev_GrassData;
					}
					VERIFY(c_prev_grass);

					if (c_prev_grass)
					{
						for (int Bend = 0; Bend < BendersQty; Bend++)
						{
							c_prev_grass[Bend].set(m_detail_grass_prev_pos[Bend]);
							c_prev_grass[Bend + 16].set(m_detail_grass_prev_dir[Bend]);
						}
					}
				}

				Fvector4* c_ExData = nullptr;
				InstanceDataDX10* c_storage = nullptr;
				u32 dwBatch = 0;

				auto _vI = vis.begin();
				auto _vE = vis.end();
				for (; _vI != _vE; _vI++)
				{
					const SlotItemVec* items = *_vI;
					auto _iI = items->begin();
					auto _iE = items->end();
					for (; _iI != _iE; _iI++)
					{
						SlotItem& Instance = **_iI;

						if (!RImplementation.GMBase.is_sector_visible(RImplementation.pOutdoorSector))
							continue;

						if (phase == CRender::PHASE_SMAP && L)
						{
							CDSGraphManager& light_graph = shadow_graph ? *shadow_graph : L->GMLight;
							if (!light_graph.is_sector_visible(RImplementation.pOutdoorSector))
								continue;

							if (L->position.distance_to_sqr(Instance.pos) >= _sqr(L->range))
								continue;
						}

						if (dwBatch == 0)
						{
							cmd_list.get_ConstantDirect(strExData, hw_BatchSize * sizeof(Fvector4), (void**)&c_ExData, 0, 0);
							cmd_list.get_ConstantDirect(strArray, hw_BatchSize * sizeof(InstanceDataDX10), (void**)&c_storage, 0, 0);
						}
						if (!c_storage) continue;

						float scale = 1.f;

						// Sort of fade using the scale
						// fade_distance == -1 use light_position to define "fade", anything else uses fade_distance
						if (fade_distance <= -1)
							scale *= 1.0f - Instance.pos.distance_to_xz_sqr(light_position) * 0.005f;
						else if (Instance.distance > fade_distance)
							scale *= 1.0f - abs(Instance.distance - fade_distance) * 0.005f;

						if (scale <= 0 || Instance.alpha <= 0)
							continue;

						if (c_ExData)
							c_ExData[dwBatch].set(Instance.normal.x, Instance.normal.y, Instance.normal.z, Instance.alpha);
						c_storage[dwBatch] = {Instance.hpb, Instance.scale_calculated * scale, Instance.pos, Instance.c_hemi};
						dwBatch ++;

						if (dwBatch == hw_BatchSize)
						{
							// flush
							Device.Statistic->RenderDUMP_DT_Count += dwBatch;
							u32 dwCNT_verts = dwBatch * Object.number_vertices;
							u32 dwCNT_prims = (dwBatch * Object.number_indices) / 3;
							cmd_list.Render(D3DPT_TRIANGLELIST, vOffset, 0, dwCNT_verts, iOffset, dwCNT_prims);
							cmd_list.stat.r.s_details.add(dwCNT_verts);

							// restart
							dwBatch = 0;
						}
					}
				}

				// flush if nessecary
				if (dwBatch > 0)
				{
					Device.Statistic->RenderDUMP_DT_Count += dwBatch;
					u32 dwCNT_verts = dwBatch * Object.number_vertices;
					u32 dwCNT_prims = (dwBatch * Object.number_indices) / 3;
					cmd_list.Render(D3DPT_TRIANGLELIST, vOffset, 0, dwCNT_verts, iOffset, dwCNT_prims);
					cmd_list.stat.r.s_details.add(dwCNT_verts);
					dwBatch = 0;
				}
			}
			// Clean up
			// KD: we must not clear vis on r2 since we want details shadows
			if (ps_ssfx_grass_shadows.x <= 0)
			{
				if (!psDeviceFlags2.test(rsGrassShadow) || phase == CRender::PHASE_NORMAL) // phase normal without shadows
					vis.clear_not_free();
			}
		}
		vOffset += hw_BatchSize * Object.number_vertices;
		iOffset += hw_BatchSize * Object.number_indices;
	}
#endif
}
