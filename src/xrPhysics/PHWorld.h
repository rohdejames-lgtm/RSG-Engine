#pragma once

#include <atomic>

#include "Physics.h"
#include "PHNearSearch.h"
#include "phupdateobject.h"
#include "IPHWorld.h"
#include "../xrCore/_noncopyable.h"
#include "physics_scripted.h"
#include "../xrEngine/pure.h"
// refs
struct SGameMtlPair;
//class	CPHCommander;
//class	CPHCondition;
//class	CPHAction;
struct SPHNetState;
class CPHSynchronize;
typedef xr_vector<std::pair<CPHSynchronize*, SPHNetState>> V_PH_WORLD_STATE;

class CPHMesh
{
	dGeomID Geom;
public:
	dGeomID GetGeom() { return Geom; }
	void Create(dSpaceID space, dWorldID world);
	void Destroy();
};

#define PHWORLD_SOUND_CACHE_SIZE 8

////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////
class CObjectSpace;
class CObjectList;

class CPHWorld : public pureFrame,
                 public IPHWorld,
                 public cphysics_scripted,
                 private xray::noncopyable
#ifdef DEBUG
					, public pureRender
#endif
{
	double m_start_time;
	u32 m_delay;
	u32 m_previous_delay;
	u32 m_reduce_delay;
	u32 m_update_delay_count;
	bool b_world_freezed;
	bool b_processing;
	bool b_exist;
	// Keeps a shell's first activation on another thread out of the steps; never held across a step
	xrCriticalSection m_activating_lock;
	u32 m_step_thread; // 0 = no step running
	static const u32 update_delay = 1;
	///	dSpaceID					Space														;

	CPHMesh Mesh;
	PH_OBJECT_STORAGE m_objects;
	xr_vector<CPHObject*> m_step_islands;
	u32 m_world_seen = 0; // the set of pages of the paged world at the last WakeHeld
	xr_vector<Fbox> m_world_came;
	std::atomic<bool> m_world_again{false}; // all pages count as new in the next WakeHeld
	PH_OBJECT_STORAGE m_freezed_objects;
	PH_OBJECT_STORAGE m_recently_disabled_objects;
	PH_UPDATE_OBJECT_STORAGE m_update_objects;
	PH_UPDATE_OBJECT_STORAGE m_freezed_update_objects;
	dGeomID m_motion_ray;
	//CPHCommander				*m_commander;
	IPHWorldUpdateCallbck* m_update_callback;
	CObjectSpace* m_object_space;
	CObjectList* m_level_objects;
	CRenderDeviceBase* m_device;
public:
	xr_vector<ISpatialShared> r_spatial;
	CPHNearSearch<xr_vector<ISpatialShared>, Fbox, Fvector> near_objects; // by CPHNearObjects
public:
	u64 m_steps_num;
private:
	u16 m_steps_short_num;
public:
	double m_frame_sum;
	dReal m_previous_frame_time;
	bool b_frame_mark;
	dReal m_frame_time;
	float m_update_time;
	u16 disable_count;
	float m_gravity;
private:
	ContactCallbackFun* m_default_contact_shotmark;
	ContactCallbackFun* m_default_character_contact_shotmark;
public:

	CPHWorld();

	virtual ~CPHWorld()
	{
	} ;

	//IC	dSpaceID					GetSpace						()			{return Space;}	;
	IC bool Exist() { return b_exist; }
	void Create(bool mt, CObjectSpace* os, CObjectList* lo, CRenderDeviceBase* dv);
	void SetGravity(float g);
	IC float Gravity() { return m_gravity; }
	void AddObject(CPHObject* object);
	void AddUpdateObject(CPHUpdateObject* object);
	void AddRecentlyDisabled(CPHObject* object);
	void RemoveFromRecentlyDisabled(PH_OBJECT_I i);
	void RemoveObject(PH_OBJECT_I i);
	void RemoveUpdateObject(PH_UPDATE_OBJECT_I i);
	dGeomID GetMeshGeom() { return Mesh.GetGeom(); }
	IC dGeomID GetMotionRayGeom() { return m_motion_ray; }
	void SetStep(float s);
	void Destroy();
	IC float FrameTime(bool frame_mark) { return b_frame_mark == frame_mark ? m_frame_time : m_previous_frame_time; }

	void FrameStep(dReal step = 0.025f);
	void WakeHeld();
	void LookAtPagesAgain();
	void Step();
	void StepTouch();
	void CutVelocity(float l_limit, float a_limit);
	void GetState(V_PH_WORLD_STATE& state);
	void Freeze();
	void UnFreeze();
	void AddFreezedObject(CPHObject* obj);
	void RemoveFreezedObject(PH_OBJECT_I i);
	bool IsFreezed();
	IC bool Processing() { return b_processing; }
	IC xrCriticalSection& ActivatingLock() { return m_activating_lock; }
	// Call with ActivatingLock held
	bool StepsOnOtherThread() const;

	// While it lives this thread steps physics: other threads put off first activations. May be nested. Every way to
	// Step() has one: a step outside of FrameStep (crouching, leaving a car, activation shapes) is as open to them
	class CStepsGuard : private xray::noncopyable
	{
		CPHWorld& m_world;
		u32 m_before;

	public:
		explicit CStepsGuard(CPHWorld& world);
		~CStepsGuard();
	};
	u32 CalcNumSteps(u32 dTime);
	u16 ObjectsNumber();
	u16 UpdateObjectsNumber();
	IC u16 StepsShortCnt() { return m_steps_short_num; }
	u64& StepsNum() { return m_steps_num; }
	float FrameTime() { return m_frame_time; }
	ContactCallbackFun* default_contact_shotmark() { return m_default_contact_shotmark; }
	ContactCallbackFun* default_character_contact_shotmark() { return m_default_character_contact_shotmark; }

	void set_default_contact_shotmark(ContactCallbackFun* f) { m_default_contact_shotmark = f; }
	void set_default_character_contact_shotmark(ContactCallbackFun* f) { m_default_character_contact_shotmark = f; }
	void NetRelcase(CPhysicsShell* s);

	CObjectSpace& ObjectSpace()
	{
		VERIFY(m_object_space);
		return *m_object_space;
	}

	CObjectList& LevelObjects()
	{
		VERIFY(m_level_objects);
		return *m_level_objects;
	}

	// While CPHActivationShape looks for room: what it touches stays asleep and in place, see NearCallback
	bool m_others_stay = false;

	CRenderDeviceBase& Device()
	{
		VERIFY(m_device);
		return *m_device;
	}

	//	void						AddCall							(CPHCondition*c,CPHAction*a);
#ifdef DEBUG
	virtual void 				OnRender						()							;
#endif
	virtual void _BCL OnFrame();
private:
	void StepNumIterations(int num_it);
	iphysics_scripted& get_scripted() { return *this; }

	void set_update_callback(IPHWorldUpdateCallbck* cb)
	{
		VERIFY(cb);
		m_update_callback = cb;
	}

	//	DECLARE_SCRIPT_REGISTER_FUNCTION
};

extern CPHWorld* ph_world;
IC CPHWorld& inl_ph_world()
{
	return *ph_world;
}
