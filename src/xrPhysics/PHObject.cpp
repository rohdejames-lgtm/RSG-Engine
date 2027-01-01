#include "stdafx.h"
#include "Physics.h"
#include "PHObject.h"
#include "PHWorld.h"
#include "../xrcdb/xr_area.h"
#include "PHMoveStorage.h"
#include "dRayMotions.h"
#include "PHCollideValidator.h"
#include "ExtendedGeom.h"
#include "console_vars.h"
#ifdef DEBUG
#include "debug_output.h"
#endif
extern CPHWorld* ph_world;

CPHObject::CPHObject()
{
	ISpatialOwner::spatial_create(g_SpatialSpacePhysic, this, STYPE_PHYSIC);

	m_flags.flags = 0;
	m_island.Init();
	m_check_count = 0;
	m_heap_driven_step = 0;
	m_flags.set(fl_collision_disable, FALSE);
	CPHCollideValidator::InitObject(*this);
}

void CPHObject::activate()
{
	R_ASSERT2(dSpacedGeom(), "trying to activate destroyed or not created object!");
	if (m_flags.test(st_activated))return;
	if (m_flags.test(st_freezed))
	{
		UnFreeze();
		return;
	}
	if (m_flags.test(st_recently_deactivated))remove_from_recently_deactivated();
	ph_world->AddObject(this);
	vis_update_activate();
	m_flags.set(st_activated,TRUE);
}

void CPHObject::EnableObject(CPHObject* obj)
{
	activate();
}

void CPHObject::deactivate()
{
	if (!m_flags.test(st_activated))return;
	VERIFY2(m_island.IsActive(), "can not do it during processing");
	ph_world->RemoveObject(PH_OBJECT_I(this));
	vis_update_deactivate();
	m_flags.set(st_activated,FALSE);
}

void CPHObject::put_in_recently_deactivated()
{
	VERIFY(!m_flags.test(st_activated)&&!m_flags.test(st_freezed));
	if (m_flags.test(st_recently_deactivated))return;
	m_check_count = u8(ph_console::ph_tri_clear_disable_count);
	m_flags.set(st_recently_deactivated,TRUE);
	ph_world->AddRecentlyDisabled(this);
}

void CPHObject::remove_from_recently_deactivated()
{
	if (!m_flags.test(st_recently_deactivated))return;
	m_check_count = 0;
	m_flags.set(st_recently_deactivated,FALSE);
	ph_world->RemoveFromRecentlyDisabled(PH_OBJECT_I(this));
}

template <class Visit>
static void visit_geoms(dGeomID geom, const Visit& visit)
{
	if (!geom)
		return;
	if (!dGeomIsSpace(geom))
		return visit(geom);
	for (int i = 0, count = dSpaceGetNumGeoms((dSpaceID)geom); i < count; ++i)
		visit_geoms(dSpaceGetGeom((dSpaceID)geom, i), visit);
}

bool CPHObject::asleep_in_hold()
{
	if (m_flags.test(st_activated) || m_flags.test(st_freezed))
		return false;
	bool held = false;
	visit_geoms(dSpacedGeom(), [&held](dGeomID geom)
	{
		const dxGeomUserData* data = retrieveGeomUserData(geom);
		held |= data && data->hold_y != -dInfinity; // see dSortTriPrimitiveCollide
	});
	return held;
}

void CPHObject::mark_held()
{
	visit_geoms(dSpacedGeom(), [](dGeomID geom)
	{
		if (dxGeomUserData* data = retrieveGeomUserData(geom))
			data->hold_y = -1e6f; // below every body: a hold that goes on takes the height the body has then
	});
}

void CPHObject::hold_moved()
{
	if (!ph_world || !ph_world->ObjectSpace().GetStaticModel()->is_world())
		return;
	visit_geoms(dSpacedGeom(), [](dGeomID geom)
	{
		if (dxGeomUserData* data = retrieveGeomUserData(geom); data && data->hold_y != -dInfinity && data->hold_y != dInfinity)
			data->hold_y = -1e6f; // as in mark_held
	});
}

bool CPHObject::wake_held()
{
	if (!asleep_in_hold())
		return false;
	EnableObject(0);
	visit_geoms(dSpacedGeom(), [](dGeomID geom)
	{
		if (const dBodyID body = dGeomGetBody(geom))
			dBodyEnable(body);
	});
	return true;
}

void CPHObject::check_recently_deactivated()
{
	if (m_check_count == 0)
	{
		ClearRecentlyDeactivated();
		remove_from_recently_deactivated();
	}
	else m_check_count--;
}

// Another object moves, comes or goes: a remembered search is no longer right
void CPHObject::near_objects_changed()
{
	if (ph_world && ph_world->near_objects.owner() != this)
		ph_world->near_objects.drop();
}

CPHNearObjects::CPHNearObjects(CPHObject& object, float margin)
{
	ph_world->near_objects.begin(&object, object.SpatialComponent->spatial.sphere.P, object.AABB, margin,
	                             [](qResultVec& found, const Fvector& center, const Fvector& size)
	                             {
		                             g_SpatialSpacePhysic->q_box(found, 0, STYPE_PHYSIC, center, size);
	                             });
}

CPHNearObjects::~CPHNearObjects()
{
	ph_world->near_objects.drop();
}

void CPHObject::spatial_unregister()
{
	near_objects_changed();
	ISpatialOwner::spatial_unregister();
}

void CPHObject::spatial_move()
{
	near_objects_changed();
	get_spatial_params();
	ISpatialOwner::spatial_move();
	m_flags.set(st_dirty,TRUE);
}

void CPHObject::Collide()
{
	if (m_flags.test(fl_ray_motions))
	{
		CPHMoveStorage* tracers = MoveStorage();
		CPHMoveStorage::iterator I = tracers->begin(), E = tracers->end();
		for (; E != I; I++)
		{
			const Fvector *from = 0, *to = 0;
			Fvector dir;
			I.Positions(from, to);
			if (from->x == -dInfinity) continue;
			dir.sub(*to, *from);
			float magnitude = dir.magnitude();
			if (magnitude < EPS) continue;
			dir.mul(1.f / magnitude);
			g_SpatialSpacePhysic->q_ray(ph_world->r_spatial, 0, STYPE_PHYSIC, *from, dir, magnitude);
			//|ISpatial_DB::O_ONLYFIRST
#ifdef DEBUG
				if(debug_output().ph_dbg_draw_mask().test(phDbgDrawRayMotions))
				{
					debug_output().DBG_OpenCashedDraw();
					debug_output().DBG_DrawLine(*from,Fvector().add(*from,Fvector().mul(dir,magnitude)),D3DCOLOR_XRGB(0,255,0));
					debug_output().DBG_ClosedCashedDraw(30000);
				}

#endif
			qResultVec& result = ph_world->r_spatial;
			qResultIt i = result.begin(), e = result.end();
			for (; i != e; ++i)
			{
				CPHObject* obj2 = (*i)->dcast_CPHObject();
				if (obj2 == this || !obj2->m_flags.test(st_dirty)) continue;
				dGeomID motion_ray = ph_world->GetMotionRayGeom();
				dGeomRayMotionSetGeom(motion_ray, I.dGeom());
				dGeomRayMotionsSet(motion_ray, (const dReal*)from, (const dReal*)&dir, magnitude);
				NearCallback(this, obj2, motion_ray, obj2->dSpacedGeom());
			}
		}
	}
	CollideDynamics();
	///////////////////////////////
	if (CPHCollideValidator::DoCollideStatic(*this) && !m_flags.test(fl_collision_disable)) CollideStatic(dSpacedGeom(), this);
	m_flags.set(st_dirty,FALSE);
}

#include "PHCharacter.h"
extern u32 g_dead_body_collision;

void CPHObject::CollideDynamics()
{
	if (!ph_world->near_objects.take(this, SpatialComponent->spatial.sphere.P, AABB, ph_world->r_spatial))
		g_SpatialSpacePhysic->q_box(ph_world->r_spatial, 0, STYPE_PHYSIC, SpatialComponent->spatial.sphere.P, AABB);
	qResultVec& result = ph_world->r_spatial;
	qResultIt i = result.begin(), e = result.end();
	for (; i != e; ++i)
	{
		CPHObject* obj2 = (*i)->dcast_CPHObject();

		if (obj2 == this || !obj2->m_flags.test(st_dirty) || m_flags.test(fl_collision_disable) || obj2->m_flags.test(fl_collision_disable)) continue;

		// Dead Body Collision
		if (obj2->m_flags.test(is_deadbody))
		{
			CPHCharacter* achar = smart_cast<CPHCharacter*>(this);

			if (g_dead_body_collision == 2 || (g_dead_body_collision == 1 && achar && achar->CastActorCharacter()))
			{
				if (obj2->collide_class_bits().test(CPHCollideValidator::cbNCClassCharacter))
					obj2->collide_class_bits().set(CPHCollideValidator::cbNCClassCharacter, FALSE);
			}
			else
			{
				if (!obj2->collide_class_bits().test(CPHCollideValidator::cbNCClassCharacter))
					obj2->collide_class_bits().set(CPHCollideValidator::cbNCClassCharacter, TRUE);
			}
		}

		if (CPHCollideValidator::DoCollide(*this, *obj2)) NearCallback(this, obj2, dSpacedGeom(), obj2->dSpacedGeom());
	}
}

void CPHObject::reinit_single()
{
	IslandReinit();
	qResultVec& result = ph_world->r_spatial;
	qResultIt i = result.begin(), e = result.end();
	for (; i != e; ++i)
	{
		CPHObject* obj = (*i)->dcast_CPHObject();
		obj->IslandReinit();
	}
	result.clear_not_free();
	dJointGroupEmpty(ContactGroup);
	ContactFeedBacks.empty();
	ContactEffectors.empty();
}

void CPHObject::step_prediction(float time)
{
	//general idea:
	//perform normal step by time as local as possible for this object then return world to 
	//the pervious state
}

bool CPHObject::step_single(dReal step, bool nothing_met)
{
	if (!nothing_met)
		CollideDynamics();
	bool ret = !m_island.IsObjGroun();
	if (ret)
	{
		//PhTune							(step);
		IslandStep(step);
		reinit_single();
		//PhDataUpdate					(step);
		spatial_move();
		CollideDynamics();
		ret = !m_island.IsObjGroun();
	}
	reinit_single();
	return ret;
}

void CPHObject::step(float time)
//it is still not a true step for object because it collide the object only not subsequent collision is doing
{
	ph_world->r_spatial.clear_not_free();
	reinit_single();
	Collide();
	IslandStep(time);
	reinit_single();
}

bool CPHObject::DoCollideObj()
{
	CollideDynamics();
	bool ret = m_island.IsObjGroun();
	reinit_single();
	return ret;
}

void CPHObject::FreezeContent()
{
	R_ASSERT(!m_flags.test(st_freezed));
	m_flags.set(st_freezed,TRUE);
	m_flags.set(st_activated,FALSE);
	vis_update_deactivate();
}

void CPHObject::UnFreezeContent()
{
	R_ASSERT(m_flags.test(st_freezed));
	m_flags.set(st_freezed,FALSE);
	m_flags.set(st_activated,TRUE);
	vis_update_activate();
}

void CPHObject::spatial_register()
{
	near_objects_changed();
	get_spatial_params();
	ISpatialOwner::spatial_register();
	m_flags.set(st_dirty,TRUE);
}

void CPHObject::collision_disable()
{
	spatial_unregister();
	m_flags.set(fl_collision_disable, TRUE);
}

void CPHObject::collision_enable()
{
	spatial_register();
	m_flags.set(fl_collision_disable, FALSE);
}

void CPHObject::Freeze()
{
	if (!m_flags.test(st_activated))return;
	ph_world->RemoveObject(this);
	ph_world->AddFreezedObject(this);
	FreezeContent();
}

void CPHObject::UnFreeze()
{
	if (!m_flags.test(st_freezed)) return;
	UnFreezeContent();
	ph_world->RemoveFreezedObject(this);
	ph_world->AddObject(this);
}


CPHUpdateObject::CPHUpdateObject()
{
	b_activated = false;
}

void CPHUpdateObject::Activate()
{
	if (b_activated)return;
	ph_world->AddUpdateObject(this);
	b_activated = true;
}

void CPHUpdateObject::Deactivate()
{
	if (!b_activated)return;
	ph_world->RemoveUpdateObject(this);
	b_activated = false;
}
