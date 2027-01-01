#pragma once

#include "../xrcdb/ispatial.h"
#include "PHItemList.h"
#include "PHIsland.h"
typedef u32 CLClassBits;
typedef u32 CLBits;
class ISpatial;

using qResultVec = xr_vector<ISpatialShared>;
using qResultIt = qResultVec::iterator;
class CPHObject;
class CPHUpdateObject;
class CPHMoveStorage;
class CPHSynchronize;

typedef void CollideCallback(CPHObject* obj1, CPHObject* obj2, dGeomID o1, dGeomID o2);
#ifdef		DEBUG
class IPhysicsShellHolder;
#endif
class CPHObject:
	public ISpatialOwner
{
#ifdef DEBUG
	friend struct SPHObjDBGDraw;
#endif
	DECLARE_PHLIST_ITEM(CPHObject)

	Flags8 m_flags;

	enum
	{
		st_activated =(1 << 0),
		st_freezed =(1 << 1),
		st_dirty =(1 << 2),
		st_net_interpolation =(1 << 3),
		fl_ray_motions =(1 << 4),
		st_recently_deactivated =(1 << 5),
		is_deadbody =(1 << 6),
		fl_collision_disable =(1 << 7)
	};

	CPHIsland m_island;
	CLBits m_collide_bits;
	u8 m_check_count;
	u64 m_heap_driven_step; // see SetHeapDriven
	_flags<CLClassBits> m_collide_class_bits;

public:
	enum ECastType
	{
		tpNotDefinite,
		tpShell,
		tpCharacter,
		tpStaticShell
	};

protected:
	Fvector AABB;
protected:

	virtual dGeomID dSpacedGeom() =0;
	virtual void get_spatial_params() =0;
	virtual void spatial_register();
	void SetRayMotions() { m_flags.set(fl_ray_motions,TRUE); }
	void UnsetRayMotions() { m_flags.set(fl_ray_motions,FALSE); }

	void SetPrefereExactIntegration() { m_island.SetPrefereExactIntegration(); }
	void SetForceExactIntegration() { m_island.SetForceExactIntegration(); }


	CPHObject* SelfPointer() { return this; }
public:
	IC BOOL IsRayMotion() { return m_flags.test(fl_ray_motions); }
	void IslandReinit() { m_island.Unmerge(); }
	void IslandStep(dReal step) { m_island.Step(step); }
	void MergeIsland(CPHObject* obj) { m_island.Merge(&obj->m_island); }
	CPHIsland& Island() { return m_island; }
	dWorldID DActiveWorld() { return m_island.DActiveWorld(); }
	CPHIsland* DActiveIsland() { return m_island.DActiveIsland(); }
	dWorldID DWorld() { return m_island.DWorld(); }

	virtual void FreezeContent();
	virtual void UnFreezeContent();
	virtual void EnableObject(CPHObject* obj);
	virtual bool DoCollideObj();
	// nothing_met: DoCollideObj has just found no contact at all in this place, so that collision is not done again
	virtual bool step_single(dReal step, bool nothing_met = false);
	void reinit_single();
	void step_prediction(float time);
	void step(float time);
	virtual void PhDataUpdate(dReal step) =0;
	virtual void PhTune(dReal step) =0;
	virtual void spatial_move();
	virtual void spatial_unregister();
	virtual void InitContact(dContact* c, bool& do_collide, u16 /*material_idx_1*/, u16 /*material_idx_2*/) =0;

	virtual void CutVelocity(float l_limit, float a_limit)
	{
	};

	void Freeze();
	void UnFreeze();
	IC bool IsFreezed() { return !!(m_flags.test(st_freezed)); }
	void NetInterpolationON() { m_flags.set(st_net_interpolation,TRUE); }
	void NetInterpolationOFF() { m_flags.set(st_net_interpolation,TRUE); }
	bool NetInterpolation() { return !!(m_flags.test(st_net_interpolation)); }
	virtual u16 get_elements_number() = 0;
	virtual CPHSynchronize* get_element_sync(u16 element) = 0;
	//virtual void StepFrameUpdate(dReal step)=0;


	CPHObject();
	void activate();
	IC bool is_active() const { return !!m_flags.test(st_activated)/*b_activated*/; }
	void deactivate();
	void put_in_recently_deactivated();
	void remove_from_recently_deactivated();
	// Fell asleep while it was held over ground that was not loaded: wakes it. False: it lies on something, or is awake
	bool wake_held();
	bool asleep_in_hold();
	void hold_moved(); // put elsewhere: a hold goes on at the height where it is now
	void mark_held(); // as if it had fallen asleep in a hold: restored from a save that says so
	// The ground under it has come: it starts to fall, slow as a body at rest. Its sleep counter starts again
	virtual void hold_ended() { ; }
	void check_recently_deactivated();
	void collision_disable();
	void collision_enable();
	virtual void ClearRecentlyDeactivated() { ; }
	virtual void Collide();
	virtual void near_callback(CPHObject* obj) { ; }
	virtual void RMotionsQuery(qResultVec& res) { ; }
	virtual CPHMoveStorage* MoveStorage() { return NULL; }
	virtual ECastType CastType() { return tpNotDefinite; }

	void SetDeadBody() { m_flags.set(is_deadbody, TRUE); }
	IC bool IsDeadBody() const { return !!m_flags.test(is_deadbody); }
	// ph_heap_wake_speed: up to this physics step the object does not count as lying still, whatever its speed: a touch
	// has just woken it (it starts with speed 0), or something pulls, holds or pushes it. Not saved, not seen by scripts
	IC void SetHeapDriven(u64 step) { if (m_heap_driven_step < step) m_heap_driven_step = step; }
	IC bool IsHeapDriven(u64 step) const { return m_heap_driven_step >= step; }

	virtual void vis_update_activate()
	{
	}

	virtual void vis_update_deactivate()
	{
	}

#ifdef		DEBUG
virtual		IPhysicsShellHolder	*ref_object					()										=0;
#endif

	IC CLBits& collide_bits() { return m_collide_bits; }
	IC _flags<CLClassBits>& collide_class_bits() { return m_collide_class_bits; }
	IC const CLBits& collide_bits() const { return m_collide_bits; }
	IC const _flags<CLClassBits>& collide_class_bits() const { return m_collide_class_bits; }
	void CollideDynamics();
	virtual CPHObject* dcast_CPHObject() override { return this; }

private:
	friend class CPHNearObjects;
	void near_objects_changed();
};

// As long as it lives, the collisions of one object with others share one search of the spatial tree, see
// PHNearSearch.h. margin: how far the object will get, more than that costs a search as before. Same thread as the
// collisions, no physics step meanwhile
class CPHNearObjects
{
public:
	CPHNearObjects(CPHObject& object, float margin);
	~CPHNearObjects();
	CPHNearObjects(const CPHNearObjects&) = delete;
	CPHNearObjects& operator=(const CPHNearObjects&) = delete;
};


DEFINE_PHITEM_LIST(CPHObject, PH_OBJECT_STORAGE, PH_OBJECT_I)
