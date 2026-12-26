#include "stdafx.h"
#pragma once

#include "Rain.h"
#include "igame_persistent.h"
#include "environment.h"

#include "../../xrEngine/perlin.h"

#ifdef _EDITOR
#include "ui_toolscustom.h"
#else
#include "render.h"
#include "igame_level.h"
#include "../xrcdb/xr_area.h"
#include "xr_object.h"
#endif

// Warning: duplicated in dxRainRender
static const int max_desired_items = 2500;
static const float source_radius = 12.5f;
static const float source_offset = 20.f; // 40
static const float max_distance = source_offset * 1.5f;//1.25f;
static const float sink_offset = -(max_distance - source_offset);
static const float drop_length = 5.f;
static const float drop_width = 0.30f;
static const float drop_angle = deg2rad(15.0f); // 3.0
static const float drop_max_angle = deg2rad(35.f); // 10
static const float drop_max_wind_vel = 20.0f;
static const float drop_speed_min = 40.f;
static const float drop_speed_max = 80.f;

static const u32 rays_together = 64; // one search for the moving objects, the lock is held for that long

const int max_particles = 1000;
const int particles_cache = 400;
const float particles_time = .3f;

CPerlinNoise1D* RainPerlin;

// 0: a drop farther than 18.75 m is moved to the other side of the player, whatever radius ssfx_rain_drops_setup sets.
// With more than that it is put beyond the limit again: moved and traced in every frame until it is gone. 1: 1.5 times that radius
int ps_rain_wrap = 0;

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

CEffect_Rain::CEffect_Rain()
{
	state = stIdle;

	snd_Ambient.create("ambient\\rain", st_Effect, sg_Undefined);
	rain_volume = 0.0f;

	RainPerlin = xr_new<CPerlinNoise1D>(Random.randI(0, 0xFFFF));
	RainPerlin->SetOctaves(2);
	RainPerlin->SetAmplitude(0.66666f);

	// Moced to p_Render constructor
	/*
	IReader* F = FS.r_open("$game_meshes$","dm\\rain.dm");
	VERIFY3 (F,"Can't open file.","dm\\rain.dm");
	DM_Drop = ::Render->model_CreateDM (F);

	//
	SH_Rain.create ("effects\\rain","fx\\fx_rain");
	hGeom_Rain.create (FVF::F_LIT, RCache.Vertex.Buffer(), RCache.QuadIB);
	hGeom_Drops.create (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1, RCache.Vertex.Buffer(), RCache.Index.Buffer());
	*/
	p_create();
	//FS.r_close (F);
}

CEffect_Rain::~CEffect_Rain()
{
	xr_delete(RainPerlin);
	snd_Ambient.destroy();
	rain_volume = 0.0f;

	// Cleanup
	p_destroy();
	// Moved to p_Render destructor
	//::Render->model_Delete (DM_Drop);
}

void CEffect_Rain::Prepare(Fvector2& offset, Fvector3& axis, float W_Velocity, float W_Direction)
{
	// Wind gust, to add variation.
	float Wind_Gust = RainPerlin->GetContinious(Device.fTimeGlobal * 0.3f) * 2.0f;

	// Wind velocity [ 0 ~ 1 ]
	float Wind_Velocity = W_Velocity + Wind_Gust;

	clamp(Wind_Velocity, 0.0f, 1.0f);

	// Wind velocity controles the angle
	float pitch = drop_max_angle * Wind_Velocity;
	axis.setHP(W_Direction, pitch - PI_DIV_2);

	// Get distance
	float dist = _sin(pitch) * source_offset;
	float C = PI_DIV_2 - pitch;
	dist /= _sin(C);

	// 0 is North
	float fixNorth = W_Direction - PI_DIV_2;

	// Set offset
	offset.set(dist * _cos(fixNorth), dist * _sin(fixNorth));
}

// Where a new drop starts and how it falls; what it will hit is not known yet
void CEffect_Rain::Place(Item& dest, float radius, float speed)
{
	// Prepare correct angle and distance to hit the player
	Fvector Rain_Axis = { 0, -1, 0 };
	Fvector2 Rain_Offset;

	float Wind_Direction = -g_pGamePersistent->Environment().CurrentEnv->wind_direction;

	// Wind Velocity [ From 0 ~ 1000 to 0 ~ 1 ]
	float Wind_Velocity = g_pGamePersistent->Environment().CurrentEnv->wind_velocity * 0.001f;
	clamp(Wind_Velocity, 0.0f, 1.0f);

	Prepare(Rain_Offset, Rain_Axis, Wind_Velocity, Wind_Direction);

	// Camera Position
	Fvector& view = Device.vCameraPosition;

	// Random Position
	float r = radius * 0.5f;
	Fvector2 RandomP = { ::Random.randF(-r, r), ::Random.randF(-r, r) };

	// Aim ahead of where the player is facing
	Fvector FinalView = Fvector().mad(view, Device.vCameraDirection, 5.0f);

	// Random direction. Higher angle at lower velocity
	dest.D.random_dir(Rain_Axis, ::Random.randF(-drop_angle, drop_angle) * (1.5f - Wind_Velocity));

	// Set final destination
	dest.P.set(Rain_Offset.x + FinalView.x + RandomP.x, source_offset + view.y, Rain_Offset.y + FinalView.z + RandomP.y);

	// Set speed
	dest.fSpeed = ::Random.randF(drop_speed_min, drop_speed_max) * speed * clampr(Wind_Velocity * 1.5f, 0.5f, 1.0f);

}

void CEffect_Rain::Trace(Item& dest)
{
	float height = max_distance;
	const BOOL hit = RayPick(dest.P, dest.D, height, collide::rqtBoth); // changes height
	RenewItem(dest, height, hit);
}

BOOL CEffect_Rain::RayPick(const Fvector& s, const Fvector& d, float& range, collide::rq_target tgt)
{
	BOOL bRes = TRUE;
#ifdef _EDITOR
    Tools->RayPick (s,d,range);
#else
	if (!g_pGameLevel || !g_pGameLevel->bReady)
		return false;
		
	collide::rq_result RQ;
	CObject* E = g_pGameLevel->CurrentViewEntity();
	bRes = g_pGameLevel->ObjectSpace.RayPick(s, d, range, tgt, RQ, E);
	if (bRes) range = RQ.range;
#endif
	return bRes;
}

void CEffect_Rain::RenewItem(Item& dest, float height, BOOL bHit)
{
	dest.uv_set = Random.randI(2);
	if (bHit)
	{
		dest.dwTime_Life = Device.dwTimeGlobal + iFloor(1000.f * height / dest.fSpeed) - Device.dwTimeDelta;
		dest.dwTime_Hit = Device.dwTimeGlobal + iFloor(1000.f * height / dest.fSpeed) - Device.dwTimeDelta;
		dest.Phit.mad(dest.P, dest.D, height);
	}
	else
	{
		dest.dwTime_Life = Device.dwTimeGlobal + iFloor(1000.f * height / dest.fSpeed) - Device.dwTimeDelta;
		dest.dwTime_Hit = Device.dwTimeGlobal + iFloor(2 * 1000.f * height / dest.fSpeed) - Device.dwTimeDelta;
		dest.Phit.set(dest.P);
	}
}

void CEffect_Rain::OnFrame()
{
	PROF_EVENT("CEffect_Rain::OnFrame", PROF_CAT(VFX));
#ifndef _EDITOR
	if (!g_pGameLevel) return;
#endif

#ifdef DEDICATED_SERVER
    return;
#endif

	// Parse states
	float rain_density = g_pGamePersistent->Environment().CurrentEnv->rain_density;
	float wind_velocity = g_pGamePersistent->Environment().CurrentEnv->wind_velocity * 0.001f;
	clamp(wind_velocity, 0.0f, 1.0f);
	
	wind_velocity *= (rain_density > 0.0f ? 1.0f : 0.0f); // Only when raining
    
	// 50% of the volume is by rain_density and 50% wind_velocity;
	float factor = rain_density * 0.5f + wind_velocity * 0.5f;
	static float hemi_factor = 0.f;
#ifndef _EDITOR
	CObject* E = g_pGameLevel->CurrentViewEntity();
	if (E && E->renderable_ROS())
	{
		// hemi_factor = 1.f-2.0f*(0.3f-_min(_min(1.f,E->renderable_ROS()->get_luminocity_hemi()),0.3f));
		float* hemi_cube = E->renderable_ROS()->get_luminocity_hemi_cube();
		float hemi_val = _max(hemi_cube[0], hemi_cube[1]);
		hemi_val = _max(hemi_val, hemi_cube[2]);
		hemi_val = _max(hemi_val, hemi_cube[3]);
		hemi_val = _max(hemi_val, hemi_cube[5]);

		// float f = 0.9f*hemi_factor + 0.1f*hemi_val;
		float f = hemi_val;
		float t = Device.fTimeDelta;
		clamp(t, 0.001f, 1.0f);
		hemi_factor = hemi_factor * (1.0f - t) + f * t;
		rain_hemi = hemi_val;
	}
#endif

	switch (state)
	{
	case stIdle:
		if (factor < EPS_L) return;
		state = stWorking;
		// Rain-loop hook, mirrors COnBeforePlayHudSound: veto (0) or attenuate, sampled once at onset.
		rain_volume_mult = g_pGamePersistent
			? g_pGamePersistent->OnRainSound(snd_Ambient._handle() ? snd_Ambient._handle()->file_name() : "")
			: 1.0f;
		if (rain_volume_mult > EPS_S)
		{
			snd_Ambient.play(0, sm_Looped);
			snd_Ambient.set_position(Fvector().set(0, 0, 0));
			snd_Ambient.set_range(source_offset, source_offset * 2.f);
		}
		break;
	case stWorking:
		if (factor < EPS_L)
		{
			state = stIdle;
			snd_Ambient.stop();
			rain_volume = 0.0f;
			return;
		}
		break;
	}

	// ambient sound
	if (snd_Ambient._feedback())
	{
		// Fvector sndP;
		// sndP.mad (Device.vCameraPosition,Fvector().set(0,1,0),source_offset);
		// snd_Ambient.set_position(sndP);
		rain_volume = factor * hemi_factor;
		clamp(rain_volume, .1f, 1.f);
		snd_Ambient.set_volume(rain_volume * rain_volume_mult);
	}
}

extern xr_atomic_u32 current_items;
extern float r_rain_exp;
extern float r_rain_k;
void CEffect_Rain::UpdateItems()
{
	PROF_EVENT("CEffect_Rain::UpdateItems", PROF_CAT(VFX));
	xrCriticalSectionGuard guard(&rainCS);

	float factor = g_pGamePersistent->Environment().CurrentEnv->rain_density;
	if (factor < EPS_L)
	{
		items.clear();
		current_items.store(0, std::memory_order_relaxed);
		return;
	}
    factor = _powf(factor, r_rain_exp);

	float _drop_speed = 1.0f;
	int rain_max_particles = max_desired_items;
	float rain_radius = source_radius;
	float wrap_radius = rain_radius * 1.5f;

	// SSS Rain shader is available
#if (RENDER==R_R4)
    if (g_pGamePersistent->ssfx_rain)
	{
        extern Fvector4 ps_ssfx_rain_1;
        extern Fvector4 ps_ssfx_rain_drops_setup;
        
		_drop_speed = ps_ssfx_rain_1.z;
		rain_max_particles = ps_ssfx_rain_drops_setup.x;
		rain_radius = ps_ssfx_rain_drops_setup.y;
		if (ps_rain_wrap)
			wrap_radius = rain_radius * 1.5f;
	}
#endif
	const float b_radius_wrap_sqr = _sqr(wrap_radius);

	u32 desired_items = iFloor(0.01f * (1.f + factor * r_rain_k) * float(rain_max_particles));
    
	// Shrink immediately when density goes down, so visual density follows weather in real time.
	if (items.size() > desired_items)
		items.resize(desired_items);

	// New ones, still without a place: they get it below
	const u32 now = Device.dwTimeGlobal;
	while (items.size() < desired_items)
	{
		Item& one = items.emplace_back();
		one.dwTime_Hit = now;
		one.invalidate();
	}
	current_items.store(desired_items, std::memory_order_relaxed);

	// build source plane
	Fplane src_plane;
	Fvector norm = { 0.f, -1.f, 0.f };
	Fvector upper;
	upper.set(Device.vCameraPosition.x, Device.vCameraPosition.y + source_offset, Device.vCameraPosition.z);
	src_plane.build(upper, norm);

	// First all drops move, and those that need a ray are noted; then the rays are cast together
	falls.clear();
	const Fvector& vEye = Device.vCameraPosition;
	const float dt = Device.fTimeDelta;
	for (u32 n = 0; n < items.size(); ++n)
	{
		Item& one = items[n];
		if (one.dwTime_Hit < now)
		{
			Hit(one.Phit);
			if (current_items.load(std::memory_order_relaxed) > desired_items)
				current_items.fetch_sub(1, std::memory_order_relaxed); // Hit something
		}

		Fall fall;
		fall.item = n;
		fall.is_new = one.dwTime_Life < now;
		fall.behind = -1.f;
		if (fall.is_new)
		{
			Place(one, rain_radius, _drop_speed);
			fall.first_place = one.P;
			if (current_items.load(std::memory_order_relaxed) > desired_items)
				current_items.fetch_sub(1, std::memory_order_relaxed); // Out of life ( invalidated, never hit something, etc. )
		}

		one.P.mad(one.D, one.fSpeed * dt);

		Fvector wdir;
		wdir.set(one.P.x - vEye.x, 0, one.P.z - vEye.z);
		float wlen = wdir.square_magnitude();
		fall.lost = false;
		if (wlen > b_radius_wrap_sqr)
		{
			// To the other side of the player; a ray from the plane above tells what is under it there
			wlen = _sqrt(wlen);
			fall.lost = true;
			if (!((one.P.y - vEye.y) < sink_offset))
			{
				Fvector inv_dir;
				inv_dir.invert(one.D);
				wdir.div(wlen);
				one.P.mad(one.P, wdir, -(wlen + rain_radius));
				if (src_plane.intersectRayPoint(one.P, inv_dir, fall.start))
				{
					fall.behind = one.P.distance_to(fall.start);
					fall.lost = false;
				}
			}
		}
		if (fall.behind >= 0.f)
			falls.push_back(fall);
		else if (fall.is_new)
		{
			fall.start = fall.first_place;
			falls.push_back(fall);
		}
		else if (fall.lost)
			one.invalidate(); // need born
	}
	Cast();
	updated_frame.store(Device.dwFrame, std::memory_order_release);
}

// The rays of all drops in falls. A drop that is new and moved at once has two places, but only the second one counts
void CEffect_Rain::Cast()
{
	const bool ready = g_pGameLevel && g_pGameLevel->bReady;
	CObject* const view_entity = ready ? g_pGameLevel->CurrentViewEntity() : nullptr;
	const u32 types = CObjectSpace::spatial_types(collide::rqtBoth);
	const u32 masks[2] = {types, types};
	for (u32 from = 0; from < falls.size(); from += rays_together)
	{
		const u32 count = _min(rays_together, u32(falls.size()) - from);
		if (ready)
		{
			spatial_ray rays[rays_together];
			for (u32 i = 0; i < count; ++i)
			{
				rays[i].start = falls[from + i].start;
				rays[i].dir = items[falls[from + i].item].D;
				rays[i].range = max_distance;
				rays[i].wants = 1;
				rays[i].skip = nullptr;
				rays[i].skip_for = 0;
			}
			g_SpatialSpace->q_rays(objects, masks, rays, count, nullptr);
		}
		for (u32 i = 0; i < count; ++i)
		{
			const Fall& fall = falls[from + i];
			Item& one = items[fall.item];
			collide::rq_result RQ;
			const BOOL hit = ready && g_pGameLevel->ObjectSpace.RayPickAmong(
				fall.start, one.D, max_distance, collide::rqtBoth, RQ, view_entity, objects, i);
			const float height = hit ? RQ.range : max_distance;
			if ((fall.behind >= 0.f) && !(hit && (height <= fall.behind)))
			{
				RenewItem(one, height - fall.behind, hit);
				continue;
			}

			// It stays where it is, or there is a roof above its second place
			if (fall.is_new)
			{
				const Fvector P = one.P;
				one.P = fall.first_place;
				if (fall.behind >= 0.f)
					Trace(one);
				else
					RenewItem(one, height, hit);
				one.P = P;
			}
			if (fall.lost || (fall.behind >= 0.f))
				one.invalidate(); // need born
		}
	}
	objects.clear();
}

void CEffect_Rain::StartRender()
{
	// Not yet updated: Render() does it all, it waits for the update if there is one
	if (g_pGameLevel && updated_frame.load(std::memory_order_acquire) == Device.dwFrame)
		m_pRender->Start(*this);
}

void CEffect_Rain::Render()
{
	PROF_EVENT("CEffect_Rain::Render", PROF_CAT(VFX));
#ifndef _EDITOR
	if (!g_pGameLevel) return;
#endif

	xrCriticalSectionGuard guard(&rainCS);
    m_pRender->Render(*this);
}

// startup _new_ particle system
void CEffect_Rain::Hit(Fvector& pos)
{
	if (0 != ::Random.randI(2)) return;
	Particle* P = p_allocate();
	if (0 == P) return;

	const Fsphere& bv_sphere = m_pRender->GetDropBounds();

	P->time = particles_time;
	P->mXForm.rotateY(::Random.randF(PI_MUL_2));
	P->mXForm.translate_over(pos);
	P->mXForm.transform_tiny(P->bounds.P, bv_sphere.P);
	P->bounds.R = bv_sphere.R;
}

// initialize particles pool
void CEffect_Rain::p_create()
{
	// pool
	particle_pool.resize(max_particles);
	for (u32 it = 0; it < particle_pool.size(); it++)
	{
		Particle& P = particle_pool[it];
		P.prev = it ? (&particle_pool[it - 1]) : 0;
		P.next = (it < (particle_pool.size() - 1)) ? (&particle_pool[it + 1]) : 0;
	}

	// active and idle lists
	particle_active = 0;
	particle_idle = &particle_pool.front();
}

// destroy particles pool
void CEffect_Rain::p_destroy()
{
	// active and idle lists
	particle_active = 0;
	particle_idle = 0;

	// pool
	particle_pool.clear();
}

// _delete_ node from _list_
void CEffect_Rain::p_remove(Particle* P, Particle*& LST)
{
	VERIFY(P);
	Particle* prev = P->prev;
	P->prev = NULL;
	Particle* next = P->next;
	P->next = NULL;
	if (prev) prev->next = next;
	if (next) next->prev = prev;
	if (LST == P) LST = next;
}

// insert node at the top of the head
void CEffect_Rain::p_insert(Particle* P, Particle*& LST)
{
	VERIFY(P);
	P->prev = 0;
	P->next = LST;
	if (LST) LST->prev = P;
	LST = P;
}

// determine size of _list_
int CEffect_Rain::p_size(Particle* P)
{
	if (0 == P) return 0;
	int cnt = 0;
	while (P)
	{
		P = P->next;
		cnt += 1;
	}
	return cnt;
}

// alloc node
CEffect_Rain::Particle* CEffect_Rain::p_allocate()
{
	Particle* P = particle_idle;
	if (0 == P) return NULL;
	p_remove(P, particle_idle);
	p_insert(P, particle_active);
	return P;
}

// xr_free node
void CEffect_Rain::p_free(Particle* P)
{
	p_remove(P, particle_active);
	p_insert(P, particle_idle);
}
