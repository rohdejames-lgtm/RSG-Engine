// The parts of the engine that Feel_Vision.cpp, xr_collide_form.cpp, xr_area_raypick.cpp and ik_foot_collider.cpp ask for
#pragma once
#include "stand_in.h"
#define ZeroMemory(p, n) memset(p, 0, n)
#define CopyMemory memcpy
#define _fpclass fpclassify
#define DLL_PROCESS_ATTACH 1
#define DLL_THREAD_ATTACH 2
#define DLL_THREAD_DETACH 3
#define DLL_PROCESS_DETACH 0
#define MOVEFILE_REPLACE_EXISTING 1
#define VPUSH(a) (a).x, (a).y, (a).z
#define SPATIAL_CHANGE
#define D3DCOLOR_XRGB(r, g, b) 0
#define MAX_OF(x, on_x, y, on_y, z, on_z) do { if ((x) > (y)) { if ((x) > (z)) { on_x; } else { on_z; } } else if ((y) > (z)) { on_y; } else { on_z; } } while (0)
inline bool positive(float f) { return f >= 0; }
struct Flags32
{
	u32 flags;
	void assign(u32 f) { flags = f; }
	bool is(u32 m) const { return (flags & m) == m; }
	bool is_any(u32 m) const { return (flags & m) != 0; }
	void set(u32 m, BOOL on) { if (on) flags |= m; else flags &= ~m; }
};
#define xr_stdcall
#define xr_strlen strlen
#define DEFINE_VECTOR_(T)
inline bool MoveFileExA(const char* a, const char* b, int) { return !rename(a, b); }
inline void DeleteFileA(const char* a) { remove(a); }
template <class... T> void strconcat(int, char* d, const T*... s) { *d = 0; (strcat(d, s), ...); }
inline u32 crc32(const void*, u32, u32) { return 0; }
struct xr_task_group { void wait() {} };
template <class T> T Sin(T a) { return std::sin(a); }
template <class T> T Cos(T a) { return std::cos(a); }
#define flt_min (-FLT_MAX) // as in xrCore/_types.h
#include "Opcode.h"
#undef Log
#define Log(...)


#undef _abs // it is a function of its own there
template <class T> T _abs(T a) { return std::fabs(a); }
#include "../xrCore/_vector3d_ext.h"
#include "../xrCDB/ISpatial.h"
#include "../xrCDB/xr_collide_defs.h"

class IRender_Sector;
struct IRender { IRender_Sector* detectSector(const Fvector&) { return nullptr; } };
extern IRender* Render;
class CObject; class CGameObject; class CEntityAlive; class ICollisionForm; class script_attachment;
class ICollidable { public: struct { ICollisionForm* model = nullptr; } collidable; virtual ~ICollidable() {} };
class CFrustum { public: void CreateFromMatrix(Fmatrix&, u32) {} void CreateFromPlanes(Fplane*, int) {} };
#define FRUSTUM_P_LRTB 0
#define FRUSTUM_P_FAR 0
template <class T> class FactoryPtr {};
class IObjectSpaceRender {};
struct IReader; struct hdrCFORM;
struct vis_data { Fsphere sphere; Fbox box; };

struct xrCriticalSection { std::recursive_mutex m; void Enter() { m.lock(); } void Leave() { m.unlock(); } };
struct xrCriticalSectionTryGuard
{
	xrCriticalSection& s; bool owns;
	xrCriticalSectionTryGuard(xrCriticalSection& _s) : s(_s), owns(_s.m.try_lock()) {}
	~xrCriticalSectionTryGuard() { if (owns) s.m.unlock(); }
	bool owns_lock() const { return owns; }
};

struct SBoneShape
{
	enum EShapeType { stNone, stBox, stSphere, stCylinder };
	enum { sfNoPickable = 1 };
	struct { u16 f = 0; bool is(u16 m) const { return (f & m) == m; } } flags;
	u16 type = stNone;
	Fobb box; Fsphere sphere; Fcylinder cylinder;
};
struct CBoneData { SBoneShape shape; u16 game_mtl_idx = 0; };

class IKinematics;
class IRenderVisual
{
public:
	vis_data vis;
	virtual ~IRenderVisual() {}
	vis_data& getVisData() { return vis; }
	virtual IKinematics* dcast_PKinematics() { return nullptr; }
};
class IKinematics : public IRenderVisual
{
public:
	struct pick_result { Fvector normal; float dist; Fvector tri[3]; };
	xrCriticalSection UCalc_Mutex;
	std::vector<CBoneData> bones; std::vector<Fmatrix> transforms; u64 visible = 0;
	IKinematics* dcast_PKinematics() override { return this; }
	u64 LL_GetBonesVisible() { return visible; }
	u16 LL_BoneCount() { return u16(bones.size()); }
	bool LL_GetBoneVisible(u16 i) { return visible >> i & 1; }
	CBoneData& LL_GetData(u16 i) { return bones[i]; }
	Fmatrix& LL_GetTransform(u16 i) { return transforms[i]; }
	bool PickBone(const Fmatrix& parent, pick_result& r, float dist, const Fvector& start, const Fvector& dir, u16 bone)
	{
		Fvector c; parent.transform_tiny(c, transforms[bone].c); float d = dist;
		if (!Fsphere{c, .3f}.intersect(start, dir, d)) return false;
		r.dist = d; r.normal.set(0, 1, 0); r.tri[0] = r.tri[1] = r.tri[2] = c; return true;
	}
};
inline IKinematics* PKinematics(IRenderVisual* v) { return v ? v->dcast_PKinematics() : nullptr; }

class CObject : public ISpatialOwner, public ICollidable
{
public:
	Fmatrix xform = Fidentity; IKinematics* visual = nullptr; xr_string name;
	Fmatrix& XFORM() { return xform; }
	Fvector& Position() { return xform.c; }
	IRenderVisual* Visual() { return visual; }
	ICollisionForm* CFORM() { return collidable.model; }
	const xr_string& cName() { return name; }
	const xr_string& cNameVisual() { return name; }
	void Center(Fvector& c) { xform.transform_tiny(c, visual->vis.sphere.P); }
	float Radius() { return visual->vis.sphere.R; }
	bool getDestroy() const { return false; }
	virtual CObject* dcast_CObject() override { return this; }
	virtual ICollidable* dcast_Collidable() override { return this; }
	Fvector get_new_local_point_on_mesh(u16& bone_id);
	Fvector get_last_local_point_on_mesh(const Fvector& p, u16 bone_id);
};
class CGameObject : public CObject { public: bool alive = false; CEntityAlive* cast_entity_alive() { return alive ? (CEntityAlive*)this : nullptr; } };

#include "../xrCDB/xr_area.h"
struct device { u32 dwFrame = 1; };
extern device the_device;
#define Device the_device
struct relcases { template <class... A> void relcase_register(A...) {} };
class IGameLevel { public: CObjectSpace ObjectSpace; };
extern IGameLevel* g_pGameLevel;
inline IGameLevel& Level() { return *g_pGameLevel; }
extern int g_sight_rays;

struct SGameMtl
{
	enum { flPassable = 1, flActorObstacle = 2, flClimable = 4 };
	struct { u32 f = 0; bool test(u32 m) const { return (f & m) != 0; } } Flags;
	float fVisTransparencyFactor = 0;
};
struct materials { std::vector<SGameMtl> all; SGameMtl* GetMaterialByIdx(u16 i) { return &all[i]; } };
extern materials GMLib;

class pure_relcase { public: template <class T> pure_relcase(T) {} };
class pure_relcase_visual { public: template <class T> pure_relcase_visual(T) {} };
