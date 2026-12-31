#include "stdafx.h"
#include "../../xrEngine/igame_persistent.h"
#include "../xrRender/FBasicVisual.h"
#include "../../xrEngine/customhud.h"
#include "../../xrEngine/xr_object.h"
#include "../xrRender/SkeletonCustom.h"
#include "../../xrParticles/ParticlesAsyncManager.h"

#include "../xrRender/QueryHelper.h"

#include	"../xrRender/dxRenderDeviceRender.h"
#include	"../xrRender/ParticleVertices.h"
#include	"../xrRender/CopyReaders.h"
#include "../xrRenderDX10/dx10GpuTimeline.h"
#include "blender_deffer_flat.h"
#include "r4_scene.h"
#include "r4_original_vb.h"
#include "r4_junction_vertices.h"
#include "r4_junction_material.h"
#include "../../xrCDB/world_pager.h"
#include <map>


namespace
{
bool ui_3d_icon_atlas_active = false;
Fmatrix ui_3d_icon_project_saved;
Fmatrix ui_3d_icon_full_transform_saved;

using rsg_r4::JunctionVertex;
namespace portable = rsg_r4::portable;
using namespace rsg_r4::junction_material;
}

#include "r4_world_pages.inl"

void CRender::load_junction_materials()
{
	// Alternate the two deck finishes across shared edges so the 16 m tiles read in play.
	CBlender_deffer_flat blender;
	for (u32 index = 0; index < std::size(junction_textures); ++index)
	{
		string_path dds;
		if (LPCSTR texture = create_junction_material(blender, m_junction_materials[index], index, dds))
		{
			Msg("[RSG-R4] event=material slot=%u texture=%s", index, texture);
			continue;
		}
		Msg("! [RSG-R4] event=material_failed slot=%u", index);
		for (auto& entry : m_junction_materials)
			entry.destroy();
		return;
	}
}

void CRender::check_portable_terrain_conversion()
{
	constexpr LPCSTR fixture_level = "rsg_portable_r4_fixture";
	constexpr LPCSTR ohio_level = "wm14_st_clairsville";
	const auto level_name = g_pGameLevel->name();
	const LPCSTR level = level_name.c_str() ? level_name.c_str() : "";
	const auto reject = [level](LPCSTR reason, LPCSTR detail)
	{
		Msg("! [RSG-R4-PORTABLE] result=FAIL scope=cpu_conversion level=%s reason=%s detail=\"%s\"", level, reason, detail);
	};
	LPCSTR allowed_relative_path = nullptr;
	if (_stricmp(level, fixture_level) == 0)
		allowed_relative_path = "rsg_portable_r4_fixture\\level.wmt";
	else if (_stricmp(level, ohio_level) == 0)
		allowed_relative_path = "wm14_st_clairsville\\level.wmt";
	else
	{
		reject("wrong_level", "rsg_portable_r4_fixture or wm14_st_clairsville");
		return;
	}

	string_path package_path, allowed_path;
	FS.update_path(package_path, "$level$", "level.wmt");
	FS.update_path(allowed_path, "$game_levels$", allowed_relative_path);
	if (_stricmp(package_path, allowed_path) != 0)
	{
		reject("wrong_level_path", package_path);
		return;
	}

	std::error_code file_error;
	if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(package_path, file_error)))
	{
		reject("missing_loose_wmt", package_path);
		return;
	}
	portable::Reader reader;
	const auto open_status = reader.open(package_path);
	if (open_status != portable::Status::ok)
	{
		reject("open_wmt", portable_status_name(open_status));
		return;
	}
	const auto& index = *reader.index();
	if (index.cell_count != 8 || index.origin_x != -2250 || index.origin_z != -106 ||
		index.first.x != -2 || index.first.z != 0 || index.last.x != 1 || index.last.z != 1)
	{
		reject("fixture_layout", package_path);
		return;
	}

	string_path profile;
	FS.update_path(profile, "$app_data_root$", "");
	JunctionFixtureMaterial fixture;
	if (LPCSTR reason = prepare_junction_fixture_material(*this, fixture))
	{
		reject(reason, fixture.detail);
		return;
	}

	rsg_r4::PortableSeam seam{};
	for (const portable::CellId id : {portable::CellId{-1, 0}, portable::CellId{0, 0}})
	{
		portable::Cell source;
		const auto status = reader.read_cell(id, source);
		if (status != portable::Status::ok)
		{
			Msg("! [RSG-R4-PORTABLE] result=FAIL scope=cpu_conversion cell=(%d,%d) corners=0 reason=read_cell detail=%s",
				id.x, id.z, portable_status_name(status));
			return;
		}
		rsg_r4::PortableJunctionCell packed;
		if (!rsg_r4::pack_portable_cell(source, packed) || !rsg_r4::validate_portable_cell(source, packed, id.x < 0, seam))
		{
			Msg("! [RSG-R4-PORTABLE] result=FAIL scope=cpu_conversion cell=(%d,%d) corners=%zu reason=packed_geometry",
				id.x, id.z, packed.corners);
			return;
		}
		Msg("[RSG-R4-PORTABLE] event=cell_converted cell=(%d,%d) origin=(%d,%d,%d) faces=%zu corners=%zu winding=+Y source_bits=match",
			id.x, id.z, packed.origin_x, packed.origin_y, packed.origin_z, packed.triangles.size(), packed.corners);
	}
	Msg("[RSG-R4-PORTABLE] result=PASS scope=cpu_conversion level=%s package=\"%s\" profile_appdata=\"%s\" cells=8 converted=2 "
		"seam_u=4608/512 sampler=smp_base_wrap shader=deferred_lq vertex_shader=\"%s\" decoder=\"%s\" fixture_texture_slot=0 "
		"fixture_texture=%s dds=\"%s\" diagnostic_tint=white source_tint=unavailable source_texture=unavailable",
		level, package_path, profile, fixture.vertex_shader, fixture.decoder, fixture.texture, fixture.dds);
}

bool CRender::upload_junction_tile(const CDB::MODEL& model, u32 index)
{
	const Fvector* vertices;
	const CDB::TRI* faces;
	u32 vertex_count, face_count;
	if (!model.junction_geometry(index, vertices, vertex_count, faces, face_count) || face_count < 3)
	{
		Msg("! [RSG-R4] event=rsg_junction_render_upload_failed tile=%u frame=%u reason=geometry", index, Device.dwFrame);
		return false;
	}

	xr_vector<JunctionVertex> render_vertices;
	render_vertices.reserve(face_count * 3);
	for (u32 face = 0; face < face_count; ++face)
	{
		const auto& triangle = faces[face];
		const Fvector& a = vertices[triangle.verts[0]];
		const Fvector& b = vertices[triangle.verts[1]];
		const Fvector& c = vertices[triangle.verts[2]];
		for (auto vertex : rsg_r4::pack_junction_triangle(a, b, c))
		{
			// Repeat the base texture every four metres. The validated CFORM bounds fit SHORT2.
			// Rebased on a 16 m grid (the texture repeats every 4 m), so any level width fits SHORT2.
			vertex.u = static_cast<s16>((vertex.position.x - floorf(_min(a.x, _min(b.x, c.x)) / 16.f) * 16.f) * 256.f);
			vertex.v = static_cast<s16>((vertex.position.z - floorf(_min(a.z, _min(b.z, c.z)) / 16.f) * 16.f) * 256.f);
			render_vertices.push_back(vertex);
		}
	}

	const u32 bytes = static_cast<u32>(render_vertices.size() * sizeof(JunctionVertex));
	D3D11_BUFFER_DESC descriptor = {};
	descriptor.ByteWidth = bytes;
	descriptor.Usage = D3D11_USAGE_IMMUTABLE;
	descriptor.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	D3D11_SUBRESOURCE_DATA initial = {};
	initial.pSysMem = render_vertices.data();
	auto& tile = m_junction_tiles[index];
	const HRESULT result = HW.pDevice->CreateBuffer(&descriptor, &initial, &tile.buffer);
	if (FAILED(result))
	{
		Msg("! [RSG-R4] event=rsg_junction_render_upload_failed tile=%u frame=%u bytes=%u hresult=%08x",
			index, Device.dwFrame, bytes, static_cast<u32>(result));
		return false;
	}

	tile.geometry.create(junction_vertex_declaration, tile.buffer, nullptr);
	tile.bytes = bytes;
	// The derived junction generator appends the two deck faces after the clipped source faces.
	tile.source_faces = model.junction_terrain() ? face_count : face_count - 2;
	return true;
}

void CRender::retire_junction_tile(u32 index, LPCSTR reason)
{
	auto& tile = m_junction_tiles[index];
	if (tile.buffer)
	{
		tile.geometry.destroy();
		_RELEASE(tile.buffer);
		Msg("[RSG-R4] event=rsg_junction_render_retire tile=%u frame=%u bytes=%u reason=%s",
			index, Device.dwFrame, tile.bytes, reason);
	}
	tile = {};
}

void CRender::load_junction_road()
{
	m_road_checked = true;
	string_path path;
	if (!FS.exist(path, "$level$", "level.rsgroad"))
		return;
	IReader* reader = FS.r_open(path);
	const auto fail = [&](LPCSTR reason)
	{
		Msg("! [RSG-ROAD] result=FAIL reason=%s", reason);
		m_road_ranges.clear();
		FS.r_close(reader);
	};
	char magic[8] = {};
	if (reader->length() < 16)
		return fail("short");
	reader->r(magic, sizeof(magic));
	const u32 tiles = reader->r_u32();
	if (memcmp(magic, "RSGROAD2", 8) || tiles > junction_tile_count * 3 || reader->elapsed() < int(tiles * 16 + 4))
		return fail("header");
	m_road_ranges.assign(junction_tile_count * 3, {0, 0});
	u32 end = 0;
	for (u32 i = 0; i < tiles; ++i)
	{
		const u32 tile = reader->r_u32(), layer = reader->r_u32(), first = reader->r_u32(), count = reader->r_u32();
		if (tile >= junction_tile_count || layer >= 3 || first != end || count % 3 || count > 0x10000)
			return fail("table");
		m_road_ranges[tile * 3 + layer] = {first, count};
		end += count;
	}
	const u32 total = reader->r_u32();
	if (total != end || !total || total > 12000000 || u32(reader->elapsed()) != total * sizeof(Fvector))
		return fail("size");
	const Fvector* points = static_cast<const Fvector*>(reader->pointer());
	xr_vector<JunctionVertex> vertices;
	vertices.reserve(total);
	for (u32 i = 0; i < total; i += 3)
	{
		const Fvector a = points[i], b = points[i + 1], c = points[i + 2];
		for (auto vertex : rsg_r4::pack_junction_triangle(a, b, c))
		{
			vertex.u = static_cast<s16>((vertex.position.x - floorf(_min(a.x, _min(b.x, c.x)) / 16.f) * 16.f) * 256.f);
			vertex.v = static_cast<s16>((vertex.position.z - floorf(_min(a.z, _min(b.z, c.z)) / 16.f) * 16.f) * 256.f);
			vertices.push_back(vertex);
		}
	}
	D3D11_BUFFER_DESC descriptor = {};
	descriptor.ByteWidth = total * sizeof(JunctionVertex);
	descriptor.Usage = D3D11_USAGE_IMMUTABLE;
	descriptor.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	D3D11_SUBRESOURCE_DATA initial = {};
	initial.pSysMem = vertices.data();
	if (FAILED(HW.pDevice->CreateBuffer(&descriptor, &initial, &m_road_buffer)))
		return fail("buffer");
	m_road_geometry.create(junction_vertex_declaration, m_road_buffer, nullptr);
	Msg("[RSG-ROAD] result=PASS tiles=%u faces=%u", tiles, total / 3);
	FS.r_close(reader);
}

void CRender::release_junction_tiles(LPCSTR reason)
{
	release_world_pages();
	if (m_road_buffer)
	{
		m_road_geometry.destroy();
		_RELEASE(m_road_buffer);
	}
	m_road_ranges.clear();
	m_road_checked = false;
	for (u32 index = 0; index < junction_tile_count; ++index)
		retire_junction_tile(index, reason);
}

void CRender::render_junction_tiles(CBackend& commands)
{
	if (!m_junction_materials[0]._get())
		return;
	const CDB::MODEL& model = *g_pGameLevel->ObjectSpace.GetStaticModel();
	static CDB::JunctionMask mask; // render thread only
	model.junction_residency(mask);
	for (u32 index = 0; index < junction_tile_count; ++index)
		if (!mask.test(index) && (m_junction_tiles[index].buffer || m_junction_tiles[index].upload_failed))
			retire_junction_tile(index, "collision_retire");

	if (!m_road_checked && model.junction_terrain())
		load_junction_road();
	bool drew_tile = false;
	for (u32 index = 0; index < junction_tile_count; ++index)
	{
		auto& tile = m_junction_tiles[index];
		if (!mask.test(index) || tile.upload_failed)
			continue;
		if (!tile.buffer && !upload_junction_tile(model, index))
		{
			tile.upload_failed = true;
			continue;
		}
		if (!drew_tile)
		{
			Target->bind_scene_targets(commands);
			rmNormal(commands);
			commands.set_xform_world(Fidentity);
			commands.set_xform_world_prev(Fidentity);
			drew_tile = true;
		}
		commands.set_Geometry(tile.geometry);
		commands.set_Element(m_junction_materials[0]->E[SE_R2_NORMAL_LQ]);
		commands.set_CullMode(CULL_NONE);
		commands.apply_lmaterial();
		commands.Render(D3DPT_TRIANGLELIST, 0, tile.source_faces);
		for (u32 layer = 0; m_road_buffer && layer < 3; ++layer)
		{
			const auto& range = m_road_ranges[index * 3 + layer];
			if (!range.second)
				continue;
			static constexpr u32 layer_material[3] = {2, 1, 3}; // asphalt, concrete, earth
			commands.set_Geometry(m_road_geometry);
			commands.set_Element(m_junction_materials[layer_material[layer]]->E[SE_R2_NORMAL_LQ]);
			commands.set_CullMode(CULL_NONE);
			commands.apply_lmaterial();
			commands.Render(D3DPT_TRIANGLELIST, range.first, range.second / 3);
		}
		if (!model.junction_terrain())
		{
			commands.set_Element(m_junction_materials[1 + index % 2]->E[SE_R2_NORMAL_LQ]);
			commands.set_CullMode(CULL_NONE);
			commands.apply_lmaterial();
			commands.Render(D3DPT_TRIANGLELIST, tile.source_faces * 3, 2);
		}
		if (!tile.submitted)
		{
			tile.submitted = true;
			Msg("[RSG-R4] event=rsg_junction_render_publish tile=%u frame=%u bytes=%u source_faces=%u resident=%u",
				index, Device.dwFrame, tile.bytes, tile.source_faces, u32(mask.count()));
		}
	}
	if (drew_tile)
	{
		// Do not leave the last tile's buffer bound to the immediate context.
		commands.set_Vertices(nullptr, 0);
		commands.set_CullMode(CULL_CCW);
	}
}

#if XRCORE_PROFILER == PROFILER_OPTICK
// Tag each lighting scope separately. A shadowed point light can contribute
// six entries, and a pending query can still use its previous visible result.
static void tag_light_pass(const CRender::_stats& before, const CRender::_stats& after)
{
	PROF_TAG("light pass queries polled", after.light_queries_polled - before.light_queries_polled);
	PROF_TAG("light pass queries not ready", after.light_queries_not_ready - before.light_queries_not_ready);
	PROF_TAG("light pass shadowed in", after.ls_shadowed_in - before.ls_shadowed_in);
	PROF_TAG("light pass shadowed visible", after.ls_shadowed_after_vis - before.ls_shadowed_after_vis);
	PROF_TAG("light pass shadowed rendered", after.ls_shadowed_rendered - before.ls_shadowed_rendered);
	PROF_TAG("light pass shadow atlases", after.s_used - before.s_used);
	PROF_TAG("light pass shadow maps", after.s_merged - before.s_merged);
	PROF_TAG("light pass unshadowed points in", after.ls_unshadowed_point_in - before.ls_unshadowed_point_in);
	PROF_TAG("light pass unshadowed points rendered", after.ls_unshadowed_point_rendered - before.ls_unshadowed_point_rendered);
	PROF_TAG("light pass unshadowed spots in", after.ls_unshadowed_spot_in - before.ls_unshadowed_spot_in);
	PROF_TAG("light pass unshadowed spots rendered", after.ls_unshadowed_spot_rendered - before.ls_unshadowed_spot_rendered);
}
#endif

void CRender::RenderMenu()
{
	Device.dwWidth = Device.Target_Width;
	Device.dwHeight = Device.Target_Height;
	PIX_EVENT(render_menu);
	//	Globals
	RCache.set_CullMode(CULL_CCW);
	RCache.set_Stencil(FALSE);
	RCache.set_ColorWriteEnable();

	// Main Render
	{
        Target->u_setrt(RCache, RImplementation.o.ssfx_core ? Target->rt_sceneAA : Target->rt_Generic_0, 0, 0, HW.pBaseZB); // LDR RT
		g_pGamePersistent->OnRenderPPUI_main(); // PP-UI
	}

	// Distort
	{
		FLOAT ColorRGBA[4] = {127.0f / 255.0f, 127.0f / 255.0f, 0.0f, 127.0f / 255.0f};
		Target->u_setrt(RCache, Target->rt_Generic_1, 0, 0, HW.pBaseZB); // Now RT is a distortion mask
		RCache.ClearRT(Target->rt_Generic_1->pRT, ColorRGBA);
		g_pGamePersistent->OnRenderPPUI_PP(); // PP-UI
	}

	// Actual Display
	Target->u_setrt(RCache, Device.dwWidth, Device.dwHeight, HW.pBaseRT,NULL,NULL, HW.pBaseZB);
	RCache.set_Shader(Target->s_menu);
	RCache.set_Geometry(Target->g_menu);

	Fvector2 p0, p1;
	u32 Offset;
	auto C = color_rgba(255, 255, 255, 255);
	float _w = float(Device.dwWidth);
	float _h = float(Device.dwHeight);
	float d_Z = EPS_S;
	float d_W = 1.f;
	p0.set(.5f / _w, .5f / _h);
	p1.set((_w + .5f) / _w, (_h + .5f) / _h);

	FVF::TL* pv = (FVF::TL*)dxRenderDeviceRender::Instance().Vertex.Lock(4, Target->g_menu->vb_stride, Offset);
	pv->set(EPS, float(_h + EPS), d_Z, d_W, C, p0.x, p1.y);
	pv++;
	pv->set(EPS, EPS, d_Z, d_W, C, p0.x, p0.y);
	pv++;
	pv->set(float(_w + EPS), float(_h + EPS), d_Z, d_W, C, p1.x, p1.y);
	pv++;
	pv->set(float(_w + EPS), EPS, d_Z, d_W, C, p1.x, p0.y);
	pv++;
	dxRenderDeviceRender::Instance().Vertex.Unlock(4, Target->g_menu->vb_stride);
	RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
}

extern u32 g_r;
extern int ps_r2_mt_render_details;
extern int ps_r2_sky_before_wait;

// Recording lives entirely inside Render(), after all skipped-frame exits.
// Both paths record the same command list and play it back after light queries.
namespace
{
struct MainDetailPass
{
	CBackend* commands = nullptr;
	u32 submitted = 0;
	bool async = false;

	void record(CRender& renderer)
	{
		PROF_EVENT("Details: record", PROF_CAT(Rendering));
		if (!renderer.Details->PrepareFrame(*commands))
			return;

		PIX_EVENT_CTX(*commands, DEFER_DETAILS);
		renderer.Target->bind_scene_targets(*commands);
		renderer.rmNormal(*commands);
		submitted = renderer.Details->Render(*commands, CRender::PHASE_NORMAL);
	}

	void start(CRender& renderer)
	{
		if (!renderer.Details || !renderer.Details->BeginFrame())
			return;

		// submit/discard invalidate the backend and reset its context ID.
		commands = &renderer.detail_cmd_list;
		commands->context_id = RenderContext::DetailContext;
		commands->stat = {};
		const auto& camera = renderer.get_imm_command_list().xforms;
		commands->set_xform_view(camera.m_v);
		commands->set_xform_project(camera.m_p);
		commands->set_xform_world_prev(Fidentity);
		commands->set_xform_view_prev(camera.m_v_prev);
		commands->set_xform_project_prev(camera.m_p_prev);

		async = renderer.o.mt_render && ps_r2_mt_render_details && renderer.Details->CanRecordAsync();
		PROF_TAG("Details async", static_cast<u32>(async));
		PROF_TAG("Details context", commands->context_id);
		if (async)
		{
			renderer.detail_render_task.run([this, &renderer, caller = GetCurrentThreadId()]
			{
				if (caller != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
				record(renderer);
			});
		}
	}

	void finish_recording(CRender& renderer)
	{
		if (async)
		{
			PROF_EVENT("Details: join task", PROF_CAT(Rendering));
			renderer.detail_render_task.wait();
		}
		else if (commands)
			record(renderer);
	}

	void submit(CRender& renderer, CBackend& immediate)
	{
		if (!commands)
			return;

		PROF_EVENT("Details: submit", PROF_CAT(Rendering));
		Device.Statistic->RenderDUMP_DT_Count = submitted;
		if (submitted)
		{
			commands->submit();

			// ExecuteCommandList(FALSE) reset the immediate pipeline. The next
			// phase_scene_begin restores G-buffer targets and stencil state.
			immediate.Invalidate();
			immediate.set_xform_world(Fidentity);
			immediate.set_xform_view(Device.mView);
			immediate.set_xform_project(Device.mProject);
			renderer.rmNormal(immediate);
		}
		else
			commands->discard();
		commands = nullptr;
	}
};
} // namespace

void CRender::Render()
{
	PIX_EVENT_C(CRender_Render, dx10_marker_frame);
	dx10_annotate_frame();

	rmNormal(RCache);

	IMainMenu* pMainMenu = g_pGamePersistent ? g_pGamePersistent->m_pMainMenu : 0;
	bool bMenu = pMainMenu ? pMainMenu->CanSkipSceneRendering() : false;

	if (!(g_pGameLevel && g_hud)
		|| bMenu)
	{
		disarm_road_pilot();
		discard_calculations();
		Device.dwWidth = Device.Target_Width;
		Device.dwHeight = Device.Target_Height;
		Target->u_setrt(RCache, Device.dwWidth, Device.dwHeight, HW.pBaseRT,NULL,NULL, HW.pBaseZB);
		return;
	}

	if (m_bFirstFrameAfterReset)
	{
		disarm_road_pilot();
		discard_calculations();
		Device.dwWidth = Device.Target_Width;
		Device.dwHeight = Device.Target_Height;
        UpdateSSFXTerrain_Textures = true;

		for (light* L : v_all_lights)//critical!!!
			L->m_moving_frames = 0;

		m_bFirstFrameAfterReset = false;
		return;
	}

	//.	VERIFY					(g_pGameLevel && g_pGameLevel->pHUD);

	// Clearing the targets and the sky's motion vectors need nothing of what is visible. r2_sky_before_wait: they are drawn
	// while main_calculate_task is at work. Passes of mods at the start of the frame keep their place behind it
	const auto begin_scene = [this]
	{
		Target->phase_bus(ShaderBus::stage_frame);
		Target->phase_scene_prepare();
		if (RImplementation.o.ssfx_motionvectors)
		{
			PIX_EVENT(DEFER_SKY_MVECTORS);
			Target->u_setrt(RCache, Device.dwWidth, Device.dwHeight, 0, 0, Target->rt_ssfx_motion_vectors->pRT, 0);

			FLOAT ColorRGBA[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			RCache.ClearRT(Target->rt_ssfx_motion_vectors->pRT, ColorRGBA);

			RCache.set_Stencil(FALSE);
			g_pGamePersistent->Environment().RenderSky(true);

			dxRenderDeviceRender::Instance().Index.Flush();
			dxRenderDeviceRender::Instance().Vertex.Flush();

			RCache.set_xform_world(Fidentity);
		}
	};
	const bool sky_first = ps_r2_sky_before_wait && !Target->bus_runs_at(ShaderBus::stage_frame);
	if (sky_first)
		begin_scene();
	wait_main_calculation();
	if (Wallmarks)
		Wallmarks->StartGather();
	CBackend& cmd_list = RImplementation.get_imm_command_list();
	if (!sky_first)
		begin_scene();


	//******* Main calc - DEFERRER RENDERER
	/*if (RImplementation.o.ssfx_core) // SSS23: DEPRECATED
	{
		// HUD Masking rendering
		FLOAT ColorRGBA[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
		RCache.ClearRT(Target->rt_ssfx_hud->pRT, ColorRGBA);

		Target->u_setrt(RCache, Target->rt_ssfx_hud, NULL, NULL, HW.pBaseZB);
		r_dsgraph_render_hud(true);

		// Reset Depth
		RCache.ClearZB(HW.pBaseZB, 1.0f);
	}*/


	if (ps_r2_ls_flags.test(R2FLAG_TERRAIN_PREPASS))
	{
		Target->u_setrt(RCache, Device.dwWidth, Device.dwHeight, NULL, NULL, NULL, !RImplementation.o.dx10_msaa ? HW.pBaseZB : Target->rt_MSAADepth->pZRT);
	}

	MainDetailPass details;
	//******* Main render :: PART-0	-- first
	{
		PIX_EVENT_C(DEFER_PART0_SPLIT, dx10_marker_gbuffer);
		// level, SPLIT
		Target->phase_scene_begin();
		details.start(*this);
		MainScenePass(*this).render();
		if (g_pGameLevel->ObjectSpace.GetStaticModel()->is_world())
			render_world_pages(cmd_list);
		else
			render_junction_tiles(cmd_list);
		render_portable_lod_tiles(cmd_list);
		if (m_road_pilot)
			render_road_pilot(cmd_list);

        if (RImplementation.o.ssfx_ice)
        {
            HW.get_context(CHW::IMM_CTX_ID)->CopyResource(RImplementation.Target->rt_ssfx_temp->pSurface, RImplementation.Target->rt_Color->pSurface);
            HW.get_context(CHW::IMM_CTX_ID)->CopyResource(RImplementation.Target->rt_ssfx_accum->pSurface, RImplementation.Target->rt_Position->pSurface);
            RImplementation.GMBase.r_dsgraph_render_water();
        }

		// Changing anisotropy replaces shared sampler objects.
		details.finish_recording(*this);
		Target->disable_aniso();
	}

	//  Redotix99: for 3D Shader Based Scopes 	
	// r2_copies_when_read: this copy of the depth is sampled by the glass of 3D scopes (scopelense(2) and (3), drawn
	// from the four lists below). Later users (upscaler, depth of the hands) fill the texture themselves before they
	// read it, where Screen Space Shaders are installed. Without a scope in view it is left out, unless a shader the
	// engine does not know binds the texture (CopyReaders.h).
	extern int ps_r2_copies_when_read;
	const auto& scope_lists = GMBase.RGraph;
	if (scope_3D_fake_enabled
		&& (!ps_r2_copies_when_read || !o.ssfx_core || (CopyReaders::seen.load(std::memory_order_relaxed) & CopyReaders::zb_other)
			|| !scope_lists.mapScopeHUD.empty() || !scope_lists.mapScopeCamAttached.empty()
			|| !scope_lists.mapScopeHUDSorted.empty() || !scope_lists.mapScopeCamAttachedSorted.empty()))
	{
		PIX_EVENT(DEFER_SCOPE_ZB_COPY);
		ID3D11Resource* zbuffer_res;
		HW.pBaseZB->GetResource(&zbuffer_res);
		HW.get_context(CHW::IMM_CTX_ID)->CopyResource(RImplementation.Target->rt_tempzb->pSurface, zbuffer_res);
		_RELEASE(zbuffer_res);
	}

	if (RImplementation.o.dx10_msaa)
		RCache.set_ZB(RImplementation.Target->rt_MSAADepth->pZRT);

	{
		PIX_EVENT(DEFER_TEST_LIGHT_VIS);
		//******* Occlusion testing of volume-limited light-sources
		Target->phase_occq();
		LP_normal.clear();
		LP_pending.clear();
		GMBase.r_dsgraph_capture_lights();
	}

	//******* Main render :: PART-1 (second)
	{
		PIX_EVENT_C(DEFER_PART1_SPLIT, dx10_marker_gbuffer);
		// level
		details.submit(*this, cmd_list);
		Target->phase_scene_begin();
		if (o.ssfx_core) HW.get_context(CHW::IMM_CTX_ID)->CopyResource(Target->rt_Accumulator->pSurface, Target->rt_Position->pSurface);
		GMBase.r_dsgraph_render_hud();
		GMBase.r_dsgraph_render_lods(true, true);
		Target->phase_scene_end();
		// Sun grass may overlap the remaining passes once HUD, LOD and scene state are finished.
		m_scene_pass_complete.set();
		if (GMBase.bus_mask_runs()) GMBase.r_dsgraph_render_bus_mask();
	}

	// Wall marks
	if (Wallmarks)
	{
		PIX_EVENT(DEFER_WALLMARKS);
		Target->phase_wallmarks();

		Wallmarks->Render(); // wallmarks has priority as normal geometry
	}

	// The first of these three calls that finds the simulation finished starts the workers
	if (particle_vertices::wanted() && CParticlesAsync::Finished())
		particle_vertices::start(GMBase);

	// full screen pass to mark msaa-edge pixels in highest stencil bit
	if (RImplementation.o.dx10_msaa)
	{
		PIX_EVENT(MARK_MSAA_EDGES);
		Target->mark_msaa_edges();
	}

    if (RImplementation.o.ssfx_core)
    {
        Target->phase_ssfx_special_pos();

        if (RImplementation.o.ssfx_terrain && UpdateSSFXTerrain_Textures)
        {
            UpdateSSFXTerrain_Textures = false;
            Target->phase_ssfx_build_terrain();
        }
    }

	//	TODO: DX10: Implement DX10 rain.
	if (m_rain_pending)
	{
		PIX_EVENT(DEFER_RAIN);
		sync_rain();
	}

	Target->phase_bus(ShaderBus::stage_gbuffer);

	{
		// Save previus and current matrices
		{
			static Fmatrix mm_saved_viewproj, mm_prev_to_cur;

			if (!Device.m_SecondViewport.IsSVPFrame())
			{
				Target->Matrix_previous.mul(mm_saved_viewproj, Device.mInvView);
				Target->Matrix_current.set(Device.mProject);
				mm_saved_viewproj.set(Device.mFullTransform);

                Fmatrix inv_prev;
                inv_prev.invert(mm_prev_to_cur);
                mm_prev_to_cur.mul_43(Device.mView, inv_prev);
                Target->Matrix_Prev_to_Cur.set(mm_prev_to_cur);

                mm_prev_to_cur.set(Device.mView);
			}
		}

		if (RImplementation.o.ssfx_sss && !Device.m_SecondViewport.IsSVPFrame())
		{
			static bool sss_rendered, sss_extended_rendered;

			// SSS Shadows
			if (ps_ssfx_sss_quality.z > 0)
			{
				PIX_EVENT(phase_ssfx_sss);
				Target->phase_ssfx_sss();
				sss_rendered = true;
			}
			else
			{
				if (sss_rendered) // Clear buffer
				{
					sss_rendered = false;
					FLOAT ColorRGBA[4] = { 1,1,1,1 };
					RCache.ClearRT(Target->rt_ssfx_sss->pRT, ColorRGBA);
				}
			}

			if (ps_ssfx_sss_quality.w > 0)
			{
				// Extra lights
				PIX_EVENT(phase_ssfx_sss_ext);
				Target->phase_ssfx_sss_ext(RImplementation.LP_normal);
				sss_extended_rendered = true;
			}
			else
			{
				if (sss_extended_rendered) // Clear buffer
				{
					sss_extended_rendered = false;
					FLOAT ColorRGBA[4] = { 1,1,1,1 };
					RCache.ClearRT(Target->rt_ssfx_sss_tmp->pRT, ColorRGBA);
					Target->ssfx_sss_ext_white[2] = true;
				}
			}
		}
	}

	// Directional light - fucking sun
	if (m_sun_pending) //bSUN && Device.dwFrame & 1 --Delayed sun update. Worth to check it in future
	{
		PIX_EVENT_C(DEFER_SUN, dx10_marker_lights);
		RImplementation.stats.l_visible ++;
		sync_sun_cascades();
		Target->increment_light_marker(cmd_list);
		Target->accum_direct_blend(cmd_list);
	}

	{
		PIX_EVENT_C(DEFER_SELF_ILLUM, dx10_marker_lights);
		Target->phase_accumulator(cmd_list);
		// Render emissive geometry, stencil - write 0x0 at pixel pos
		cmd_list.set_xform_project(Device.mProject);
		cmd_list.set_xform_view(Device.mView);
		// Stencil - write 0x1 at pixel pos - 
		if (!RImplementation.o.dx10_msaa)
			cmd_list.set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0xff, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE,
			                   D3DSTENCILOP_KEEP);
		else
			cmd_list.set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0x7f, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE,
			                   D3DSTENCILOP_KEEP);
		//RCache.set_Stencil				(TRUE,D3DCMP_ALWAYS,0x00,0xff,0xff,D3DSTENCILOP_KEEP,D3DSTENCILOP_REPLACE,D3DSTENCILOP_KEEP);
		cmd_list.set_CullMode(CULL_CCW);
		cmd_list.set_ColorWriteEnable();
		GMBase.r_dsgraph_render_emissive(RImplementation.o.ssfx_bloom ? false : true);
	}

	if (RImplementation.o.ssfx_bloom)
	{
		PIX_EVENT(DEFER_EMISSIVE_BLOOM);
		// Render Emissive on `rt_ssfx_bloom_emissive`
		FLOAT ColorRGBA[4] = { 0,0,0,0 };
		RCache.ClearRT(Target->rt_ssfx_bloom_emissive->pRT, ColorRGBA);
		Target->u_setrt(RCache, Target->rt_ssfx_bloom_emissive, NULL, NULL, !RImplementation.o.dx10_msaa ? HW.pBaseZB : Target->rt_MSAADepth->pZRT);
		// Keep regular HUD geometry out of the emissive target. It is already
		// present in the scene texture sampled by the bloom build pass; drawing it
		// here again treats every strict-sorted HUD surface as an emissive source.
		GMBase.r_dsgraph_render_emissive(true, false);
	}

#if XRCORE_PROFILER == PROFILER_OPTICK
	_stats before_lights = stats;
#endif
	if (particle_vertices::wanted() && CParticlesAsync::Finished())
		particle_vertices::start(GMBase);

	// Lighting, non dependant on OCCQ
	{
		PIX_EVENT_C(DEFER_LIGHT_NO_OCCQ, dx10_marker_lights);
		Target->phase_accumulator(cmd_list);
		render_lights(cmd_list, LP_normal);
#if XRCORE_PROFILER == PROFILER_OPTICK
		tag_light_pass(before_lights, stats);
		before_lights = stats;
#endif
	}

	// Lighting, dependant on OCCQ
	{
		PIX_EVENT_C(DEFER_LIGHT_OCCQ, dx10_marker_lights);
		render_lights(cmd_list, LP_pending);
#if XRCORE_PROFILER == PROFILER_OPTICK
		tag_light_pass(before_lights, stats);
#endif
	}

	{
		if (RImplementation.o.ssfx_volumetric && RImplementation.o.advancedpp)
		{
			PIX_EVENT(phase_ssfx_volumetric_blur);
			Target->phase_ssfx_volumetric_blur();
		}
	}

	// Postprocess
	{
		PIX_EVENT_C(DEFER_LIGHT_COMBINE, dx10_marker_lights);
		Target->phase_combine();
	}
	particle_vertices::finish();
	rsg_original_vb::end_frame();

#if XRCORE_PROFILER == PROFILER_OPTICK
	// Device Begin resets these counters each frame, independently of rs_stats.
	PROF_TAG("lights visible", stats.l_visible);
	PROF_TAG("lights shadowed", stats.ls_shadowed_rendered);
	PROF_TAG("occlusion queries", stats.o_queries);
	PROF_TAG("occlusion culled", stats.o_culled);
	PROF_TAG("local light queries issued", stats.light_queries_issued);
	PROF_TAG("local light queries polled", stats.light_queries_polled);
	PROF_TAG("local light queries visible", stats.light_queries_visible);
	PROF_TAG("local light queries culled", stats.light_queries_culled);
	PROF_TAG("local light queries not ready", stats.light_queries_not_ready);
	PROF_TAG("local light queries failed", stats.light_queries_failed);
#endif
}
#include "../xrRender/CHudInitializer.h"

void CRender::RenderUI3DDirect()
{
	RCache.ClearZB(HW.pBaseZB, 1.0f, 0);

	RCache.set_Z(FALSE);
	RCache.set_RT(HW.pBaseRT, 0);
	GMUI3D.r_dsgraph_render_ui_3d();
}

bool CRender::GetUI3DIconAtlasInfo(u32& width, u32& height, float& resolution)
{
	if (!ps_r4_atlas || !Target || !Target->rt_ui_3d_icons)
		return false;
	width = Target->rt_ui_3d_icons->dwWidth;
	height = Target->rt_ui_3d_icons->dwHeight;
	resolution = clampr(ps_r4_atlas_resolution, 0.1f, 1.f);
	return true;
}

bool CRender::BeginUI3DIconAtlas()
{
	if (ui_3d_icon_atlas_active || !ps_r4_atlas || !Target || !Target->rt_ui_3d_icons)
		return false;

	ui_3d_icon_atlas_active = true;
	ui_3d_icon_project_saved = Device.mProject3DIcons;
	ui_3d_icon_full_transform_saved = Device.mFullTransform3DIcons;

	const u32 width = Target->rt_ui_3d_icons->dwWidth;
	const u32 height = Target->rt_ui_3d_icons->dwHeight;
	// Match the allocated atlas aspect ratio to keep model proportions intact.
	Device.mProject3DIcons.build_projection_ortho(UI_3D_ICON_ORTHO_HEIGHT * float(width) / float(height),
		UI_3D_ICON_ORTHO_HEIGHT, UI_3D_ICON_NEAR_PLANE, UI_3D_ICON_FAR_PLANE);
	Device.mFullTransform3DIcons.mul(Device.mProject3DIcons, Device.mView);

	const ref_rt& raw = Target->rt_ui_3d_icons_raw_msaa ?
		Target->rt_ui_3d_icons_raw_msaa : Target->rt_ui_3d_icons_raw;
	Target->u_setrt(RCache, raw, nullptr, nullptr, Target->rt_ui_3d_icons_depth->pZRT);
	Target->set_viewport_size(HW.get_context(CHW::IMM_CTX_ID), width, height);

	const float clear_color[4] = {0.f, 0.f, 0.f, 0.f};
	RCache.ClearRT(raw->pRT, clear_color);
	RCache.ClearZB(Target->rt_ui_3d_icons_depth->pZRT,
		1.f, 0);
	return true;
}

void CRender::BeginUI3DIconAtlasItem()
{
	// The MT graph retains every submission, including repeated visuals in different cells.
}

void CRender::EndUI3DIconAtlas()
{
	if (!ui_3d_icon_atlas_active)
		return;

	RCache.set_Z(FALSE);
	GMUI3D.r_dsgraph_render_ui_3d();

	// The postprocess expects an ordinary Texture2D. Resolve the multisampled
	// model atlas after all cells have been rendered, before sampling it.
	Target->u_setrt(RCache, Target->rt_ui_3d_icons->dwWidth, Target->rt_ui_3d_icons->dwHeight,
		nullptr, nullptr, nullptr, nullptr);
	if (Target->rt_ui_3d_icons_raw_msaa)
		HW.get_context(CHW::IMM_CTX_ID)->ResolveSubresource(Target->rt_ui_3d_icons_raw->pSurface, 0,
			Target->rt_ui_3d_icons_raw_msaa->pSurface, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
	Target->phase_ui_3d_icons_postprocess();

	Device.mProject3DIcons = ui_3d_icon_project_saved;
	Device.mFullTransform3DIcons = ui_3d_icon_full_transform_saved;
	Target->u_setrt(RCache, Device.dwWidth, Device.dwHeight, HW.pBaseRT, nullptr, nullptr, HW.pBaseZB);
	Target->set_viewport_size(HW.get_context(CHW::IMM_CTX_ID), float(Device.dwWidth), float(Device.dwHeight));
	RCache.set_Z(FALSE);
	ui_3d_icon_atlas_active = false;
}

void CRender::render_forward()
{
	//******* Main render - second order geometry (the one, that doesn't support deffering)
	//.todo: should be done inside "combine" with estimation of of luminance, tone-mapping, etc.
	{
		// level
		//	Igor: we don't want to render old lods on next frame.
		GMBase.r_dsgraph_render_static(1); // normal level, secondary priority
		CParticlesAsync::Wait();
		particle_vertices::start(GMBase);
		if (GMBase.bus_mask_runs()) GMBase.r_dsgraph_bus_keep_forward();
		GMBase.r_dsgraph_render_dynamic(1);
		GMBase.fade_render(); // faded-portals
		GMBase.r_dsgraph_render_sorted(false); // strict-sorted geoms
		if (GMBase.bus_mask_runs()) GMBase.r_dsgraph_render_bus_forward();
		//g_pGamePersistent->Environment().RenderLast(); // rain/thunder-bolts

		// Item and camera attachment UI draws before the sorted HUD so nearer glass and the post chain cover it
		if (g_hud)
		{
			PROF_EVENT("render_hud", PROF_CAT(Rendering));
			if (g_hud->RenderActiveItemUIQuery())
				GMBase.r_dsgraph_render_hud_ui();
			if (g_hud->RenderCamAttachedUIQuery())
				GMBase.r_dsgraph_render_cam_ui();
		}

		GMBase.r_dsgraph_render_sorted_hud();
	}
}

// Redotix99: for 3D Shader Based Scopes
void CRender::render_Reticle()
{
	VERIFY(0 == GMBase.RGraph.mapHUDSorted.Distort.size() + GMBase.RGraph.mapStaticSorted.Distort.size() + GMBase.RGraph.mapDynamicSorted.Distort.size());

	GMBase.r_dsgraph_render_ScopeSorted();
}

void CRender::RenderToTarget(RRT target)
{
	PIX_EVENT(render_to_target);
	ref_rt* RT = nullptr;

	switch (target)
	{
	case rtPDA:
		RT = &Target->rt_ui_pda;
		break;
	case rtSVP:
		RT = &Target->rt_secondVP;
		break;
	default:
		Debug.fatal(DEBUG_INFO, "None or wrong Target specified: %i", target);
		break;
	}

	ID3DTexture2D* pBuffer = nullptr;
	HW.m_pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*)&pBuffer);
	HW.get_context(CHW::IMM_CTX_ID)->CopyResource((*RT)->pSurface, pBuffer);
	pBuffer->Release();
}

u32 CRender::ScopeBegin(LPCWSTR name)
{
	return ps_r__gpu_timeline ? gpu_timeline::scope_begin(name) : gpu_timeline::no_scope;
}

void CRender::ScopeEnd(u32 scope)
{
	if (scope != gpu_timeline::no_scope)
		gpu_timeline::scope_end(scope);
}
