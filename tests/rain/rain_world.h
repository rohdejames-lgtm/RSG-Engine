// What Rain.cpp and perlin.cpp ask for, around the engine's own collision mesh and mathematics
#pragma once
#define CRandom stand_in_CRandom // the engine's own comes below; only random_dir uses this one
#define Random stand_in_Random
#include "../xrCDB/world.h"
#undef CRandom
#undef Random
#define ICN __attribute__((noinline))
#include "../xrCore/_random.h"

struct rain_device { Fvector vCameraPosition, vCameraDirection; float fTimeGlobal = 0, fTimeDelta = 0; u32 dwTimeGlobal = 0, dwTimeDelta = 0, dwFrame = 1; };
extern rain_device the_rain_device;
#undef Device
#define Device the_rain_device
inline int iFloor_(float x) { return int(std::floor(x)); }
#define _powf std::pow
template <class T> T clampr(const T& v, const T& a, const T& b) { return v < a ? a : v > b ? b : v; }
inline double clampr(double v, double a, double b) { return v < a ? a : v > b ? b : v; }
inline void Msg_(...) {}
struct xrCriticalSectionGuard { xrCriticalSection& s; xrCriticalSectionGuard(xrCriticalSection* c) : s(*c) { s.Enter(); } ~xrCriticalSectionGuard() { s.Leave(); } };

struct light_sum { float cube[6]; float* get_luminocity_hemi_cube() { return cube; } };
struct rain_object : CObject { light_sum* renderable_ROS() { return nullptr; } };
struct rain_space { BOOL RayPick(const Fvector& s, const Fvector& d, float range, collide::rq_target tgt, collide::rq_result& R, CObject* ignore);
	BOOL RayPickAmong(const Fvector& s, const Fvector& d, float range, collide::rq_target tgt, collide::rq_result& R, CObject* ignore, const spatial_ray_answers& objects, u32 ray);
	static u32 spatial_types(collide::rq_target t) { return CObjectSpace::spatial_types(t); }
};
struct rain_level { rain_space ObjectSpace; bool bReady = true; rain_object* CurrentViewEntity() { return nullptr; } };
extern rain_level* the_rain_level;
#define CObject rain_object
#define g_pGameLevel the_rain_level

struct weather { float wind_direction = 0, wind_velocity = 0, rain_density = 0; Fvector rain_color; };
struct environment { weather* CurrentEnv; };
struct game_persistent { environment env; bool ssfx_rain = true; environment& Environment() { return env; } float OnRainSound(const char*) { return 1; } };
extern game_persistent* g_pGamePersistent;

enum { st_Effect, sg_Undefined, sm_Looped };
struct rain_sound
{
	struct source { const char* file_name() { return ""; } };
	void create(const char*, int, int) {} void destroy() {} source* _handle() { return nullptr; } void play(int, int) {} void stop() {}
	void set_position(const Fvector&) {} void set_range(float, float) {} void set_volume(float) {} void* _feedback() { return nullptr; }
};
typedef rain_sound ref_sound;
class CEffect_Rain;
class IRainRender { public: Fsphere bounds{{0, 0, 0}, .1f}; const Fsphere& GetDropBounds() const { return bounds; } void Render(CEffect_Rain&) {} void Start(CEffect_Rain&) {} void Finish() {} };
template <> class FactoryPtr<IRainRender> { public: IRainRender r; IRainRender* operator->() { return &r; } const IRainRender* operator->() const { return &r; } };
