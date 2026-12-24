// Stand-ins for what ParticleRenderStream uses from the engine
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <xmmintrin.h>
#include <emmintrin.h>

typedef uint32_t u32;
typedef uint16_t u16;
#define IC inline
#define __forceinline inline
#define EPS_S 0.0000001f
#define TRUE 1
#define FALSE 0
namespace std { using ::sinf; using ::cosf; }
template <class T> T _sqr(T a) { return a * a; }
inline float _abs(float a) { return std::fabs(a); }
inline float _sin(float a) { return ::sinf(a); }
inline float _cos(float a) { return ::cosf(a); }
inline int iFloor(float a) { return int(std::floor(a)); }
template <class T> void clamp(T& v, T lo, T hi) { if (v < lo) v = lo; else if (v > hi) v = hi; }

struct Fvector2 { float x, y; void set(float a, float b) { x = a; y = b; } };
struct Fvector
{
	float x, y, z;
	Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	Fvector& set(const Fvector& v) { *this = v; return *this; }
	Fvector& add(const Fvector& a, const Fvector& b) { return set(a.x + b.x, a.y + b.y, a.z + b.z); }
	Fvector& sub(const Fvector& a, const Fvector& b) { return set(a.x - b.x, a.y - b.y, a.z - b.z); }
	Fvector& invert(const Fvector& a) { return set(-a.x, -a.y, -a.z); }
	Fvector& div(const Fvector& a, float s) { return set(a.x / s, a.y / s, a.z / s); }
	Fvector& inertion(const Fvector& p, float v) { const float i = 1.f - v; return set(v * x + i * p.x, v * y + i * p.y, v * z + i * p.z); }
	float dotproduct(const Fvector& a) const { return x * a.x + y * a.y + z * a.z; }
	Fvector& crossproduct(const Fvector& a, const Fvector& b) { return set(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
	Fvector& normalize() { const float m = 1.f / std::sqrt(dotproduct(*this)); return set(x * m, y * m, z * m); }
	Fvector& setHP(float h, float p) { return set(-::cosf(p) * ::sinf(h), ::sinf(p), ::cosf(p) * ::cosf(h)); }
	float distance_to_sqr(const Fvector& a) const { return _sqr(x - a.x) + _sqr(y - a.y) + _sqr(z - a.z); }
};
struct Fmatrix
{
	Fvector i; float _14; Fvector j; float _24; Fvector k; float _34; Fvector c; float _44;
	void identity() { i.set(1, 0, 0); j.set(0, 1, 0); k.set(0, 0, 1); c.set(0, 0, 0); _14 = _24 = _34 = 0; _44 = 1; }
	void transform_dir(Fvector& d, const Fvector& v) const
	{
		const Fvector r = { v.x * i.x + v.y * j.x + v.z * k.x, v.x * i.y + v.y * j.y + v.z * k.y, v.x * i.z + v.y * j.z + v.z * k.z };
		d = r;
	}
	void transform_tiny(Fvector& d, const Fvector& v) const { Fvector r; transform_dir(r, v); d.add(r, c); }
	void setXYZ(const Fvector& a) { identity(); i.set(::cosf(a.y), 0, -::sinf(a.y)); k.set(::sinf(a.y), 0, ::cosf(a.y)); }
	void mulA_43(const Fmatrix& a) { Fvector t; a.transform_dir(t, i); i = t; a.transform_dir(t, j); j = t; a.transform_dir(t, k); k = t; a.transform_tiny(t, c); c = t; }
};
inline u32 color_rgba_f(float r, float g, float b, float a)
{
	return (u32(a * 255) & 255) << 24 | (u32(r * 255) & 255) << 16 | (u32(g * 255) & 255) << 8 | (u32(b * 255) & 255);
}
struct Flags { u32 f; bool is(u32 m) const { return (f & m) == m; } };

namespace FVF { struct LIT { Fvector p; u32 color; Fvector2 t; void set(float x, float y, float z, u32 c, float u, float v) { p.set(x, y, z); color = c; t.set(u, v); } }; }
namespace PAPI
{
	struct Rotation { float x; void set(const Rotation& r) { x = r.x; } void inertion(const Rotation& p, float v) { x = v * x + (1.f - v) * p.x; } };
	struct Particle { Rotation rot, rotI; Fvector pos, posI, posB, vel, velI, size, sizeI; float colorR, colorG, colorB, colorA, age; u16 frame, flags; };
}
struct CPEDef
{
	enum { dfFramed = 1, dfVelocityScale = 2, dfAlignToPath = 4, dfWorldAlign = 8, dfFaceAlign = 16 };
	Flags m_Flags;
	Fvector m_VelocityScale, m_APDefaultRotation;
	struct { void CalculateTC(int f, Fvector2& lt, Fvector2& rb) const { lt.set((f % 8) * .125f, (f / 8) * .125f); rb.set(lt.x + .125f, lt.y + .125f); } } m_Frame;
};
struct CParticleEffect { enum { flRT_XFORM = 4, flRT_LiveUpdate = 16 }; Flags m_RT_Flags; CPEDef* m_Def; Fmatrix m_XFORM; };
struct { float fTimeDelta; Fvector vCameraPosition, vCameraDirection, vCameraTop, vCameraRight; } Device;
#define RDEVICE Device
struct EnvDesc { float fog_distance; };
struct Env { EnvDesc* CurrentEnv; };
struct Persistent { Env env; Env& Environment() { return env; } };
static EnvDesc env_desc;
static Persistent persistent = { { &env_desc } };
static Persistent* g_pGamePersistent = &persistent;
