////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_animation_script.cpp
//	Created 	: 25.02.2003
//  Modified 	: 19.11.2004
//	Author		: Dmitriy Iassenev
//	Description : Stalker animation manager : script animations
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "stalker_animation_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "script_engine.h"
#include "game_object_space.h"
#include "script_callback_ex.h"
#include "ai_space.h"

void CStalkerAnimationManager::script_play_callback(CBlend* blend)
{
	CAI_Stalker* object = (CAI_Stalker*)blend->CallbackParam;
	VERIFY(object);

	// The bones task and the render workers move the tracks on, too, while a script on the game thread adds to the queue or
	// clears it. So this only leaves a note, and the thread that owns the queue takes the animation out
	object->animation().m_script_animation_ended.store(true, std::memory_order_release);
}

void CStalkerAnimationManager::take_ended_script_animation()
{
	if (!m_script_animation_ended.exchange(false, std::memory_order_acquire))
		return;

	CStalkerAnimationPair& pair = script();
	const SCRIPT_ANIMATIONS& animations = script_animations();

#if 0
	Msg							(
		"%6d Script callback [%s]",
		Device.dwTimeGlobal,
		animations.empty()
		?
		"unknown"
		:
		m_skeleton_animated->LL_MotionDefName_dbg(animations.front().animation())
	);
#endif

	if (
		pair.animation() &&
		!animations.empty() &&
		(pair.animation() == animations.front().animation())
	)
		pop_script_animation();

	m_call_script_callback = true;
	m_start_new_script_animation = true;

	pair.on_animation_end();
}

void CStalkerAnimationManager::add_script_animation(LPCSTR animation, bool hand_usage, Fvector position,
                                                    Fvector rotation, bool local_animation)
{
	const MotionID& motion = m_skeleton_animated->ID_Cycle_Safe(animation);
	if (!motion)
	{
		ai().script_engine().script_log(eLuaMessageTypeError, "There is no animation %s (object %s)!", animation,
		                                *object().cName());
		return;
	}

	//	Msg("add_script_animation %f,%f,%f %f,%f,%f local=%s [%s]",
	//		position.x,position.y,position.z, 
	//		rotation.x,rotation.y,rotation.z,
	//		local_animation ? "true" : "false",
	//		m_object->animation_movement() ? "true" : "false"
	//	);

	Fmatrix transform;
	rotation.mul(PI / 180.f);
	transform.setXYZ(rotation);
	transform.c = position;
	m_script_animations.push_back(CStalkerAnimationScript(animation, motion, hand_usage, true, &transform, local_animation));
}

void CStalkerAnimationManager::add_script_animation(LPCSTR animation, bool hand_usage, bool use_movement_controller)
{
	const MotionID& motion = m_skeleton_animated->ID_Cycle_Safe(animation);
	if (!motion)
	{
		ai().script_engine().script_log(eLuaMessageTypeError, "There is no animation %s (object %s)!", animation,
		                                *object().cName());
		return;
	}

	m_script_animations.push_back(CStalkerAnimationScript(animation, motion, hand_usage, use_movement_controller));
}

// The model was changed: the ids in the queue belong to the old one
void CStalkerAnimationManager::renew_script_animations()
{
	SCRIPT_ANIMATIONS renewed;
	for (CStalkerAnimationScript& animation : m_script_animations)
	{
		const MotionID motion = m_skeleton_animated->ID_Cycle_Safe(animation.name().c_str());
		if (!motion)
		{
			Msg("! NPC %d [%s]: its new model [%s] does not have the script animation [%s], left out",
			    u32(object().ID()), object().cName().c_str(), object().cNameVisual().c_str(),
			    animation.name().c_str());
			// The script waits for the end of each animation. m_script is reset, so this takes out no other one
			m_script_animation_ended.store(true, std::memory_order_release);
			continue;
		}
		animation.animation(motion);
		renewed.push_back(animation);
	}
	m_script_animations.swap(renewed);
}

const CStalkerAnimationScript& CStalkerAnimationManager::assign_script_animation()
{
	VERIFY(!script_animations().empty());

	const CStalkerAnimationScript& animation = script_animations().front();
	if (animation.use_movement_controller() || script().use_animation_movement_control(
		m_skeleton_animated, animation.animation()))
		script().target_matrix(object().XFORM());

	return (script_animations().front());
}
