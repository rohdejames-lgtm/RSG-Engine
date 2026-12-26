#include "stdafx.h"
#include "dxRainRender.h"
#include "../../xrEngine/iGame_persistent.h"
#include "../../xrEngine/environment.h"

#include "../../xrEngine/Rain.h"
#ifdef USE_DX11
#include "ClaimedJobs.h"
#include "DirectVertices.h"
#endif

//	Warning: duplicated in rain.cpp
static const int max_desired_items = 2500;
static const float source_radius = 15;//12.5f;
static const float source_offset = 20.f; // 40
static const float max_distance = source_offset * 1.5f; //1.25f;
static const float sink_offset = -(max_distance - source_offset);
static const float drop_length = 5.f;
static const float drop_width = 0.30f;
static const float drop_angle = 3.0f;
static const float drop_max_angle = deg2rad(35.f); //10
static const float drop_max_wind_vel = 20.0f;
static const float drop_speed_min = 40.f;
static const float drop_speed_max = 80.f;

const int max_particles = 1000;
const int particles_cache = 400;
const float particles_time = .3f;

xr_atomic_u32 current_items;
extern float r_rain_exp;
extern float r_rain_k;

// How the falling drops look in this frame
struct DropLook
{
	u32 desired = 0; // drops the weather asks for
	u32 limit = 0; // so many are drawn at most
	float length;
	float width;
	u32 color;
	Fvector eye;
	CFrustum view;
};

// The drops in view, four vertices each. verts may be memory that is slow to read. Returns the end of what was written
template <typename Item>
static FVF::LIT* write_drops(FVF::LIT* verts, const Item* items, u32 count, const DropLook& look)
{
	static const Fvector2 UV[2][4] = {
		{{0, 1}, {0, 0}, {1, 1}, {1, 0}},
		{{1, 0}, {1, 1}, {0, 0}, {0, 1}}
	};
	const Fvector& vEye = look.eye;
	u32 rendered_items = 0;
	for (u32 n = 0; n < count; ++n)
	{
		// Build line
		const Item& one = items[n];
		const Fvector& pos_head = one.P;
		Fvector pos_trail;
		pos_trail.mad(pos_head, one.D, -look.length);

		// Culling
		Fvector sC, lineD;
		float sR;
		sC.sub(pos_head, pos_trail);
		lineD.normalize(sC);
		sC.mul(.5f);
		sR = sC.magnitude();
		sC.add(pos_trail);
		if (!look.view.testSphere_dirty(sC, sR)) continue;

		// Everything OK - build vertices
		Fvector P, lineTop, camDir;
		camDir.sub(sC, vEye);
		camDir.normalize();
		lineTop.crossproduct(camDir, lineD);
		const float w = look.width;
		const u32 s = one.uv_set;
		P.mad(pos_trail, lineTop, -w);
		verts->set(P, look.color, UV[s][0].x, UV[s][0].y);
		verts++;
		P.mad(pos_trail, lineTop, w);
		verts->set(P, look.color, UV[s][1].x, UV[s][1].y);
		verts++;
		P.mad(pos_head, lineTop, -w);
		verts->set(P, look.color, UV[s][2].x, UV[s][2].y);
		verts++;
		P.mad(pos_head, lineTop, w);
		verts->set(P, look.color, UV[s][3].x, UV[s][3].y);
		verts++;

		if (++rendered_items >= look.limit)
			break;
	}
	return verts;
}

// False: no rain to draw
static bool drop_look(DropLook& look, u32 items)
{
	const CEnvDescriptor& weather = *g_pGamePersistent->Environment().CurrentEnv;
	float factor = weather.rain_density;
	if (factor < EPS_L) return false;
	factor = _powf(factor, r_rain_exp);

	look.length = drop_length;
	look.width = drop_width;
	int rain_max_particles = max_desired_items;
#if defined(USE_DX11)
	// SSS Rain shader is available
	if (RImplementation.o.ssfx_rain)
	{
		look.length = ps_ssfx_rain_1.x;
		look.width = ps_ssfx_rain_1.y;
		rain_max_particles = ps_ssfx_rain_drops_setup.x;
	}
#endif
	look.desired = iFloor(0.01f * (1.f + factor * r_rain_k) * float(rain_max_particles));
	look.limit = _min(look.desired, items);
	if (!look.limit)
		return false;

	const float factor_visual = factor / 2.f + .5f;
	look.length *= factor_visual;
	const Fvector3& color = weather.rain_color;
	look.color = color_rgba_f(color.x, color.y, color.z, factor_visual);
	look.eye = Device.vCameraPosition;
	look.view = ::Render->ViewBase;
	return true;
}

#ifdef USE_DX11
extern int ps_r2_mt_rain;

// r2_mt_rain: a worker writes the drops into their own buffer while the render thread draws the scene
static struct
{
	DirectVertices buffer;
	ClaimedJobs job;
	xr_task_group task;
	DropLook look;
	FVF::LIT* verts = nullptr;
	u32 written = 0; // vertices
	bool active = false;
} ahead;

constexpr u32 MinDropsAhead = 256; // fewer are written faster than handed out

template <typename Item>
static void write_ahead(const Item* items, u32 count)
{
	PROF_EVENT("Rain: write drops", PROF_CAT(VFX));
	ahead.written = u32(write_drops(ahead.verts, items, count, ahead.look) - ahead.verts);
}

// The drops stay as they are until the next frame moves them
void dxRainRender::Start(CEffect_Rain& owner)
{
	Finish();
	const u32 count = u32(owner.items.size());
	if (!ps_r2_mt_rain || !drop_look(ahead.look, count) || ahead.look.limit < MinDropsAhead)
		return;
	ahead.verts = ahead.buffer.map(ahead.look.limit * 4);
	if (!ahead.verts)
		return;
	ahead.active = true;
	ahead.job.reset(1);
	ahead.task.run([items = owner.items.data(), count, caller = GetCurrentThreadId()]
	{
		if (caller != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
		ahead.job.work([=](u32) { write_ahead(items, count); });
	});
}

void dxRainRender::Finish()
{
	if (!ahead.active)
		return;
	ahead.task.wait();
	ahead.buffer.unmap();
	ahead.active = false;
}
#endif

dxRainRender::dxRainRender()
{
	current_items = 0;

	IReader* F = FS.r_open("$game_meshes$", "dm\\rain.dm");
	VERIFY3(F, "Can't open file.", "dm\\rain.dm");

	DM_Drop = ::RImplementation.model_CreateDM(F);

	//
	SH_Rain.create("effects\\rain", "fx\\fx_rain");
	hGeom_Rain.create(FVF::F_LIT, dxRenderDeviceRender::Instance().Vertex.Buffer(), dxRenderDeviceRender::Instance().QuadIB);
	hGeom_Drops.create(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1, dxRenderDeviceRender::Instance().Vertex.Buffer(), dxRenderDeviceRender::Instance().Index.Buffer());

#if defined(USE_DX11)
	if (RImplementation.o.ssfx_rain)
		SH_Splash.create("effects\\rain_splash", "fx\\fx_rain");
#endif

	FS.r_close(F);
}

dxRainRender::~dxRainRender()
{
#ifdef USE_DX11
	Finish();
	ahead.buffer.release();
#endif
	::RImplementation.model_Delete(DM_Drop);
}

void dxRainRender::Copy(IRainRender& _in)
{
	*this = *(dxRainRender*)&_in;
}

void dxRainRender::Render(CEffect_Rain& owner)
{
	DropLook look;
	if (!drop_look(look, u32(owner.items.size())))
		return;
	const u32 u_rain_color = look.color;
	ref_shader& _splash_SH = DM_Drop->shader;
	static shared_str s_shader_setup = "ssfx_rain_setup";
#if defined(USE_DX11)
	if (RImplementation.o.ssfx_rain)
		_splash_SH = SH_Splash;
#endif

	// Get to the desired items
	u32 local_current = current_items.load(std::memory_order_relaxed);
	if (local_current < look.desired)
	{
		u32 delta = look.desired - local_current;
		current_items.fetch_add(delta, std::memory_order_relaxed);
	}	

	u32 vOffset = 0, vCount;
	ref_geom* geom = &hGeom_Rain;
#ifdef USE_DX11
	if (ahead.active)
	{
		if (ahead.job.claim(0)) // not begun by a worker yet
		{
			write_ahead(owner.items.data(), u32(owner.items.size()));
			ahead.job.finish(0);
		}
		else
			ahead.job.wait(0);
		ahead.buffer.unmap();
		vCount = ahead.written;
		geom = &ahead.buffer.geom();
	}
	else
#endif
	{
		FVF::LIT* verts = (FVF::LIT *)dxRenderDeviceRender::Instance().Vertex.Lock(look.limit * 4, hGeom_Rain->vb_stride, vOffset);
		vCount = u32(write_drops(verts, owner.items.data(), u32(owner.items.size()), look) - verts);
		dxRenderDeviceRender::Instance().Vertex.Unlock(vCount, hGeom_Rain->vb_stride);
	}

	// Render if needed
	if (vCount)
	{
		//HW.pDevice->SetRenderState	(D3DRS_CULLMODE,D3DCULL_NONE);
		RCache.set_CullMode(CULL_NONE);
		RCache.set_xform_world(Fidentity);
		RCache.set_Shader(SH_Rain);
		RCache.set_Geometry(*geom);
		RCache.Render(D3DPT_TRIANGLELIST, vOffset, 0, vCount, 0, vCount / 2);
		//HW.pDevice->SetRenderState	(D3DRS_CULLMODE,D3DCULL_CCW);
		RCache.set_CullMode(CULL_CCW);
		RCache.set_c(s_shader_setup, ps_ssfx_rain_2); // Alpha, Brigthness, Refraction, Reflection
	}

	// Particles
	CEffect_Rain::Particle* P = owner.particle_active;
	if (0 == P) return;

	{
		float dt = Device.fTimeDelta;
		_IndexStream& _IS = dxRenderDeviceRender::Instance().Index;
		RCache.set_Shader(_splash_SH);
		RCache.set_c(s_shader_setup, ps_ssfx_rain_3); // Alpha, Refraction

		Fmatrix mXform, mScale;
		int pcount = 0;
		u32 v_offset, i_offset;
		u32 vCount_Lock = particles_cache * DM_Drop->number_vertices;
		u32 iCount_Lock = particles_cache * DM_Drop->number_indices;
		IRender_DetailModel::fvfVertexOut* v_ptr = (IRender_DetailModel::fvfVertexOut*)dxRenderDeviceRender::Instance().Vertex.Lock(vCount_Lock,
		                                                                                                  hGeom_Drops->
		                                                                                                  vb_stride,
		                                                                                                  v_offset);
		u16* i_ptr = _IS.Lock(iCount_Lock, i_offset);
		while (P)
		{
			CEffect_Rain::Particle* next = P->next;

			// Update
			// P can be zero sometimes and it crashes
			P->time -= dt;
			if (P->time < 0)
			{
				owner.p_free(P);
				P = next;
				continue;
			}

			// Render
			if (::Render->ViewBase.testSphere_dirty(P->bounds.P, P->bounds.R))
			{
				// Build matrix
				float scale = P->time / particles_time;
				mScale.scale(scale, scale, scale);
				mXform.mul_43(P->mXForm, mScale);

				// XForm verts
				DM_Drop->transfer(mXform, v_ptr, u_rain_color, i_ptr, pcount * DM_Drop->number_vertices);
				v_ptr += DM_Drop->number_vertices;
				i_ptr += DM_Drop->number_indices;
				pcount ++;

				if (pcount >= particles_cache)
				{
					// flush
					u32 dwNumPrimitives = iCount_Lock / 3;
					dxRenderDeviceRender::Instance().Vertex.Unlock(vCount_Lock, hGeom_Drops->vb_stride);
					_IS.Unlock(iCount_Lock);
					RCache.set_Geometry(hGeom_Drops);
					RCache.Render(D3DPT_TRIANGLELIST, v_offset, 0, vCount_Lock, i_offset, dwNumPrimitives);

					v_ptr = (IRender_DetailModel::fvfVertexOut*)dxRenderDeviceRender::Instance().Vertex.Lock(vCount_Lock, hGeom_Drops->vb_stride,
					                                                               v_offset);
					i_ptr = _IS.Lock(iCount_Lock, i_offset);

					pcount = 0;
				}
			}

			P = next;
		}

		// Flush if needed
		vCount_Lock = pcount * DM_Drop->number_vertices;
		iCount_Lock = pcount * DM_Drop->number_indices;
		u32 dwNumPrimitives = iCount_Lock / 3;
		dxRenderDeviceRender::Instance().Vertex.Unlock(vCount_Lock, hGeom_Drops->vb_stride);
		_IS.Unlock(iCount_Lock);
		if (pcount)
		{
			RCache.set_Geometry(hGeom_Drops);
			RCache.Render(D3DPT_TRIANGLELIST, v_offset, 0, vCount_Lock, i_offset, dwNumPrimitives);
		}
	}
}

const Fsphere& dxRainRender::GetDropBounds() const
{
	return DM_Drop->bv_sphere;
}
