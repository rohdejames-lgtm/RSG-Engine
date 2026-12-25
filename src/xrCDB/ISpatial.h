#pragma once

#include <memory>
#include "../xrCore/xrPool.h"

#include "xr_collide_defs.h"
#include "../xrCore/intrusive_ptr.h"

/*
Requirements:
0. Generic
	* O(1) insertion
		- radius completely determines	"level"
		- position completely detemines "node"
	* O(1) removal
	* 
1. Rendering
	* Should live inside spatial DB
	* Should have at least "bounding-sphere" or "bounding-box"
	* Should have pointer to "sector" it lives in
	* Approximate traversal order relative to point ("camera")
2. Spatial queries
	* Should live inside spatial DB
	* Should have at least "bounding-sphere" or "bounding-box"
*/


const float c_spatial_min = 8.f;
// Half size of the tree. The walkers keep 7 waiting nodes for every halving down to c_spatial_min in a stack
// of 96: 8 halvings from the default, 12 from the largest
const float c_spatial_bounds_default = 1024.f;
const float c_spatial_bounds_max = 16384.f;
const float c_spatial_bounds_margin = 64.f;

//////////////////////////////////////////////////////////////////////////
enum
{
	STYPE_RENDERABLE = (1 << 0),
	STYPE_LIGHTSOURCE = (1 << 1),
	STYPE_COLLIDEABLE = (1 << 2),
	STYPE_VISIBLEFORAI = (1 << 3),
	STYPE_REACTTOSOUND = (1 << 4),
	STYPE_PHYSIC = (1 << 5),
	STYPE_OBSTACLE = (1 << 6),
	STYPE_SHAPE = (1 << 7),
	STYPE_LIGHTSOURCEHEMI = (1 << 8),
	STYPE_RENDERABLESHADOW = (1 << 9),
	STYPE_PARTICLE = (1 << 10),
#ifdef SPATIAL_CHANGE
	STYPE_FEELVISIONIGNORE = (1 << 11),
#endif
	STYPE_GLOW = (1 << 12)
};

//////////////////////////////////////////////////////////////////////////
// Comment: 
//		ordinal objects			- renderable?, collideable?, visibleforAI?
//		physical-decorations	- renderable, collideable
//		lights					- lightsource
//		particles(temp-objects)	- renderable
//		glow					- renderable
//		sound					- ???
//////////////////////////////////////////////////////////////////////////
//class 				IRender_Sector;
//class 				ISpatial;
//class 				ISpatial_NODE;
//class 				ISpatial_DB;

//////////////////////////////////////////////////////////////////////////
// Fast type conversion
//class 			CObject;
//class 			IRenderable;
//class 			IRender_Light;
//
//namespace Feel { class Sound; }

class 				CPHObject;
class 				CGlow;

#include <variant>
class ISpatialOwner;

//////////////////////////////////////////////////////////////////////////
class ISpatial_NODE;
class IRender_Sector;
class ISpatial_DB;
class ICollidable;

namespace Feel
{
	class Sound;
}

class IRenderable;
class IRender_Light;

class XRCDB_API ISpatial:
	public intrusive_base_strict
{
	friend class ISpatialOwner;
public:
	struct SpatialData
	{
		u32 type = 0;
		Fsphere sphere = {};

		// Cached node center for TBV optimization
		Fvector node_center = {};
		Fvector last_sector_point = {0.f,0.f,0.f};
		// Cached node bounds for TBV optimization
		float node_radius=EPS;

		// Cached parent node for "empty-members" optimization
		ISpatial_NODE* node_ptr = nullptr;
		IRender_Sector* sector = nullptr;

		// allow different spaces
		ISpatial_DB* space = nullptr;

		// Slot in node_ptr->items, kept by ISpatial_NODE (AOE Remade, 8771d6ac)
		u32 items_idx = u32(-1);
	};

	SpatialData spatial;

private:
	ISpatialOwner* RawOwner = nullptr;

public:
	BOOL spatial_inside		()			;

private:
	void	Register();
	void	Unregister();

	void	Move();
	Fvector SectorPoint();

public:
	Fvector OwnerSectorPoint();
	void OwnerReset(ISpatialOwner* ptr) { RawOwner = ptr; };

	void spatial_updatesector();

	CObject*		dcast_CObject		();
	ICollidable* dcast_Collidable();
	Feel::Sound*	dcast_FeelSound		();
	IRenderable*	dcast_Renderable	();
	IRender_Light*	dcast_Light			();
	CPHObject*		dcast_CPHObject		();
	CGlow*			dcast_CGlow			();

	// demonized: Check if eligible for bone calc optimizations
	bool canOptimizeCalculateBones = true;

	ISpatial(ISpatial_DB* space, ISpatialOwner* TypeObject);
protected:
	virtual ~ISpatial();
};

using ISpatialShared = intrusive_ptr<ISpatial>;

class ISpatialOwner
{
public:
	ISpatialShared SpatialComponent;

public:
	virtual void spatial_create(ISpatial_DB* db, ISpatialOwner* owner, u32 type) { SpatialComponent = xr_new<ISpatial>(db, owner); SpatialComponent->spatial.type = type; }
	virtual void spatial_register() { SpatialComponent->Register(); };
	virtual void spatial_unregister() { SpatialComponent->Unregister(); };

	virtual void	spatial_move() { SpatialComponent->Move(); };
	virtual Fvector	spatial_sector_point() { return SpatialComponent->SectorPoint(); }

	
	virtual CObject*		dcast_CObject		() { return nullptr; };
	virtual ICollidable* dcast_Collidable() { return nullptr; }
	virtual Feel::Sound*	dcast_FeelSound		() { return nullptr; };
	virtual IRenderable*	dcast_Renderable	() { return nullptr; };
	virtual IRender_Light*	dcast_Light			() { return nullptr; };
	virtual CPHObject*		dcast_CPHObject		() { return nullptr; };
	virtual CGlow*			dcast_CGlow			() { return nullptr; };

	virtual ~ISpatialOwner() { SpatialComponent->OwnerReset(nullptr); }
};

//////////////////////////////////////////////////////////////////////////
//class ISpatial_NODE;
class ISpatial_NODE
{
public:
	using ptrt = ptrdiff_t;
public:
	// parent node for "empty-members" optimization
	ISpatial_NODE* parent;
	// children nodes
	ISpatial_NODE* children[8];
	// own items
	xr_vector<ISpatialShared> items;
	// place in ISpatial_DB::nodes
	u32 nodes_idx = u32(-1);
public:
	void						_init			(ISpatial_NODE* _parent);
	void						_remove			(ISpatialShared _S);
	void						_insert			(ISpatialShared _S);

	BOOL _empty()
	{
		return items.empty() && (
			0 == (
				ptrt(children[0]) | ptrt(children[1]) |
				ptrt(children[2]) | ptrt(children[3]) |
				ptrt(children[4]) | ptrt(children[5]) |
				ptrt(children[6]) | ptrt(children[7])
			)
		);
	}
};

////////////


//template <class T, int granularity>
//class	poolSS;
#ifndef	DLL_API
#	define DLL_API					__declspec(dllimport)
#endif // #ifndef	DLL_API

//////////////////////////////////////////////////////////////////////////
// ISpatial_DB::q_rays: one ray and what it asks for
struct spatial_ray
{
	Fvector start;
	Fvector dir; // of length 1
	float range;
	u32 wants; // bit k: the objects that have all types of masks[k]
	const ISpatial* skip; // an object that is not wanted among those of masks[k], if bit k of skip_for is set
	u32 skip_for;
};

// The objects of all rays of one q_rays call
class spatial_ray_answers
{
	friend class ISpatial_DB;
	friend class spatial_rays_walker;

	struct found
	{
		u32 ray;
		u32 what; // bit k: has all types of masks[k] and the ray wants them
		ISpatial* object;
	};
	xr_vector<ISpatialShared> kept; // every object once: it lives as long as the answers
	xr_vector<found> unsorted, sorted;
	xr_vector<u32> first; // ray -> its first place in sorted, one more at the end

public:
	// f(ISpatial*) for each object of masks[k] on this ray, in the order of q_ray, until f returns false
	template <typename F>
	void each(u32 ray, u32 k, F&& f) const
	{
		for (u32 i = first[ray], end = first[ray + 1]; i != end; ++i)
			if ((sorted[i].what & (1u << k)) && !f(sorted[i].object))
				return;
	}

	void clear()
	{
		kept.clear();
		unsorted.clear();
		sorted.clear();
		first.clear();
	}
};

class XRCDB_API ISpatial_DB
{
private:
	xr_vector<ISpatial_NODE*> nodes;
	// Nodes without a use, with the memory of their lists
	xr_vector<ISpatial_NODE*> free_nodes;
	ISpatialShared					rt_insert_object;
public:
	xrSRWLock db_lock;
	ISpatial_NODE* m_root;
	Fvector m_center;
	float m_bounds;
	u32 stat_nodes;
	u32 stat_objects;
	CStatTimer stat_insert;
	CStatTimer stat_remove;
private:
	IC u32 _octant(u32 x, u32 y, u32 z) { return z * 4 + y * 2 + x; }
	IC u32 _octant(Fvector& base, Fvector& rel)
	{
		u32 o = 0;
		if (rel.x > base.x) o += 1;
		if (rel.y > base.y) o += 2;
		if (rel.z > base.z) o += 4;
		return o;
	}

	ISpatial_NODE* _node_create();
	void _node_destroy(ISpatial_NODE* & P);

	void _insert(ISpatial_NODE* N, Fvector& n_center, float n_radius);
	void _remove(ISpatial_NODE* N, ISpatial_NODE* N_sub);
public:
	ISpatial_DB();
	~ISpatial_DB();

	// managing
	void initialize(Fbox& BB);
	// Half size of the tree for a level box: c_spatial_bounds_default when the box fits in it, otherwise
	// doubled until the box and a margin fit, at most c_spatial_bounds_max
	static float bounds_for(const Fbox& BB);
private:
	void resize(float bounds);
public:
	//void							destroy			();
	void							insert			(ISpatialShared S);
	void							remove			(ISpatialShared S);
	void update(u32 nodes = 8);
	BOOL verify();

public:
	enum
	{
		O_ONLYFIRST = (1 << 0),
		O_ONLYNEAREST = (1 << 1),
		O_ORDERED = (1 << 2),
		O_force_u32 = u32(-1)
	};

	// query
	void							q_ray			(xr_vector<ISpatialShared>& R, u32 _o, u32 _mask_and, const Fvector& _start, const Fvector& _dir, float _range);
	// Many q_ray calls with one walk through the tree and one lock: for every ray the same objects in the same order as
	// q_ray(R, 0, masks[k], start, dir, range) gives, if nothing moves meanwhile. For rays that start near each other
	void							q_rays			(spatial_ray_answers& R, const u32 (&masks)[2], const spatial_ray* rays, u32 count, const ISpatial* skip_all);
	void							q_box			(xr_vector<ISpatialShared>& R, u32 _o, u32 _mask_or, const Fvector& _center, const Fvector& _size);
	void							q_sphere		(xr_vector<ISpatialShared>& R, u32 _o, u32 _mask_or, const Fvector& _center, const float _radius);
	// The game objects (dcast_CObject) without _ignore whose sphere touches this one, in the order of q_sphere and
	// without a reference to any: for callers that no object can be destroyed under, as for q_frustum_objects
	void							q_sphere_objects	(xr_vector<CObject*>& R, u32 _mask_or, const Fvector& _center, const float _radius, const CObject* _ignore);
	void							q_frustum		(xr_vector<ISpatialShared>& R, u32 _o, u32 _mask_or, const CFrustum& _frustum);
	// The game objects (dcast_CObject) among them, in the same order, without a reference to any: for callers that no
	// object can be destroyed under, like everything the game thread and its tasks do
	void							q_frustum_objects	(xr_vector<CObject*>& R, u32 _mask_or, const CFrustum& _frustum);
};

XRCDB_API extern ISpatial_DB* g_SpatialSpace;
XRCDB_API extern ISpatial_DB* g_SpatialSpacePhysic;
XRCDB_API extern ISpatial_DB* g_SpatialSpaceLights;
