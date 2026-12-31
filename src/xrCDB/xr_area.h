#pragma once

//#include "xr_collide_form.h"
#include "xr_collide_defs.h"

#include "../xrCore/intrusive_ptr.h"

// refs
class ISpatial;
using ISpatialShared = intrusive_ptr<ISpatial>;
class spatial_ray_answers;

class ICollisionForm;
class CObject;
namespace rsg::wm14_wall_intact { class Staging; }

#include "../Include/xrRender/FactoryPtr.h"
#include "../Include/xrRender/ObjectSpaceRender.h"
#include "xrXRC.h"

#include "xrcdb.h"

//-----------------------------------------------------------------------------------------------------------
//Space Area
//-----------------------------------------------------------------------------------------------------------
struct hdrCFORM;

extern XRCDB_API int g_sight_rays; // console variable sight_rays

class XRCDB_API CObjectSpace
{
private:
	friend class rsg::wm14_wall_intact::Staging;
	void AdoptReadyWallIntactPreview(CDB::MODEL& candidate, Fbox bounds) noexcept;

	CDB::MODEL Static;
	Fbox m_BoundingVolume;
public:
#ifdef DEBUG
	FactoryPtr<IObjectSpaceRender> *m_pRender;
#endif
private:
	BOOL _RayTest(const Fvector& start, const Fvector& dir, float range, collide::rq_target tgt,
	              collide::ray_cache* cache, CObject* ignore_object);
	BOOL _RayPick(const Fvector& start, const Fvector& dir, float range, collide::rq_target tgt, collide::rq_result& R,
	              CObject* const* ignore_objects, u32 ignore_count);
	BOOL _RayQuery(collide::rq_results& dest, const collide::ray_defs& rq, collide::rq_callback* cb, LPVOID user_data,
	               collide::test_callback* tb, CObject* ignore_object);
	BOOL _RayQuery2(collide::rq_results& dest, const collide::ray_defs& rq, collide::rq_callback* cb, LPVOID user_data,
	                collide::test_callback* tb, CObject* ignore_object, collide::rq_results* static_hits = nullptr,
	                const spatial_ray_answers* objects = nullptr, u32 ray = 0);
	BOOL _RayQuery3(collide::rq_results& dest, const collide::ray_defs& rq, collide::rq_callback* cb, LPVOID user_data,
	                collide::test_callback* tb, CObject* ignore_object);
public:
	CObjectSpace();
	~CObjectSpace();

	void Load(CDB::build_callback build_callback);
	void Load(LPCSTR path, LPCSTR fname, CDB::build_callback build_callback);
	// tree_cache: file to keep the collision tree in between runs, 0 = build it every time
	void Load(IReader* R, CDB::build_callback build_callback, LPCSTR tree_cache = 0);
	void Create(Fvector* verts, CDB::TRI* tris, const hdrCFORM& H, CDB::build_callback build_callback, bool init_bounds = true);
	// Occluded/No
	BOOL RayTest(const Fvector& start, const Fvector& dir, float range, collide::rq_target tgt,
	             collide::ray_cache* cache, CObject* ignore_object);

	// Game raypick (nearest) - returns object and addititional params
	BOOL RayPick(const Fvector& start, const Fvector& dir, float range, collide::rq_target tgt, collide::rq_result& R,
	             CObject* ignore_object);
	BOOL RayPick(const Fvector& start, const Fvector& dir, float range, collide::rq_target tgt, collide::rq_result& R,
				 xr_vector<CObject*>& ignore_objects);

	// General collision query
	BOOL RayQuery(collide::rq_results& dest, const collide::ray_defs& rq, collide::rq_callback* cb, LPVOID user_data,
	              collide::test_callback* tb, CObject* ignore_object);
	BOOL RayQuery(collide::rq_results& dest, ICollisionForm* target, const collide::ray_defs& rq);
	// The static part of RayQuery alone: what the ray hits on the level mesh, in the order RayQuery collects it.
	// Reads only the mesh, with the calling thread's collider, so several threads may call it at once
	void RayQueryStatic(collide::rq_results& dest, const collide::ray_defs& rq);
	// RayQuery with the static part taken from static_hits: RayQueryStatic of the very same ray
	BOOL RayQueryWithStatic(collide::rq_results& dest, const collide::ray_defs& rq, collide::rq_results& static_hits,
	                        collide::rq_callback* cb, LPVOID user_data, collide::test_callback* tb,
	                        CObject* ignore_object);

	// RayQuery for callbacks that return FALSE at a static triangle that is opaque, at the latest: what lies behind
	// the nearest such triangle is not collected. The callback gets the same hits in the same order.
	// sight_rays: 0 = plain RayQuery, 1 = this, 2 = both, differences are counted in the log
	// objects: see spatial_types
	BOOL RayQuerySight(collide::rq_results& dest, const collide::ray_defs& rq, collide::rq_callback* cb,
	                   LPVOID user_data, collide::test_callback* tb, CObject* ignore_object, CDB::tri_opaque* opaque,
	                   const spatial_ray_answers* objects = nullptr, u32 ray = 0);

	// For several rays from about the same place, g_SpatialSpace->q_rays finds the moving objects of all of them at
	// once: masks[0] is this function's answer for the target of the rays. Its answers and the number of the ray are
	// then given to the query, which does not search again
	static u32 spatial_types(collide::rq_target tgt);
	// RayPick with the moving objects found already
	BOOL RayPickAmong(const Fvector& start, const Fvector& dir, float range, collide::rq_target tgt,
	                  collide::rq_result& R, CObject* ignore_object, const spatial_ray_answers& objects, u32 ray);

	bool BoxQuery(Fvector const& box_center,
	              Fvector const& box_z_axis,
	              Fvector const& box_y_axis,
	              Fvector const& box_sizes,
	              xr_vector<Fvector>* out_tris);

	int GetNearest(xr_vector<CObject*>& q_nearest, ICollisionForm* obj, float range);
	int GetNearest(xr_vector<CObject*>& q_nearest, const Fvector& point, float range, CObject* ignore_object);
	int GetNearest(xr_vector<ISpatialShared>& q_spatial, xr_vector<CObject*>& q_nearest, const Fvector& point, float range,
	               CObject* ignore_object);

	// The static triangle with a number that a query gave (rq_result::element, RESULT::id), by value.
	// None (found() is false) when its page has been unloaded since. docs/TRI_USERS.md
	CDB::StaticTri resolve_tri(int id) const
	{
		CDB::StaticTri tri;
		Static.resolve(id, tri);
		return tri;
	}
	CDB::MODEL* GetStaticModel() { return &Static; }

	const Fbox& GetBoundingVolume() { return m_BoundingVolume; }

	// Debugging
#ifdef DEBUG
	void dbgRender();
#endif
};
