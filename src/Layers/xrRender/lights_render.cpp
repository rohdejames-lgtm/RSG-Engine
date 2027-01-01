#include "stdafx.h"
#include "../../xrEngine/xr_object.h"
#include "FBasicVisual.h"
#include "SkeletonCustom.h"
#if RENDER == R_R4
#include "../../xrEngine/Fmesh.h"
#include "../xrRenderPC_R4/r4_light_shadows.h"
#include "../xrRenderPC_R4/r4_lamps_ahead.h"
#include "du_cone.h"
#include "du_sphere_part.h"
#endif

extern int ps_r2_shadow_omnipart_vischeck;
extern int ps_r2_mt_lamp_casters;
#if RENDER == R_R4
extern int ps_r2_lamp_skip_offscreen;
extern int ps_r2_lamp_casters_in_view;
extern int ps_r2_lamp_caster_lists;
extern int ps_r2_lamp_skin_once;
extern int ps_r2_lamp_atlas_group;
#endif

static constexpr u32 StaticCacheWarmupFrames = 32;

namespace
{
void swap_static_graph(CDSGraphManager& first, CDSGraphManager& second)
{
	std::swap(first.RGraph.mapStaticPasses, second.RGraph.mapStaticPasses);
	std::swap(first.RGraph.mapStaticSorted, second.RGraph.mapStaticSorted);
}

class ScopedStaticGraphTransfer
{
public:
	ScopedStaticGraphTransfer(CDSGraphManager& cache, CDSGraphManager& context, bool enabled)
		: m_cache(cache), m_context(context), m_enabled(enabled)
	{
		if (m_enabled)
			swap_static_graph(m_cache, m_context);
	}

	~ScopedStaticGraphTransfer()
	{
		if (m_enabled)
			swap_static_graph(m_cache, m_context);
	}

	ScopedStaticGraphTransfer(const ScopedStaticGraphTransfer&) = delete;
	ScopedStaticGraphTransfer& operator=(const ScopedStaticGraphTransfer&) = delete;

private:
	CDSGraphManager& m_cache;
	CDSGraphManager& m_context;
	bool m_enabled;
};

#if RENDER == R_R4
// True when no pixel of the picture can come from this light: accum_spot() lights only what its volume mesh covers
// (draw_volume), and here every vertex of that mesh is beyond one side of the view, or behind the camera
bool light_volume_offscreen(const light& L, const CFrustum& view)
{
	// These reach beyond the volume or are drawn with another projection
	if (L.flags.bHudMode || ps_r2_ls_flags.test(R2FLAG_GI) ||
		(L.flags.bVolumetric && ps_r2_ls_flags.test(R2FLAG_VOLUMETRIC_LIGHTS)))
		return false;

	const Fvector* vertices;
	u32 count;
	switch (L.flags.type)
	{
	case IRender_Light::SPOT:
		vertices = du_cone_vertices;
		count = DU_CONE_NUMVERTEX;
		break;
	case IRender_Light::OMNIPART:
		vertices = du_sphere_part_vertices;
		count = DU_SPHERE_PART_NUMVERTEX;
		break;
	default:
		return false;
	}

	// Room for jitter and rounding: the sides of the view go through the camera, so it grows with the distance
	const float margin = 0.1f + 0.01f * (Device.vCameraPosition.distance_to(L.position) + 2.f * L.range);
	const Fmatrix& M = L.m_xform;
	const auto all_beyond = [&](const Fvector& n, float d)
	{
		// The plane in the space of the mesh
		const Fvector local = { n.dotproduct(M.i), n.dotproduct(M.j), n.dotproduct(M.k) };
		const float local_d = n.dotproduct(M.c) + d;
		for (u32 i = 0; i < count; ++i)
			if (local.dotproduct(vertices[i]) + local_d <= margin)
				return false;
		return true;
	};

	// ViewBase: left, right, top, bottom, far; outside is positive
	for (u32 i = 0; i < 4; ++i)
		if (all_beyond(view.planes[i].n, view.planes[i].d))
			return true;

	Fvector back;
	back.invert(Device.vCameraDirection);
	return all_beyond(back, -back.dotproduct(Device.vCameraPosition));
}

// What the lamp lights is seen only inside the view, its beam (volumetric) too: that is sampled along the rays of the camera
void begin_lamp_view(LampView& lamp, const light& L, const CFrustum& view)
{
	lamp.culled = false;
	// Lamps of the hands are drawn with another projection
	lamp.on = ps_r2_lamp_casters_in_view && !L.flags.bHudMode && !ps_r2_ls_flags.test(R2FLAG_GI) && view.p_count >= 4;
	if (!lamp.on)
		return;
	lamp.light = L.position;
	lamp.reach = 2.f * L.range; // the corners of the widest cone
	for (u32 i = 0; i < 4; ++i)
	{
		lamp.n[i] = view.planes[i].n;
		lamp.d[i] = view.planes[i].d;
	}
	lamp.n[4].invert(Device.vCameraDirection);
	lamp.d[4] = -lamp.n[4].dotproduct(Device.vCameraPosition);
}

// For r2_lamp_caster_lists: how far the shadow of a body may be off in the map of this lamp
void begin_lamp_caster_lod(LampCasterLod& lod, const light& L, bool decorative)
{
	lod.lists = lod.once = false;
	// Lamps of the hands are drawn with another projection
	if (!ps_r2_lamp_caster_lists || decorative || L.flags.bHudMode || L.flags.bOrtho)
		return;
	const float cot = L.X.S.project._22; // of half the opening
	if (!(cot > 0.01f))
		return;
	// The depth of a point in the view of the lamp
	const Fmatrix& view = L.X.S.view;
	lod.axis.set(view._13, view._23, view._33);
	lod.axis_d = view._43;
	lod.texel = 2.f / (cot * float(L.X.S.size));
	// The lamp compares depth * r2_ls_depth_scale + r2_ls_depth_bias; the depth of the map is _33 + _43 / distance
	const float shift = -(ps_r2_ls_depth_bias + ps_r2_ls_depth_scale - 1.f);
	const float slope = -L.X.S.project._43;
	lod.bias = shift > 0.f && slope > EPS_S ? shift / slope : 0.f;
	lod.lists = true;
}
#endif

struct ShadowLightBatchEntry
{
	light* source;
	CDSGraphManagerPool::GraphContextID context_id;
	bool decorative;
	bool static_recorded = false;
	bool recorded = false; // by record_light
	bool casts = false; // record_light found something to draw
	bool grass_left = false; // its grass is still to be drawn, by the render thread
};
}

bool check_grass_shadow(light* L, CFrustum VB)
{
	// A zero cascade count also disables local-light grass shadows.
	if (ps_ssfx_grass_shadows.x < 1)
		return false;
	if (!psDeviceFlags2.test(rsGrassShadow) ||
		!ps_r2_ls_flags.test(R2FLAG_LIGHTS_DETAILS))
		return false;

	// Inside the range?
	if (L->vis.distance > ps_ssfx_grass_shadows.z)
		return false;

	// Is in view? L->vis.visible?
	u32 mask = 0xff;
	if (!VB.testSphere(L->position, L->range * 0.6f, mask))
		return false;

	return true;
}

// r2_lamp_body_count: a count only, nothing is drawn differently. For the idea "one draw for a whole body in the
// shadow maps of lamps": how many draws of skinned parts (bodies, weapons) go into those maps, and how many it
// would be with one draw for each body. Parts with the same matrix are one body; parts of an attachment have a
// matrix each, so the second number is rather too high. The log gets the mean of 120 frames.
extern int ps_r2_lamp_body_count;
static std::atomic<u32> lamp_body_parts{0}, lamp_bodies{0};

template <class Passes>
static void count_lamp_bodies(const Passes& passes)
{
	static thread_local xr_vector<const Fmatrix*> owners;
	owners.clear();
	for (const auto& pass : passes)
		for (const auto& packet : pass)
		{
			const u32 type = packet.item.pVisual->Type;
			if (type == MT_SKELETON_GEOMDEF_ST || type == MT_SKELETON_GEOMDEF_PM)
				owners.push_back(packet.item.pMatrix);
		}
	std::sort(owners.begin(), owners.end());
	lamp_body_parts += u32(owners.size());
	lamp_bodies += u32(std::unique(owners.begin(), owners.end()) - owners.begin());
}

void CRender::render_lights(CBackend& cmd_list, light_Package& LP)
{
	static u32 counted_from = 0;
	if (!ps_r2_lamp_body_count)
		counted_from = 0;
	else if (!counted_from || Device.dwFrame - counted_from >= 120)
	{
		const u32 frames = counted_from ? Device.dwFrame - counted_from : 0, parts = lamp_body_parts.exchange(0), bodies = lamp_bodies.exchange(0);
		if (frames)
			Msg("* r2_lamp_body_count: lamp shadow maps, a frame: %.1f draws of body parts, %.1f with one draw for each body", float(parts) / frames, float(bodies) / frames);
		counted_from = Device.dwFrame;
	}
	stats.ls_shadowed_in += (u32)LP.v_shadowed.size();
	stats.ls_unshadowed_point_in += (u32)LP.v_point.size();
	stats.ls_unshadowed_spot_in += (u32)LP.v_spot.size();
	stats.ls_shadowed_peak_in = _max(stats.ls_shadowed_peak_in, (u32)LP.v_shadowed.size());
	//////////////////////////////////////////////////////////////////////////

	{
#if defined(USE_DX10) || defined(USE_DX11)
		PIX_EVENT(SHADOWED_LIGHTS);
#endif
		{
#if defined(USE_DX10) || defined(USE_DX11)
			PIX_EVENT(PHASE_VIS_UPDATE);
#endif
			xr_vector<light*>& source = LP.v_shadowed;
			source.erase(std::remove_if(source.begin(), source.end(), [](light* L)
			{
				if(L->m_parent)
				{
					if (ps_r2_shadow_omnipart_vischeck)
					{
						L->vis_update();
					}
					else if(L->m_parent->omnipart[0] == L)
					{
						L->m_parent->vis_update();
						for (int f = 0; f < 6; f++)
						{
							L->m_parent->omnipart[f]->vis.pending = L->m_parent->vis.pending;
							L->m_parent->omnipart[f]->vis.visible = L->m_parent->vis.visible;
						}
					}
				}
				else
					L->vis_update();
				if (!L->vis.visible)
				{
					RImplementation.stats.ls_shadowed_invisible_skipped++;
					return true;
				}

				L->optimize_smap_size();

#if RENDER == R_R4
				// After the visibility test and the size, which both remember earlier frames
				if (ps_r2_lamp_skip_offscreen && light_volume_offscreen(*L, RImplementation.ViewBase))
				{
					RImplementation.stats.ls_shadowed_offscreen_skipped++;
					return true;
				}
#endif

				return false;
			}), source.end());
			stats.ls_shadowed_after_vis += (u32)source.size();
			stats.ls_shadowed_peak_after_vis = _max(stats.ls_shadowed_peak_after_vis, (u32)source.size());
		}

		{
#if defined(USE_DX10) || defined(USE_DX11)
			PIX_EVENT(PHASE_CALC_POOLS);
#endif
			xr_vector<light*>& source = LP.v_shadowed;
			static xr_vector<light*> refactored;
			refactored.clear();
			u32 total = (u32)source.size();

			for (u16 smap_ID = 0; refactored.size() != total; smap_ID++)
			{
				LP_smap_pool.initialize(o.smapsize);
				std::sort(source.begin(), source.end(), [](light* _1, light* _2) {return _1->X.S.size > _2->X.S.size; });
				source.erase(std::remove_if(source.begin(), source.end(), [smap_ID](light* L)
				{
					SMAP_Rect R;
					if (RImplementation.LP_smap_pool.push(R, L->X.S.size))
					{
						L->X.S.posX = R.min.x;
						L->X.S.posY = R.min.y;
						L->vis.smap_ID = smap_ID;
						refactored.push_back(L);
						return true;
					}
					return false;
				}), source.end());
			}

			std::reverse(refactored.begin(), refactored.end());
			LP.v_shadowed = refactored;
		}

#ifdef USE_DX11
		if (!LP.v_shadowed.empty())
			Target->rt_smap_depth->set_slice_read(0);
#endif

		//////////////////////////////////////////////////////////////////////////
		// sort lights by importance???
		// while (has_any_lights_that_cast_shadows) {
		//		if (has_point_shadowed)		->	generate point shadowmap
		//		if (has_spot_shadowed)		->	generate spot shadowmap
		//		switch-to-accumulator
		//		if (has_point_unshadowed)	-> 	accum point unshadowed
		//		if (has_spot_unshadowed)	-> 	accum spot unshadowed
		//		if (was_point_shadowed)		->	accum point shadowed
		//		if (was_spot_shadowed)		->	accum spot shadowed
		//	}
		//	if (left_some_lights_that_doesn't cast shadows)
		//		accumulate them
		static xr_vector<light*> L_spot_s;
		static constexpr u32 MaxLightBatchSize = CDSGraphManagerPool::WorkerContextCount;
		ShadowLightBatchEntry lights_queue[MaxLightBatchSize]{};
		u32 lights_count = 0;
		static xr_task_group light_calculate_tasks[MaxLightBatchSize];
		const bool parallel_calculation = o.mt_calculate && ps_r2_mt_calculate_lights;
#if RENDER == R_R4
		// Every light of a batch has its own context, and its place in the atlas is its own
		const bool record_ahead = o.mt_render && ps_r2_mt_lamp_casters;
#else
		const bool record_ahead = false;
#endif

		const auto calculate_light = [this](ShadowLightBatchEntry& entry)
		{
			light* L = entry.source;
			CDSGraphManager& dsgraph = DSGraphPool.get_context(entry.context_id);

			for (CObject* object : L->decor_object)
			{
				if (object && !object->getDestroy())
				{
					object->renderable_Render_safed(&dsgraph);
					entry.decorative = true;
				}
			}

			if (entry.decorative)
				return;

#if RENDER == R_R4
			begin_lamp_view(dsgraph.lamp_view, *L, ViewBase);
#endif
			dsgraph.traverse((CSector*)L->SpatialComponent->spatial.sector,
				L->X.S.frustum, L->position, L->X.S.combine);

			if (!entry.static_recorded && L->m_moving_frames < StaticCacheWarmupFrames)
			{
				L->GMLight.RGraph.clear_static<false>();
				dsgraph.r_dsgraph_capture_static();
				swap_static_graph(L->GMLight, dsgraph);
				L->m_moving_frames++;
			}

			dsgraph.r_dsgraph_capture_dynamic(L->ignore_object);
		};

		// Draws what was collected for the light into the command list of its context.
		// ahead: on a worker, which leaves everything that belongs to the render thread to it
		// grass_apart: with ahead, the grass can follow in a list of its own (draw_grass)
		const auto record_light = [this](ShadowLightBatchEntry& entry, bool ahead, bool grass_apart = false)
		{
			light* L = entry.source;
			CDSGraphManager& dsgraph = DSGraphPool.get_context(entry.context_id);
#if defined(USE_DX10) || defined(USE_DX11)
			PIX_EVENT_CTX(dsgraph.cmd_list, RENDER_SHADOWS);
#endif
			// A worker owns the cached queues until the atlas is joined.
			ScopedStaticGraphTransfer static_graph(L->GMLight, dsgraph, !entry.decorative && !entry.static_recorded);

			const bool bDeferred_Shadows = entry.static_recorded ||
				dsgraph.RGraph.mapStaticPasses[0][0].size() ||
				dsgraph.RGraph.mapDynamicPasses[0][0].size();
			const bool bForward_Shadows =
				dsgraph.RGraph.mapStaticPasses[1][0].size() ||
				dsgraph.RGraph.mapDynamicPasses[1][0].size() ||
				dsgraph.RGraph.mapStaticSorted.Sorted.size() ||
				dsgraph.RGraph.mapDynamicSorted.Sorted.size();

			const bool bGrassShadows = Details && Details->dtSlots && check_grass_shadow(L, ViewBase) &&
				L->flags.bShadow && !entry.decorative;
#if RENDER == R_R4
			// The ground of the paged world casts as static geometry does, which a decorative lamp does not draw.
			// Without this a lamp with nothing else around it is clipped below and lights nothing
			const bool bWorld_Shadows = !entry.decorative && has_world_casters(L);
			if (ahead && (bForward_Shadows || (bGrassShadows && !grass_apart) || !dsgraph.can_record_async()))
				return;
#else
			constexpr bool bWorld_Shadows = false;
#endif
			entry.recorded = true;
#if RENDER == R_R2
			entry.casts = bDeferred_Shadows || bForward_Shadows || bGrassShadows;
#else
			entry.casts = bDeferred_Shadows || bForward_Shadows || bWorld_Shadows;
#endif
			if (!entry.casts)
			{
				// It lights something all the same: what was left out only throws no shadow into the picture
				entry.casts = dsgraph.lamp_view.culled;
				// The grass has a shadow of its own, which the picture may still show
				if (!entry.casts || !bGrassShadows)
					return;
			}

			if (!entry.static_recorded || !dsgraph.RGraph.mapDynamicPasses[0][0].empty() ||
				bGrassShadows || bForward_Shadows || bWorld_Shadows)
			{
				Target->phase_smap_spot(dsgraph.cmd_list, L);
				dsgraph.cmd_list.set_xform_world(Fidentity);
				dsgraph.cmd_list.set_xform_view(L->X.S.view);
				dsgraph.cmd_list.set_xform_project(L->X.S.project);
				if (!entry.static_recorded)
					dsgraph.r_dsgraph_render_lamp_static();
#if RENDER == R_R4
				// Not part of the cached static queues: drawn for every map
				if (bWorld_Shadows)
					render_world_casters(dsgraph.cmd_list, L->X.S.frustum, L);
				begin_lamp_caster_lod(dsgraph.lamp_lod, *L, entry.decorative);
				// Only the lists of r2_mt_lamps_ahead (grass_apart), and no lamp of the hands
				dsgraph.lamp_lod.once = grass_apart && ps_r2_lamp_skin_once && !L->flags.bHudMode;
#endif
				if (ps_r2_lamp_body_count)
					count_lamp_bodies(dsgraph.RGraph.mapDynamicPasses[0]);
				dsgraph.r_dsgraph_render_dynamic(0, true);
				dsgraph.lamp_lod.lists = dsgraph.lamp_lod.once = false;

				if (bGrassShadows && ahead)
					entry.grass_left = true;
				else if (bGrassShadows)
					Details->Render(dsgraph.cmd_list, dsgraph.get_phase(), -1.f, L, &dsgraph);
			}

			L->X.S.transluent = bForward_Shadows;
			if (bForward_Shadows)
			{
				Target->phase_smap_spot_tsh(dsgraph.cmd_list, L);
				dsgraph.r_dsgraph_render_static(1, false);
				dsgraph.r_dsgraph_render_dynamic(1, true);
				dsgraph.r_dsgraph_render_sorted();
			}
		};

		const auto flush_lights =
			[this, &lights_queue, &lights_count, parallel_calculation, record_ahead, &calculate_light, &record_light]()
		{
			if (!lights_count)
				return;

			if (parallel_calculation && lights_count > 1)
			{
				for (u32 batch_index = 0; batch_index < lights_count; ++batch_index)
				{
					ShadowLightBatchEntry* entry = &lights_queue[batch_index];
					light_calculate_tasks[batch_index].run([=]()
					{
						calculate_light(*entry);
						if (record_ahead)
							record_light(*entry, true);
					});
				}
			}
			else
			{
				for (u32 batch_index = 0; batch_index < lights_count; ++batch_index)
					calculate_light(lights_queue[batch_index]);
			}

			for (u32 batch_index = 0; batch_index < lights_count; ++batch_index)
			{
				if (parallel_calculation && lights_count > 1)
					light_calculate_tasks[batch_index].wait();

				ShadowLightBatchEntry& entry = lights_queue[batch_index];
				light* L = entry.source;
				CDSGraphManager& dsgraph = DSGraphPool.get_context(entry.context_id);

				if (!entry.recorded)
					record_light(entry, false);
				if (entry.casts)
				{
					stats.s_merged++;
					L_spot_s.push_back(L);
				}
				else if (L->flags.bVolumetric && ps_r2_ls_flags.test(R2FLAG_VOLUMETRIC_LIGHTS))
				{
					L_spot_s.push_back(L);
				}
				else
				{
					stats.s_finalclip++;
				}

#if RENDER == R_R4
				// Preserve the backend and its recording across lights in this atlas.
				dsgraph.clear_scene();
#else
				DSGraphPool.release_context(entry.context_id);
#endif
			}

			lights_count = 0;
		};

		// Lights the scene with the lamps of one atlas
		const auto light_spots = [this, &cmd_list]()
		{
			// The shadow pass replaced the immediate pipeline state.
			cmd_list.Invalidate();
#if RENDER == R_R4
			cmd_list.set_xform_world(Fidentity);
			cmd_list.set_xform_view(Device.mView);
			cmd_list.set_xform_project(Device.mProject);
			rmNormal(cmd_list);
#endif
			//		if (was_spot_shadowed)		->	accum spot shadowed
			if (!L_spot_s.empty())
			{
				PROF_EVENT("ACCUM_SPOT", PROF_CAT(Rendering));
#if defined(USE_DX10) || defined(USE_DX11)
				PIX_EVENT(SPOT_LIGHTS_ACCUM_SH);
#endif
				stats.ls_shadowed_rendered += (u32)L_spot_s.size();
				for (light* L : L_spot_s)
				{
					Target->accum_spot(cmd_list, L);
					render_indirect(cmd_list, L);
					if (L->flags.bVolumetric && RImplementation.o.advancedpp && ps_r2_ls_flags.is(R2FLAG_VOLUMETRIC_LIGHTS))
					{
#if defined(USE_DX10) || defined(USE_DX11)
						PIX_EVENT(ACCUM_VOLUMETRIC);
#endif
#ifdef USE_DX11
						float w = float(Device.dwWidth);
						float h = float(Device.dwHeight);

						if (RImplementation.o.ssfx_volumetric)
							Target->set_viewport_size(HW.get_context(CHW::IMM_CTX_ID), w / RImplementation.o.volsize, h / RImplementation.o.volsize);
#endif

						if (ps_pfx_volumetric_mode == 1)
							Target->accum_volumetric_lv(cmd_list, L);
						else
							Target->accum_volumetric(cmd_list, L);

#ifdef USE_DX11
						// Restore resolution
						if (RImplementation.o.ssfx_volumetric)
							Target->set_viewport_size(HW.get_context(CHW::IMM_CTX_ID), w, h);
#endif
					}
				}

				L_spot_s.clear();
			}
		};

#if RENDER == R_R4
		// GI makes lights of its own while it lights, which move in the tree the workers search
		if (ps_r2_mt_lamps_ahead && parallel_calculation && o.mt_render && LP.v_shadowed.size() > 1 &&
			!ps_r2_ls_flags.test(R2FLAG_GI))
		{
			static LampsAhead::Line lamps;
			lamps.clear();
			for (auto it = LP.v_shadowed.rbegin(); it != LP.v_shadowed.rend(); ++it)
				lamps.emplace_back().source = *it;
			LP.v_shadowed.clear();

			const auto draw_lamp = [this, &calculate_light, &record_light](LampsAhead::Lamp& lamp, CDSGraphManagerPool::GraphContextID id, bool ahead)
			{
				ShadowLightBatchEntry entry{ lamp.source, id, false };
				CDSGraphManager& dsgraph = DSGraphPool.get_context(id);
				if (ahead)
					calculate_light(entry);
				else
				{
					// Collected by the recorder that left the lamp to the render thread
					light* L = lamp.source;
					entry.decorative = lamp.decorative;
					// The grass asks the graph whether the lamp reaches the outdoor sector
					if (!entry.decorative)
						dsgraph.traverse((CSector*)L->SpatialComponent->spatial.sector, L->X.S.frustum, L->position, L->X.S.combine);
					dsgraph.swap_casters(*lamp.casters);
					lamp.casters.reset();
				}
				record_light(entry, ahead, true);
				if (!entry.recorded)
				{
					lamp.decorative = entry.decorative;
					lamp.casters = std::make_unique<CDSGraphManager::Casters>();
					dsgraph.swap_casters(*lamp.casters);
				}
				lamp.casts = entry.casts;
				lamp.grass_left = entry.grass_left;
				return entry.recorded;
			};

			const auto draw_grass = [this](light* L, CDSGraphManager& dsgraph)
			{
				// The grass asks the graph whether the lamp reaches the outdoor sector
				dsgraph.traverse((CSector*)L->SpatialComponent->spatial.sector, L->X.S.frustum, L->position, L->X.S.combine);
				Target->phase_smap_spot(dsgraph.cmd_list, L);
				dsgraph.cmd_list.set_xform_world(Fidentity);
				dsgraph.cmd_list.set_xform_view(L->X.S.view);
				dsgraph.cmd_list.set_xform_project(L->X.S.project);
				Details->Render(dsgraph.cmd_list, dsgraph.get_phase(), -1.f, L, &dsgraph);
			};

			// r2_lamp_atlas_group: the shadow maps of up to three atlases are drawn, each into a layer of its own of
			// the shadow texture, and then the scene is lit with them in the old order. With the sun's own textures
			// (ssfx_core) the lamps have all layers for themselves. 1 = one atlas, then its light, as before.
			const u32 max_group = light::DirectionalDataCount;
			u32 group = u32(clampr(ps_r2_lamp_atlas_group, 1, int(max_group)));
			if (!o.ssfx_core || !o.support_rt_arrays || Target->rt_smap_depth->n_slices < group)
				group = 1;
			lamp_atlas_group = group; // read by the threads that record, from start() to finish()

			LampsAhead ahead(*this, lamps);
			ahead.start(draw_lamp);
			const u32 total = u32(lamps.size());
			for (u32 first = 0; first < total;)
			{
				// The atlases of this round: where each ends in the line, and its layer. No layer twice in a round
				u32 ends[max_group], layers[max_group], atlases = 0, next = first;
				while (next < total && atlases < group)
				{
					const u16 sid = lamps[next].source->vis.smap_ID;
					const u32 layer = lamp_atlas_layer(sid);
					bool taken = false;
					for (u32 a = 0; a < atlases; ++a)
						taken |= layers[a] == layer;
					if (taken)
						break;
					for (++next; next < total && lamps[next].source->vis.smap_ID == sid; ++next) {}
					layers[atlases] = layer;
					ends[atlases++] = next;
				}

				{
					PIX_EVENT(GENERATE_SHMAPS);
					Target->phase_smap_spot_clear(cmd_list, layers, atlases);
					for (u32 a = 0, begin = first; a < atlases; begin = ends[a++])
					{
						stats.s_used++;
						ahead.play(begin, ends[a] - begin, draw_lamp, draw_grass);
					}
				}
				for (u32 a = 0, begin = first; a < atlases; begin = ends[a++])
				{
					for (u32 i = begin; i < ends[a]; ++i)
					{
						light* L = lamps[i].source;
						if (lamps[i].casts)
							stats.s_merged++;
						else if (!(L->flags.bVolumetric && ps_r2_ls_flags.test(R2FLAG_VOLUMETRIC_LIGHTS)))
						{
							stats.s_finalclip++;
							continue;
						}
						L_spot_s.push_back(L);
					}
					// light_spots() binds its textures anew, so it reads this layer. After the last atlas the layer
					// stays: whoever reads the texture later finds the last atlas there, as before
					if (group > 1)
						Target->rt_smap_depth->set_slice_read(int(layers[a]));
					light_spots();
				}
				first = next;
			}
			ahead.finish();
			lamp_atlas_group = 1;
		}

		LocalShadowAtlas atlas(*this);
#endif
		while (!LP.v_shadowed.empty())
		{
			// if (has_spot_shadowed)
			stats.s_used++;
			{
#if defined(USE_DX10) || defined(USE_DX11)
				PIX_EVENT(GENERATE_SHMAPS);
#endif
				// generate spot shadowmap
				Target->phase_smap_spot_clear(cmd_list);
				xr_vector<light*>& source = LP.v_shadowed;
				const u16 sid = source.back()->vis.smap_ID;
#if RENDER == R_R4
				atlas.begin(source, parallel_calculation, StaticCacheWarmupFrames);
				const u32 batch_size = atlas.batch_size();
#else
				const u32 batch_size = parallel_calculation ? MaxLightBatchSize : 1;
#endif
				while (!source.empty() && source.back()->vis.smap_ID == sid)
				{
					light* L = source.back();

					const u32 batch_index = lights_count;
					VERIFY(batch_index < MaxLightBatchSize);
#if RENDER == R_R4
					const auto context_id = atlas.capture_context(batch_index);
					const bool static_recorded = atlas.take_static(L);
#else
					const bool static_recorded = false;
					const CDSGraphManagerPool::GraphContextID context_id = DSGraphPool.allocate_context(
						u32(0), u32(STYPE_RENDERABLE + STYPE_RENDERABLESHADOW),
						{ true, false, false, false, true, false, false }, PHASE_SMAP);
					if (context_id == CDSGraphManagerPool::ContextInvalid)
					{
						VERIFY(lights_count != 0);
						flush_lights();
						continue;
					}
#endif
					source.pop_back();
					++lights_count;
					lights_queue[batch_index] = { L, context_id, false, static_recorded };

					if (lights_count == batch_size)
						flush_lights();
				}

				flush_lights();
#if RENDER == R_R4
				atlas.finish();
#endif
			}
			light_spots();
		}
	}

	{
#if defined(USE_DX10) || defined(USE_DX11)
		PIX_EVENT(UNSHADOWED_LIGHTS);
#else
        PROF_EVENT("UNSHADOWED_LIGHTS");
#endif
		{
#if defined(USE_DX10) || defined(USE_DX11)
			PIX_EVENT(POINT_LIGHTS_ACCUM_UNSH);
#endif
			// Point lighting (unshadowed, if left)
			if (!LP.v_point.empty())
			{
				for (light* L : LP.v_point)
				{
					L->vis_update();
					if (!L->vis.visible)
						continue;

					Target->accum_point(cmd_list, L);
					++stats.ls_unshadowed_point_rendered;
					render_indirect(cmd_list, L);
				}
				LP.v_point.clear();
			}
		}
		{
#if defined(USE_DX10) || defined(USE_DX11)
			PIX_EVENT(SPOT_LIGHTS_ACCUM_UNSH);
#endif
			// Spot lighting (unshadowed, if left)
			if (!LP.v_spot.empty())
			{
				for (light* L : LP.v_spot)
				{
					L->vis_update();
					if (!L->vis.visible)
						continue;

					Target->accum_spot(cmd_list, L);
					++stats.ls_unshadowed_spot_rendered;
					render_indirect(cmd_list, L);
				}
				LP.v_spot.clear();
			}
		}
	}


}

void CRender::render_indirect(CBackend& cmd_list, light* L)
{
	if (!ps_r2_ls_flags.test(R2FLAG_GI)) return;

	light LIGEN;
	LIGEN.set_type(IRender_Light::REFLECTED);
	LIGEN.set_shadow(false);
	LIGEN.set_cone(PI_DIV_2 * 2.f);

	xr_vector<light_indirect>& Lvec = L->indirect;
	if (Lvec.empty()) return;
	float LE = L->color.intensity();
	for (u32 it = 0; it < Lvec.size(); it++)
	{
		light_indirect& LI = Lvec[it];

		// energy and color
		float LIE = LE * LI.E;
		if (LIE < ps_r2_GI_clip) continue;
		Fvector T;
		T.set(L->color.r, L->color.g, L->color.b).mul(LI.E);
		LIGEN.set_color(T.x, T.y, T.z);

		// geometric
		Fvector L_up, L_right;
		L_up.set(0, 1, 0);
		if (_abs(L_up.dotproduct(LI.D)) > .99f) L_up.set(0, 0, 1);
		L_right.crossproduct(L_up, LI.D).normalize();
		LIGEN.SpatialComponent->spatial.sector = LI.S;
		LIGEN.set_position(LI.P);
		LIGEN.set_rotation(LI.D, L_right);

		// range
		// dist^2 / range^2 = A - has infinity number of solutions
		// approximate energy by linear fallof Emax / (1 + x) = Emin
		float Emax = LIE;
		float Emin = 1.f / 255.f;
		float x = (Emax - Emin) / Emin;
		if (x < 0.1f) continue;
		LIGEN.set_range(x);

		Target->accum_reflected(cmd_list, &LIGEN);
	}
}
