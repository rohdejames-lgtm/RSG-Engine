////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_animation_state.cpp
//	Created 	: 25.02.2003
//  Modified 	: 19.11.2004
//	Author		: Dmitriy Iassenev
//	Description : Stalker state animations
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "stalker_animation_state.h"
#include "object_broker.h"
#include "person_motion.h"
#include "../Include/xrRender/Kinematics.h"

CStalkerAnimationState::CStalkerAnimationState()
{
	m_in_place = xr_new<IN_PLACE_ANIMATIONS>();
}

CStalkerAnimationState::CStalkerAnimationState(const CStalkerAnimationState& stalker_animation_state)
{
	clone(stalker_animation_state.m_in_place, m_in_place);
}

CStalkerAnimationState::~CStalkerAnimationState()
{
	xr_delete(m_in_place);
}

void CStalkerAnimationState::Load(IKinematicsAnimated* kinematics, LPCSTR base_name)
{
	string256 S;
	m_global.Load(kinematics, base_name);
	m_torso.Load(kinematics, strconcat(sizeof(S), S, base_name, "torso_"));
	m_movement.Load(kinematics, base_name);
	m_in_place->Load(kinematics, base_name);

	for (u32 i = 0; i < 2; ++i)
	{
		person_motion::load_second(kinematics, strconcat(sizeof(S), S, base_name, movement_names[i], movement_action_names[0]), m_person_legs[i]);
		m_person_torso[i].resize(m_torso.A.size());
		for (u32 slot = 0; slot < m_torso.A.size(); ++slot)
			person_motion::load_second(kinematics, strconcat(sizeof(S), S, base_name, "torso_", weapon_names[slot], weapon_action_names[7 + i]), m_person_torso[i][slot]);
	}
}
