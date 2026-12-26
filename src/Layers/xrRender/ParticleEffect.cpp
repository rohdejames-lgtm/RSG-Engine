#include "stdafx.h"
#pragma hdrstop

#include "ParticleEffect.h"
#include "CHudInitializer.h"
#if RENDER == R_R4
#include "ClaimedJobs.h"
#include "ParticleVertices.h"
#include "DirectVertices.h"
#endif
#include <optional>
#include <tbb/parallel_for.h>
#include <tbb/blocked_range.h>
#include "../../xrEngine/IRenderable.h"
#include "../../xrEngine/fmesh.h"

#ifndef _EDITOR
#include <xmmintrin.h>
#endif

using namespace PAPI;
using namespace PS;

static void ApplyTexgen(CBackend& cmd_list, const Fmatrix& mVP)
{
	Fmatrix mTexgen;

#if defined(USE_DX10) || defined(USE_DX11)
	Fmatrix mTexelAdjust =
	{
		0.5f, 0.0f, 0.0f, 0.0f,
		0.0f, -0.5f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		0.5f, 0.5f, 0.0f, 1.0f
	};
#else	//	USE_DX10
	float _w = float(RDEVICE.dwWidth);
	float _h = float(RDEVICE.dwHeight);
	float o_w = (.5f / _w);
	float o_h = (.5f / _h);
	Fmatrix mTexelAdjust =
	{
		0.5f, 0.0f, 0.0f, 0.0f,
		0.0f, -0.5f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		0.5f + o_w, 0.5f + o_h, 0.0f, 1.0f
	};
#endif	//	USE_DX10

	mTexgen.mul(mTexelAdjust, mVP);
	cmd_list.set_c("mVPTexgen", mTexgen);
}

void PS::OnEffectParticleBirth(void* owner, u32, PAPI::Particle& m, u32)
{
	CParticleEffect* PE = static_cast<CParticleEffect*>(owner);
	VERIFY(PE);
	CPEDef* PED = PE->GetDefinition();
	if (PED)
	{
		if (PED->m_Flags.is(CPEDef::dfRandomFrame))
			m.frame = (u16)iFloor(Random.randI(PED->m_Frame.m_iFrameCount) * 255.f);
		if (PED->m_Flags.is(CPEDef::dfAnimated) && PED->m_Flags.is(CPEDef::dfRandomPlayback) && Random.randI(2))
			m.flags.set(Particle::ANIMATE_CCW,TRUE);
	}
}

void PS::OnEffectParticleDead(void*, u32, PAPI::Particle&, u32)
{
	//	CPEDef* PE = static_cast<CPEDef*>(owner);
}

//------------------------------------------------------------------------------
// class CParticleEffect
//------------------------------------------------------------------------------
CParticleEffect::CParticleEffect()
{
	m_HandleEffect = ParticleManager()->CreateEffect(1);
	VERIFY(m_HandleEffect>=0);
	ParticleManager()->GetParticlesPlace(m_HandleEffect, m_Particles, m_ParticlesCount);
	m_HandleActionList = ParticleManager()->CreateActionList();
	VERIFY(m_HandleActionList>=0);
	m_RT_Flags.zero();
	m_Def = 0;
	m_fElapsedLimit = 0.f;
	m_MemDT = 0;
	m_InitialPosition.set(0, 0, 0);
	m_DestroyCallback = 0;
	m_CollisionCallback = 0;
	m_XFORM.identity();
}

CParticleEffect::~CParticleEffect()
{
	// Log					("--- destroy PE");
	OnDeviceDestroy();
	ParticleManager()->DestroyEffect(m_HandleEffect);
	ParticleManager()->DestroyActionList(m_HandleActionList);
}

void CParticleEffect::Play()
{
	m_RT_Flags.set(flRT_DefferedStop,FALSE);
	m_RT_Flags.set(flRT_Playing,TRUE);
	ParticleManager()->PlayEffect(m_HandleEffect, m_HandleActionList);
}

void CParticleEffect::Stop(BOOL bDefferedStop)
{
	ParticleManager()->StopEffect(m_HandleEffect, m_HandleActionList, bDefferedStop);
	if (bDefferedStop)
	{
		m_RT_Flags.set(flRT_DefferedStop,TRUE);
	}
	else
	{
		m_RT_Flags.set(flRT_Playing,FALSE);
	}
}

void CParticleEffect::RefreshShader()
{
	OnDeviceDestroy();
	OnDeviceCreate();
}

void CParticleEffect::UpdateParent(const Fmatrix& m, const Fvector& velocity, BOOL bXFORM)
{
	m_RT_Flags.set(flRT_XFORM, bXFORM);
	if (bXFORM) m_XFORM.set(m);
	else
	{
		m_InitialPosition = m.c;
		ParticleManager()->Transform(m_HandleActionList, m, velocity);
	}
}

void CParticleEffect::OnFrame(u32 frame_dt)
{
	if (0==m_RT_Flags.is(flRT_LiveUpdate))
	{
		if (m_Def && m_RT_Flags.is(flRT_Playing))
		{
			m_MemDT += frame_dt;

			int StepCount = 0;
			u32 uDT_STEP = m_Def->GetUStep();
			float fDT_STEP = m_Def->GetFStep();
			if (m_MemDT >= uDT_STEP)
			{
				// allow maximum of three steps (99ms) to avoid slowdown after loading
				// it will really skip updates at less than 10fps, which is unplayable
				StepCount = m_MemDT / uDT_STEP;
				m_MemDT = m_MemDT % uDT_STEP;
				clamp(StepCount, 0, 3);
			}

			for (; StepCount; StepCount--)
			{
				if (m_Def->m_Flags.is(CPEDef::dfTimeLimit))
				{
					if (!m_RT_Flags.is(flRT_DefferedStop))
					{
						m_fElapsedLimit -= fDT_STEP;
						if (m_fElapsedLimit < 0.f)
						{
							m_fElapsedLimit = m_Def->m_fTimeLimit;
							Stop(true);
							break;
						}
					}
				}
				ParticleManager()->Update(m_HandleEffect, m_HandleActionList, fDT_STEP);

				PAPI::Particle* particles;
				u32 p_cnt;
				GetParticles(particles, p_cnt);

				// our actions
				if (m_Def->m_Flags.is(CPEDef::dfFramed | CPEDef::dfAnimated))
					m_Def->ExecuteAnimate(particles, p_cnt, fDT_STEP);
				if (m_Def->m_Flags.is(CPEDef::dfCollision))
					m_Def->ExecuteCollision(particles, p_cnt, fDT_STEP, this, m_CollisionCallback);
				
				//-move action
				if (p_cnt)
				{
					vis.box.invalidate();
					float p_size = 0.f;
					const BOOL visible = RImplementation.ViewBase.testSphere_dirty(vis.sphere.P, vis.sphere.R);
					for (u32 i = 0; i < p_cnt; i++)
					{
						Particle& m = particles[i];
						if (!visible)
						{
							m.posI.set(m.pos);
							m.rotI.set(m.rot);
							m.velI.set(m.vel);
							m.sizeI.set(m.size);
						}
						vis.box.modify((Fvector&)m.pos);
						if (m.size.x > p_size) p_size = m.size.x;
						if (m.size.y > p_size) p_size = m.size.y;
						if (m.size.z > p_size) p_size = m.size.z;
					}
					vis.box.grow(p_size);
					vis.box.getsphere(vis.sphere.P, vis.sphere.R);
				}
				if (m_RT_Flags.is(flRT_DefferedStop) && (0 == p_cnt))
				{
					m_RT_Flags.set(flRT_Playing | flRT_DefferedStop, FALSE);
					break;
				}
			}
		}
		else
		{
			vis.box.set(m_InitialPosition, m_InitialPosition);
			vis.box.grow(EPS_L);
			vis.box.getsphere(vis.sphere.P, vis.sphere.R);
		}
	}
	else
	{
		if (m_Def && m_RT_Flags.is(flRT_Playing))
		{
			ParticleManager()->Update(m_HandleEffect, m_HandleActionList, Device.fTimeDelta);
			PAPI::Particle* particles = NULL;
			u32 p_cnt = 0;
			GetParticles(particles, p_cnt);
			if (!particles) return;
			if (m_Def->m_Flags.is(CPEDef::dfFramed | CPEDef::dfAnimated))
				m_Def->ExecuteAnimate(particles, p_cnt, Device.fTimeDelta);
			if (m_Def->m_Flags.is(CPEDef::dfCollision))
				m_Def->ExecuteCollision(particles, p_cnt, Device.fTimeDelta, this, m_CollisionCallback);
			if (p_cnt)
			{
				vis.box.invalidate();
				float p_size = 0.f;
				for (u32 i = 0; i < p_cnt; i++)
				{
					Particle& m = particles[i];
					if (!_valid(m.pos)) continue;
					vis.box.modify(Fvector(m.pos));
					if (m.size.x > p_size) p_size = m.size.x;
					if (m.size.y > p_size) p_size = m.size.y;
					if (m.size.z > p_size) p_size = m.size.z;
				}
				vis.box.grow(p_size);
				vis.box.getsphere(vis.sphere.P, vis.sphere.R);
			}
			
			bool deffered_stop = true;
			if (m_Def->m_Flags.is(CPEDef::dfTimeLimit))
			{
				if (!m_RT_Flags.is(flRT_DefferedStop))
				{
					m_fElapsedLimit -= Device.fTimeDelta;
					if (m_fElapsedLimit < 0.f)
					{
						m_fElapsedLimit = m_Def->m_fTimeLimit;
						Stop(true);
						deffered_stop = false;
					}
				}
			}
			if (deffered_stop && m_RT_Flags.is(flRT_DefferedStop) && (0 == p_cnt))
				m_RT_Flags.set(flRT_Playing | flRT_DefferedStop, FALSE);
		}
		else
		{
			vis.box.set(m_InitialPosition, m_InitialPosition);
			vis.box.grow(EPS_L);
			vis.box.getsphere(vis.sphere.P, vis.sphere.R);
		}
	}
}

BOOL CParticleEffect::Compile(CPEDef* def)
{
	m_Def = def;
	if (m_Def)
	{
		// refresh shader
		RefreshShader();

		// append actions
		IReader F(m_Def->m_Actions.pointer(), m_Def->m_Actions.size());
		ParticleManager()->LoadActions(m_HandleActionList, F);
		ParticleManager()->SetMaxParticles(m_HandleEffect, m_Def->m_MaxParticles);
		ParticleManager()->SetCallback(m_HandleEffect, OnEffectParticleBirth, OnEffectParticleDead, this, 0);
		// time limit
		if (m_Def->m_Flags.is(CPEDef::dfTimeLimit))
			m_fElapsedLimit = m_Def->m_fTimeLimit;
	}
	if (def) shader = def->m_CachedShader;
	return TRUE;
}

void CParticleEffect::SetBirthDeadCB(PAPI::OnBirthParticleCB bc, PAPI::OnDeadParticleCB dc, void* owner, u32 p)
{
	ParticleManager()->SetCallback(m_HandleEffect, bc, dc, owner, p);
}

u32 CParticleEffect::ParticlesCount()
{
	return *m_ParticlesCount;
}

//------------------------------------------------------------------------------
// Render
//------------------------------------------------------------------------------
void CParticleEffect::Copy(dxRender_Visual*)
{
	FATAL("Can't duplicate particle system - NOT IMPLEMENTED");
}

void CParticleEffect::OnDeviceCreate()
{
	if (m_Def)
	{
		if (m_Def->m_Flags.is(CPEDef::dfSprite))
		{
			geom.create(FVF::F_LIT, dxRenderDeviceRender::Instance().Vertex.Buffer(), dxRenderDeviceRender::Instance().QuadIB);
			if (m_Def) shader = m_Def->m_CachedShader;
		}
	}
}

void CParticleEffect::OnDeviceDestroy()
{
	if (m_Def)
	{
		if (m_Def->m_Flags.is(CPEDef::dfSprite))
		{
			geom.destroy();
			shader.destroy();
		}
	}
}

#ifndef _EDITOR
//----------------------------------------------------
IC void FillSprite_fpu(FVF::LIT*& pv, const Fvector& T, const Fvector& R, const Fvector& pos, const Fvector2& lt,
                       const Fvector2& rb, float r1, float r2, u32 clr, float angle)
{
	float sa = _sin(angle);
	float ca = _cos(angle);

	Fvector Vr, Vt;

	Vr.x = T.x * r1 * sa + R.x * r1 * ca;
	Vr.y = T.y * r1 * sa + R.y * r1 * ca;
	Vr.z = T.z * r1 * sa + R.z * r1 * ca;

	Vt.x = T.x * r2 * ca - R.x * r2 * sa;
	Vt.y = T.y * r2 * ca - R.y * r2 * sa;
	Vt.z = T.z * r2 * ca - R.z * r2 * sa;

	Fvector a, b, c, d;

	a.sub(Vt, Vr);
	b.add(Vt, Vr);

	c.invert(a);
	d.invert(b);

	pv->set(d.x + pos.x, d.y + pos.y, d.z + pos.z, clr, lt.x, rb.y);
	pv++;
	pv->set(a.x + pos.x, a.y + pos.y, a.z + pos.z, clr, lt.x, lt.y);
	pv++;
	pv->set(c.x + pos.x, c.y + pos.y, c.z + pos.z, clr, rb.x, rb.y);
	pv++;
	pv->set(b.x + pos.x, b.y + pos.y, b.z + pos.z, clr, rb.x, lt.y);
	pv++;
}

IC void FillSprite(FVF::LIT*& pv, const Fvector& T, const Fvector& R, const Fvector& pos, const Fvector2& lt,
                   const Fvector2& rb, float r1, float r2, u32 clr, float sina, float cosa)
{
	__m128 Vr, Vt, _T, _R, _pos, _zz, _sa, _ca, a, b, c, d;

	_sa = _mm_set1_ps(sina);
	_ca = _mm_set1_ps(cosa);

	_T = _mm_load_ss((float*)&T.x);
	_T = _mm_loadh_pi(_T, (__m64*)&T.y);

	_R = _mm_load_ss((float*)&R.x);
	_R = _mm_loadh_pi(_R, (__m64*)&R.y);

	_pos = _mm_load_ss((float*)&pos.x);
	_pos = _mm_loadh_pi(_pos, (__m64*)&pos.y);

	_zz = _mm_setzero_ps();

	Vr = _mm_mul_ps(_mm_set1_ps(r1), _mm_add_ps(_mm_mul_ps(_T, _sa), _mm_mul_ps(_R, _ca)));
	Vt = _mm_mul_ps(_mm_set1_ps(r2), _mm_sub_ps(_mm_mul_ps(_T, _ca), _mm_mul_ps(_R, _sa)));

	a = _mm_sub_ps(Vt, Vr);
	b = _mm_add_ps(Vt, Vr);
	c = _mm_sub_ps(_zz, a);
	d = _mm_sub_ps(_zz, b);

	a = _mm_add_ps(a, _pos);
	d = _mm_add_ps(d, _pos);
	b = _mm_add_ps(b, _pos);
	c = _mm_add_ps(c, _pos);

	_mm_store_ss((float*)&pv->p.x, d);
	_mm_storeh_pi((__m64*)&pv->p.y, d);
	pv->color = clr;
	pv->t.set(lt.x, rb.y);
	pv++;

	_mm_store_ss((float*)&pv->p.x, a);
	_mm_storeh_pi((__m64*)&pv->p.y, a);
	pv->color = clr;
	pv->t.set(lt.x, lt.y);
	pv++;

	_mm_store_ss((float*)&pv->p.x, c);
	_mm_storeh_pi((__m64*)&pv->p.y, c);
	pv->color = clr;
	pv->t.set(rb.x, rb.y);
	pv++;

	_mm_store_ss((float*)&pv->p.x, b);
	_mm_storeh_pi((__m64*)&pv->p.y, b);
	pv->color = clr;
	pv->t.set(rb.x, lt.y);
	pv++;
}

IC void FillSprite(FVF::LIT*& pv, const Fvector& pos, const Fvector& dir, const Fvector2& lt, const Fvector2& rb,
                   float r1, float r2, u32 clr, float sina, float cosa)
{
#ifdef _GPA_ENABLED
		TAL_SCOPED_TASK_NAMED( "FillSpriteTransform()" );
#endif // _GPA_ENABLED

	const Fvector& T = dir;
	Fvector R;

	// R.crossproduct(T,RDEVICE.vCameraDirection).normalize_safe();

	__m128 _t, _t1, _t2, _r, _r1, _r2;

	// crossproduct

	_t = _mm_load_ss((float*)&T.x);
	_t = _mm_loadh_pi(_t, (__m64*)&T.y);

	_r = _mm_load_ss((float*)&RDEVICE.vCameraDirection.x);
	_r = _mm_loadh_pi(_r, (__m64*)&RDEVICE.vCameraDirection.y);

	_t1 = _mm_shuffle_ps(_t, _t, _MM_SHUFFLE(0, 3, 1, 2));
	_t2 = _mm_shuffle_ps(_t, _t, _MM_SHUFFLE(2, 0, 1, 3));

	_r1 = _mm_shuffle_ps(_r, _r, _MM_SHUFFLE(2, 0, 1, 3));
	_r2 = _mm_shuffle_ps(_r, _r, _MM_SHUFFLE(0, 3, 1, 2));

	_t1 = _mm_mul_ps(_t1, _r1);
	_t2 = _mm_mul_ps(_t2, _r2);

	_t1 = _mm_sub_ps(_t1, _t2); // z | y | 0 | x

	// normalize_safe

	_t2 = _mm_mul_ps(_t1, _t1); // zz | yy | 00 | xx
	_r1 = _mm_movehl_ps(_t2, _t2); // zz | yy | zz | yy
	_t2 = _mm_add_ss(_t2, _r1); // zz | yy | 00 | xx + yy
	_r1 = _mm_shuffle_ps(_r1, _r1, _MM_SHUFFLE(1, 1, 1, 1)); // zz | zz | zz | zz
	_t2 = _mm_add_ss(_t2, _r1); // zz | yy | 00 | xx + yy + zz

	_r1 = _mm_set_ss(std::numeric_limits<float>::min());

	if (_mm_comigt_ss(_t2, _r1))
	{
		_t2 = _mm_rsqrt_ss(_t2);
		_t2 = _mm_shuffle_ps(_t2, _t2, _MM_SHUFFLE(0, 0, 0, 0));
		_t1 = _mm_mul_ps(_t1, _t2);
	}

	_mm_store_ss((float*)&R.x, _t1);
	_mm_storeh_pi((__m64*)&R.y, _t1);

	FillSprite(pv, T, R, pos, lt, rb, r1, r2, clr, sina, cosa);
}

struct PRS_PARAMS
{
	FVF::LIT* pv;
	u32 p_from;
	u32 p_to;
	PAPI::Particle* particles;
	CParticleEffect* pPE;
};

__forceinline void magnitude_sse(Fvector& vec, float& res)
{
	__m128 tv, tu;

	tv = _mm_load_ss((float*)&vec.x); // tv = 0 | 0 | 0 | x
	tv = _mm_loadh_pi(tv, (__m64*)&vec.y); // tv = z | y | 0 | x
	tv = _mm_mul_ps(tv, tv); // tv = zz | yy | 0 | xx
	tu = _mm_movehl_ps(tv, tv); // tu = zz | yy | zz | yy
	tv = _mm_add_ss(tv, tu); // tv = zz | yy | 0 | xx + yy
	tu = _mm_shuffle_ps(tu, tu, _MM_SHUFFLE(1, 1, 1, 1)); // tu = zz | zz | zz | zz
	tv = _mm_add_ss(tv, tu); // tv = zz | yy | 0 | xx + yy + zz
	tv = _mm_sqrt_ss(tv); // tv = zz | yy | 0 | sqrt( xx + yy + zz )
	_mm_store_ss((float*)&res, tv);
}

// redraw: the sprites were already drawn this frame, keep their smoothed state
// Particles beyond the fog become sprites without area, so that sprite i stays particle i. Returns how many are before it
u32 ParticleRenderStream(FVF::LIT* pv, u32 count, PAPI::Particle * particles, CParticleEffect * pPE, bool redraw)
{
	float sina = 0.0f, cosa = 0.0f;
	// Xottab_DUTY: changed angle to be float instead of DWORD
	// But it must be 0xFFFFFFFF or otherwise some particles won't play
	float angle = 0xFFFFFFFF;
	u32 visible = 0;

	for (u32 i = 0; i != count; ++i)
	{
		PAPI::Particle& m = particles[i];
		{
			if (pPE->m_RT_Flags.is(CParticleEffect::flRT_LiveUpdate))
			{
				m.posI.set(m.pos);
				m.rotI.set(m.rot);
				m.velI.set(m.vel);
				m.sizeI.set(m.size);
			}
			else if (!redraw)
			{
				float dt = 1.f-10.f*Device.fTimeDelta;
				clamp(dt,0.f,0.99f);
				m.posI.inertion(m.pos, dt);
				m.rotI.inertion(m.rot, dt);
				m.velI.inertion(m.vel, dt);
				m.sizeI.inertion(m.size, dt);
			}
		}

		Fvector wp_eff;
		pPE->m_XFORM.transform_tiny(wp_eff, m.posI);

		// Where it is drawn: without flRT_XFORM the particles are in the world already and m_XFORM may be an old one
		const Fvector& place = pPE->m_RT_Flags.is(CParticleEffect::flRT_XFORM) ? wp_eff : m.posI;
		if (Device.vCameraPosition.distance_to_sqr(place) > _sqr(g_pGamePersistent->Environment().CurrentEnv->fog_distance))
		{
			for (u32 k = 0; k < 4; ++k, ++pv)
				pv->set(0.f, 0.f, 0.f, 0, 0.f, 0.f);
			continue;
		}
		++visible;

		Fvector2 lt, rb;
		lt.set(0.f, 0.f);
		rb.set(1.f, 1.f);

		if (angle != m.rotI.x)
		{
			angle = m.rotI.x;
			sina = std::sinf(angle);
			cosa = std::cosf(angle);
		}

		if (pPE->m_Def->m_Flags.is(CPEDef::dfFramed))
			pPE->m_Def->m_Frame.CalculateTC(iFloor(float(m.frame) / 255.f), lt, rb);

		float r_x = m.sizeI.x * 0.5f;
		float r_y = m.sizeI.y * 0.5f;
		float speed = 0.f;
		bool speed_calculated = false;

		if (pPE->m_Def->m_Flags.is(CPEDef::dfVelocityScale))
		{
			magnitude_sse(m.velI, speed);
			speed_calculated = true;
			r_x += speed * pPE->m_Def->m_VelocityScale.x;
			r_y += speed * pPE->m_Def->m_VelocityScale.y;
		}

		if (pPE->m_Def->m_Flags.is(CPEDef::dfAlignToPath))
		{
			if (!speed_calculated)
				magnitude_sse(m.velI, speed);
			if ((speed < EPS_S) && pPE->m_Def->m_Flags.is(CPEDef::dfWorldAlign))
			{
				Fmatrix M;
				M.setXYZ(pPE->m_Def->m_APDefaultRotation);
				if (pPE->m_RT_Flags.is(CParticleEffect::flRT_XFORM))
				{
					M.mulA_43(pPE->m_XFORM);
					FillSprite(pv, M.k, M.i, wp_eff, lt, rb, r_x, r_y, color_rgba_f(m.colorR, m.colorG, m.colorB, m.colorA), sina, cosa);
				}
				else
				{
					FillSprite(pv, M.k, M.i, m.posI, lt, rb, r_x, r_y, color_rgba_f(m.colorR, m.colorG, m.colorB, m.colorA), sina, cosa);
				}
			}
			else if ((speed >= EPS_S) && pPE->m_Def->m_Flags.is(CPEDef::dfFaceAlign))
			{
				Fmatrix M;
				M.identity();
				M.k.div(m.velI, speed);
				M.j.set(0, 1, 0);
				if (_abs(M.j.dotproduct(M.k)) > .99f)
					M.j.set(0, 0, 1);
				M.i.crossproduct(M.j, M.k);
				M.i.normalize();
				M.j.crossproduct(M.k, M.i);
				M.j.normalize();
				if (pPE->m_RT_Flags.is(CParticleEffect::flRT_XFORM))
				{
					M.mulA_43(pPE->m_XFORM);
					FillSprite(pv, M.j, M.i, wp_eff, lt, rb, r_x, r_y, color_rgba_f(m.colorR, m.colorG, m.colorB, m.colorA), sina, cosa);
				}
				else
				{
					FillSprite(pv, M.j, M.i, m.posI, lt, rb, r_x, r_y, color_rgba_f(m.colorR, m.colorG, m.colorB, m.colorA), sina, cosa);
				}
			}
			else
			{
				Fvector dir;
				if (speed >= EPS_S)
					dir.div(m.velI, speed);
				else
					dir.setHP(-pPE->m_Def->m_APDefaultRotation.y, -pPE->m_Def->m_APDefaultRotation.x);
				if (pPE->m_RT_Flags.is(CParticleEffect::flRT_XFORM))
				{
					Fvector d;
					pPE->m_XFORM.transform_dir(d, dir);
					FillSprite(pv, wp_eff, d, lt, rb, r_x, r_y, color_rgba_f(m.colorR, m.colorG, m.colorB, m.colorA), sina, cosa);
				}
				else
				{
					FillSprite(pv, m.posI, dir, lt, rb, r_x, r_y, color_rgba_f(m.colorR, m.colorG, m.colorB, m.colorA), sina, cosa);
				}
			}
		}
		else
		{
			if (pPE->m_RT_Flags.is(CParticleEffect::flRT_XFORM))
			{
				FillSprite(pv, RDEVICE.vCameraTop, RDEVICE.vCameraRight, wp_eff, lt, rb, r_x, r_y, color_rgba_f(m.colorR, m.colorG, m.colorB, m.colorA), sina, cosa);
			}
			else
			{
				FillSprite(pv, RDEVICE.vCameraTop, RDEVICE.vCameraRight, m.posI, lt, rb, r_x, r_y, color_rgba_f(m.colorR, m.colorG, m.colorB, m.colorA), sina, cosa);
			}
		}
	}
	return visible;
}

#if RENDER == R_R4
extern int ps_r2_mt_particle_vertices;
extern int ps_r2_particles_direct;

namespace particle_vertices
{
struct Item
{
	CParticleEffect* effect;
	PAPI::Particle* particles;
	u32 count; // sprites
	u32 first; // vertex
	u32 visible; // what ParticleRenderStream returned: 0 when all are beyond the fog, the effect is not drawn then
};

// Handing this out costs about as much as filling a few hundred sprites
constexpr u32 MinSprites = 1024;
constexpr u32 SpritesPerWorker = 8192;
constexpr u32 MaxWorkers = 3;

static xr_vector<Item> items;
static xr_vector<FVF::LIT> vertices;
static ClaimedJobs jobs;
static xr_task_group tasks;
static u32 run = 0;
static u32 started_frame = u32(-1);
static bool active = false;

// r2_particles_direct: all effects of the frame in one buffer the video card reads. It has to be complete before the
// first of them is drawn, so the render thread helps with what is left then, and copies and locks nothing per effect
static DirectVertices direct;
static FVF::LIT* target = nullptr; // where the sprites are written
static bool through_direct = false; // this run
static bool complete = false; // this run: written and unmapped

static void add(dxRender_Visual* visual, u32& sprites)
{
	if (visual->Type != MT_PARTICLE_EFFECT)
		return;
	CParticleEffect* effect = static_cast<CParticleEffect*>(visual);
	// An effect can be in several lists. Its first draw moves the smoothed state, only that one is prepared
	if (effect->m_prepared_run == run || !effect->m_Def || !effect->m_Def->m_Flags.is(CPEDef::dfSprite))
		return;
	Item item = {};
	item.effect = effect;
	effect->GetParticles(item.particles, item.count);
	if (!item.count)
		return;
	item.first = sprites * 4;
	sprites += item.count;
	effect->m_prepared_run = run;
	effect->m_prepared_slot = u32(items.size());
	items.push_back(item);
}

static void fill(u32 index)
{
	Item& item = items[index];
	item.visible = ParticleRenderStream(target + item.first, item.count, item.particles, item.effect, false);
}

bool wanted() { return ps_r2_mt_particle_vertices && !active && started_frame != Device.dwFrame; }

void start(CDSGraphManager& graph)
{
	if (!wanted())
		return;
	PROF_EVENT("Particle vertices: start", PROF_CAT(VFX));
	started_frame = Device.dwFrame;
	if (!++run)
		++run;
	items.clear();
	u32 sprites = 0;
	for (auto& pass : graph.RGraph.mapDynamicPasses[1])
		for (auto& packet : pass)
			add(packet.item.pVisual, sprites);
	for (auto* list : { &graph.RGraph.mapDynamicSorted.Sorted, &graph.RGraph.mapCustomFOVSorted.Sorted, &graph.RGraph.mapHUDSorted.Sorted })
		for (auto& item : *list)
			add(item.pVisual, sprites);
	PROF_TAG("Particle sprites", sprites);
	const bool few = sprites < MinSprites;
	through_direct = ps_r2_particles_direct && (!few || items.size() > 1);
	if (through_direct)
	{
		target = direct.map(sprites * 4);
		through_direct = target != nullptr;
	}
	complete = false;
	if (few && !through_direct)
	{
		++run; // forget the slots
		return;
	}

	if (!through_direct)
	{
		if (vertices.size() < sprites * 4)
			vertices.resize(sprites * 4 + sprites);
		target = vertices.data();
	}
	jobs.reset(u32(items.size()));
	active = true;
	const u32 workers = few ? 0 : _min(_min(1 + sprites / SpritesPerWorker, MaxWorkers), u32(items.size()));
	for (u32 i = 0; i < workers; ++i)
		tasks.run([caller = GetCurrentThreadId()]
		{
			if (caller != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
			PROF_EVENT("Particle vertices: fill", PROF_CAT(VFX));
			jobs.work(fill);
		});
}

void finish()
{
	if (!active)
		return;
	PROF_EVENT("Particle vertices: join", PROF_CAT(Wait));
	jobs.cancel();
	tasks.wait();
	direct.unmap(); // nothing of it was drawn
	active = false;
}

void release()
{
	finish();
	direct.release();
}

static void complete_direct()
{
	PROF_EVENT("Particle vertices: complete", PROF_CAT(VFX));
	jobs.work(fill);
	for (u32 i = 0; i < jobs.size(); ++i)
		jobs.wait(i);
	direct.unmap();
	complete = true;
}

// The prepared sprites of an effect, or null when Render() has to fill them itself
static const Item* take(CParticleEffect* effect, bool redraw)
{
	if (!active || effect->m_prepared_run != run)
		return nullptr;
	const u32 slot = effect->m_prepared_slot;
	effect->m_prepared_run = 0;
	if (through_direct)
	{
		if (!complete)
			complete_direct();
		return redraw ? nullptr : &items[slot];
	}
	if (jobs.claim(slot))
		return nullptr;
	jobs.wait(slot);
	return redraw ? nullptr : &items[slot];
}
}
#endif

void CParticleEffect::Render(CBackend& cmd_list, float, u32)
{
#ifdef _GPA_ENABLED
		TAL_SCOPED_TASK_NAMED( "CParticleEffect::Render()" );
#endif // _GPA_ENABLED

	u32 dwOffset, dwCount;
	// Get a pointer to the particles in gp memory
	PAPI::Particle* particles;
	u32 p_cnt;
	GetParticles(particles, p_cnt);

	if (p_cnt > 0)
	{
		if (m_Def && m_Def->m_Flags.is(CPEDef::dfSprite))
		{
			bool redraw = RCache.bus_object.redraw;
			const FVF::LIT* prepared = nullptr;
			// an effect with its own obj_tint value multiplies its vertex colours by it
			Fvector4 tint;
			IRenderable* O = ShaderBus::tint_lane ? cmd_list.bus_object.object() : nullptr;
			const bool tinted = O && ShaderBus::object_tint(O->renderable.bus_values, tint);
			bool direct = false;
#if RENDER == R_R4
			if (const auto* item = particle_vertices::take(this, redraw))
			{
				if (!item->visible)
					return;
				p_cnt = item->count;
				particles = item->particles;
				if (!particle_vertices::through_direct)
					prepared = particle_vertices::vertices.data() + item->first;
				else if (tinted)
					redraw = true; // written again, for its colours; the smoothed state has moved already
				else
				{
					direct = true;
					dwOffset = item->first;
				}
			}
#endif
			dwCount = p_cnt << 2;
			u32 visible = p_cnt;
			if (!direct)
			{
			FVF::LIT* pv_start = (FVF::LIT*)dxRenderDeviceRender::Instance().Vertex.Lock(p_cnt * 4, geom->vb_stride, dwOffset);
			if (prepared)
				CopyMemory(pv_start, prepared, p_cnt * 4 * sizeof(FVF::LIT));
			else
				visible = ParticleRenderStream(pv_start, p_cnt, particles, this, redraw);

			if (tinted)
				for (u32 i = 0; i < p_cnt; ++i)
				{
					PAPI::Particle& m = particles[i];
					const u32 clr = color_rgba_f(m.colorR * tint.x, m.colorG * tint.y, m.colorB * tint.z, m.colorA * tint.w);
					for (u32 k = 0; k < 4; ++k)
						pv_start[i * 4 + k].color = clr;
				}

			dxRenderDeviceRender::Instance().Vertex.Unlock(dwCount, geom->vb_stride);
			}

			if (!visible)
				return;

			if (dwCount)
			{
#ifndef _EDITOR
				// It multiplies two matrices to begin with, for effects on the HUD only
				std::optional<CHudInitializer> initalizer;
				bool hud_setup = GetHudMode();
#if RENDER == R_R4
				hud_setup |= !ps_r2_particles_direct;
#endif
				if (hud_setup)
					initalizer.emplace(cmd_list, false);
				if (GetHudMode())
				{
					initalizer->SetHudMode();
					RImplementation.rmNear(cmd_list);
					ApplyTexgen(cmd_list, initalizer->GetFullTransform());
				}
#endif

				cmd_list.set_xform_world(Fidentity);
#if RENDER == R_R4
				cmd_list.set_Geometry(direct ? particle_vertices::direct.geom() : geom);
#else
				cmd_list.set_Geometry(geom);
#endif

				cmd_list.set_CullMode(m_Def->m_Flags.is(CPEDef::dfCulling)
					                    ? (m_Def->m_Flags.is(CPEDef::dfCullCCW) ? CULL_CCW : CULL_CW)
					                    : CULL_NONE);
				cmd_list.Render(D3DPT_TRIANGLELIST, dwOffset, 0, dwCount, 0, dwCount / 2);
				cmd_list.set_CullMode(CULL_CCW);
#ifndef _EDITOR
				if (GetHudMode())
				{
					RImplementation.rmNormal(cmd_list);
					initalizer->SetDefaultMode();
					ApplyTexgen(cmd_list, initalizer->GetFullTransform());
				}
#endif
			}
		}
	}
}


#else

//----------------------------------------------------
IC void FillSprite	(FVF::LIT*& pv, const Fvector& T, const Fvector& R, const Fvector& pos, const Fvector2& lt, const Fvector2& rb, float r1, float r2, u32 clr, float angle)
{
	float sa	= _sin(angle);  
	float ca	= _cos(angle);  
	Fvector Vr, Vt;
	Vr.x 		= T.x*r1*sa+R.x*r1*ca;
	Vr.y 		= T.y*r1*sa+R.y*r1*ca;
	Vr.z 		= T.z*r1*sa+R.z*r1*ca;
	Vt.x 		= T.x*r2*ca-R.x*r2*sa;
	Vt.y 		= T.y*r2*ca-R.y*r2*sa;
	Vt.z 		= T.z*r2*ca-R.z*r2*sa;

	Fvector 	a,b,c,d;
	a.sub		(Vt,Vr);
	b.add		(Vt,Vr);
	c.invert	(a);
	d.invert	(b);
	pv->set		(d.x+pos.x,d.y+pos.y,d.z+pos.z, clr, lt.x,rb.y);	pv++;
	pv->set		(a.x+pos.x,a.y+pos.y,a.z+pos.z, clr, lt.x,lt.y);	pv++;
	pv->set		(c.x+pos.x,c.y+pos.y,c.z+pos.z, clr, rb.x,rb.y);	pv++;
	pv->set		(b.x+pos.x,b.y+pos.y,b.z+pos.z,	clr, rb.x,lt.y);	pv++;
}

IC void FillSprite	(FVF::LIT*& pv, const Fvector& pos, const Fvector& dir, const Fvector2& lt, const Fvector2& rb, float r1, float r2, u32 clr, float angle)
{
	float sa	= _sin(angle);  
	float ca	= _cos(angle);  
	const Fvector& T 	= dir;
	Fvector R; 	R.crossproduct(T,RDEVICE.vCameraDirection).normalize_safe();
	Fvector Vr, Vt;
	Vr.x 		= T.x*r1*sa+R.x*r1*ca;
	Vr.y 		= T.y*r1*sa+R.y*r1*ca;
	Vr.z 		= T.z*r1*sa+R.z*r1*ca;
	Vt.x 		= T.x*r2*ca-R.x*r2*sa;
	Vt.y 		= T.y*r2*ca-R.y*r2*sa;
	Vt.z 		= T.z*r2*ca-R.z*r2*sa;

	Fvector 	a,b,c,d;
	a.sub		(Vt,Vr);
	b.add		(Vt,Vr);
	c.invert	(a);
	d.invert	(b);
	pv->set		(d.x+pos.x,d.y+pos.y,d.z+pos.z, clr, lt.x,rb.y);	pv++;
	pv->set		(a.x+pos.x,a.y+pos.y,a.z+pos.z, clr, lt.x,lt.y);	pv++;
	pv->set		(c.x+pos.x,c.y+pos.y,c.z+pos.z, clr, rb.x,rb.y);	pv++;
	pv->set		(b.x+pos.x,b.y+pos.y,b.z+pos.z,	clr, rb.x,lt.y);	pv++;
}

void CParticleEffect::Render(CBackend& cmd_list, float, u32)
{
	u32			dwOffset,dwCount;
	// Get a pointer to the particles in gp memory
    PAPI::Particle* particles;
    u32 			p_cnt;
    ParticleManager()->GetParticles(m_HandleEffect,particles,p_cnt);

	if(p_cnt>0){
		if (m_Def&&m_Def->m_Flags.is(CPEDef::dfSprite)){
			FVF::LIT* pv_start	= (FVF::LIT*)dxRenderDeviceRender::Instance().Vertex.Lock(p_cnt*4*4,geom->vb_stride,dwOffset);
			FVF::LIT* pv		= pv_start;

			for(u32 i = 0; i < p_cnt; i++){
				PAPI::Particle &m = particles[i];

				Fvector2 lt,rb;
				lt.set			(0.f,0.f);
				rb.set			(1.f,1.f);
				if (m_Def->m_Flags.is(CPEDef::dfFramed)) m_Def->m_Frame.CalculateTC(iFloor(float(m.frame)/255.f),lt,rb);
				float r_x		= m.size.x*0.5f;
				float r_y		= m.size.y*0.5f;
				if (m_Def->m_Flags.is(CPEDef::dfVelocityScale)){
					float speed	= m.vel.magnitude();
					r_x			+= speed*m_Def->m_VelocityScale.x;
					r_y			+= speed*m_Def->m_VelocityScale.y;
				}
				if (m_Def->m_Flags.is(CPEDef::dfAlignToPath)){
					float speed	= m.vel.magnitude();
                    if ((speed<EPS_S)&&m_Def->m_Flags.is(CPEDef::dfWorldAlign)){
                    	Fmatrix	M;  	
                        M.setXYZ			(m_Def->m_APDefaultRotation);
                        if (m_RT_Flags.is(flRT_XFORM)){
                            Fvector p;
                            m_XFORM.transform_tiny(p,m.pos);
	                        M.mulA_43		(m_XFORM);
                            FillSprite		(pv,M.k,M.i,p,lt,rb,r_x,r_y,m.color,m.rot.x);
                        }else{
                            FillSprite		(pv,M.k,M.i,m.pos,lt,rb,r_x,r_y,m.color,m.rot.x);
                        }
                    }else if ((speed>=EPS_S)&&m_Def->m_Flags.is(CPEDef::dfFaceAlign)){
                    	Fmatrix	M;  		M.identity();
                        M.k.div				(m.vel,speed);            
                        M.j.set 			(0,1,0);	if (_abs(M.j.dotproduct(M.k))>.99f)  M.j.set(0,0,1);
                        M.i.crossproduct	(M.j,M.k);	M.i.normalize	();
                        M.j.crossproduct   	(M.k,M.i);	M.j.normalize  ();
                        if (m_RT_Flags.is(flRT_XFORM)){
                            Fvector p;
                            m_XFORM.transform_tiny(p,m.pos);
	                        M.mulA_43		(m_XFORM);
                            FillSprite		(pv,M.j,M.i,p,lt,rb,r_x,r_y,m.color,m.rot.x);
                        }else{
                            FillSprite		(pv,M.j,M.i,m.pos,lt,rb,r_x,r_y,m.color,m.rot.x);
                        }
                    }else{
						Fvector 			dir;
                        if (speed>=EPS_S)	dir.div	(m.vel,speed);
                        else				dir.setHP(-m_Def->m_APDefaultRotation.y,-m_Def->m_APDefaultRotation.x);
                        if (m_RT_Flags.is(flRT_XFORM)){
                            Fvector p,d;
                            m_XFORM.transform_tiny	(p,m.pos);
                            m_XFORM.transform_dir	(d,dir);
                            FillSprite	(pv,p,d,lt,rb,r_x,r_y,m.color,m.rot.x);
                        }else{
                            FillSprite	(pv,m.pos,dir,lt,rb,r_x,r_y,m.color,m.rot.x);
                        }
                    }
				}else{
					if (m_RT_Flags.is(flRT_XFORM)){
						Fvector p;
						m_XFORM.transform_tiny	(p,m.pos);
						FillSprite	(pv,RDEVICE.vCameraTop,RDEVICE.vCameraRight,p,lt,rb,r_x,r_y,m.color,m.rot.x);
					}else{
						FillSprite	(pv,RDEVICE.vCameraTop,RDEVICE.vCameraRight,m.pos,lt,rb,r_x,r_y,m.color,m.rot.x);
					}
				}
			}
			dwCount 			= u32(pv-pv_start);
			dxRenderDeviceRender::Instance().Vertex.Unlock(dwCount,geom->vb_stride);
			if (dwCount)    
			{
#ifndef _EDITOR
				CHudInitializer initalizer(cmd_list, false);
				if (GetHudMode())
				{
					initalizer.SetHudMode();
					RImplementation.rmNear(cmd_list);
					ApplyTexgen(cmd_list, initalizer.GetFullTransform());
				}
#endif

				cmd_list.set_xform_world	(Fidentity);
				cmd_list.set_Geometry		(geom);

                cmd_list.set_CullMode		(m_Def->m_Flags.is(CPEDef::dfCulling)?(m_Def->m_Flags.is(CPEDef::dfCullCCW)?CULL_CCW:CULL_CW):CULL_NONE);
				cmd_list.Render	   		(D3DPT_TRIANGLELIST,dwOffset,0,dwCount,0,dwCount/2);
                cmd_list.set_CullMode		(CULL_CCW	);
#ifndef _EDITOR
				if(GetHudMode())
				{
					RImplementation.rmNormal(cmd_list);
					initalizer.SetDefaultMode();
					ApplyTexgen(cmd_list, initalizer.GetFullTransform());
				}
#endif
			}
		}
	}
}

#endif  // _EDITOR
