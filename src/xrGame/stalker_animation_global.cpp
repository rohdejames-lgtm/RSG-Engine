////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_animation_global.cpp
//	Created 	: 25.02.2003
//  Modified 	: 19.11.2004
//	Author		: Dmitriy Iassenev
//	Description : Stalker animation manager : global animations
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "stalker_animation_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "inventory.h"
#include "fooditem.h"
#include "property_storage.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai/stalker/ai_stalker_space.h"
#include "stalker_animation_data.h"
#include "weapon.h"
#include "missile.h"
#include "stalker_animation_manager_impl.h"

using namespace StalkerSpace;

void CStalkerAnimationManager::global_play_callback(CBlend* blend)
{
	CAI_Stalker* object = (CAI_Stalker*)blend->CallbackParam;
	VERIFY(object);

	CStalkerAnimationManager& manager = object->animation();
	CStalkerAnimationPair& pair = manager.global();
	pair.on_animation_end();

	//	std::pair<LPCSTR,LPCSTR>	pair_id = smart_cast<IKinematicsAnimated*>(object->Visual())->LL_MotionDefName_dbg(blend->motionID);
	//	Msg							("[%6d] global callback [%s][%s]", Device.dwTimeGlobal, pair_id.first, pair_id.second);

	if (!manager.m_global_callback)
		return;

	manager.m_call_global_callback = true;
}

MotionID CStalkerAnimationManager::global_critical_hit()
{
	if (!object().critically_wounded())
		return (MotionID());

	if (global().animation())
		return (global().animation());

	// critical_wound_external_conditions_suitable has seen a weapon of slot 1, 2 or 3 in the hands, but that was when the
	// wound began: it may be gone or another one by now. An animation has to play all the same, its end ends the wound
	CWeapon* const weapon = smart_cast<CWeapon*>(object().inventory().ActiveItem());
	u32 animation_slot = weapon ? weapon->animation_slot() : 1;
	if ((animation_slot < 1) || (animation_slot > 3))
		animation_slot = 2;

	return (
		global().select(
			m_data_storage->m_part_animations.A[
				eBodyStateStand
			].m_global.A[
				object().critical_wound_type() + 6 * (animation_slot - 1)
			].A,
			&object().critical_wound_weights()
		)
	);
}

// For those who choose the global animation: the id of a cycle in the model that is about to play it. An id must not be
// kept, it means another motion, or none, after the model was changed. If the model does not have the cycle, the
// chooser is told in the next update that it is over, as nothing would ever end
MotionID CStalkerAnimationManager::global_cycle(shared_str const& name)
{
	const MotionID motion = m_skeleton_animated->ID_Cycle_Safe(name.c_str());
	if (motion)
		return (motion);

	static std::atomic<u32> told{0};
	if (told.load(std::memory_order_relaxed) < 20 && told++ < 20)
		Msg("! NPC %d [%s]: its model [%s] does not have the animation [%s], left out", u32(object().ID()),
		    object().cName().c_str(), object().cNameVisual().c_str(), name.c_str());

	if (m_global_callback)
		m_call_global_callback = true;
	return (motion);
}

MotionID CStalkerAnimationManager::assign_global_animation(bool& animation_movement_controller)
{
	if (m_global_selector)
		return (m_global_selector(animation_movement_controller));

	animation_movement_controller = false;

	if (eMentalStatePanic != object().movement().mental_state())
		return (global_critical_hit());

	if (fis_zero(object().movement().speed(object().character_physics_support()->movement())))
		return (MotionID());

	//Alun: Fix stalker sprint
	EBodyState b_state = body_state();
	if (eMovementTypeRun == object().movement().movement_type() && b_state == eBodyStateStand)
		return (MotionID());

	return global().select(m_data_storage->m_part_animations.A[b_state].m_global.A[1].A);
}
