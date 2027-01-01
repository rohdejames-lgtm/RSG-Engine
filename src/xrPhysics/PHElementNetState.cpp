#include "StdAfx.h"
#include "physicsshell.h"
#include "phinterpolation.h"
#include "phelement.h"
#include "phobject.h"
#include "phworld.h"
#include "phshell.h"
#include "../xrcdb/xr_area.h"

static bool over_paged_world()
{
	const CDB::MODEL* model = ph_world ? ph_world->ObjectSpace().GetStaticModel() : nullptr;
	return model && model->is_world();
}

void CPHElement::get_State(SPHNetState& state)
{
	GetGlobalPositionDynamic(&state.position);
	getQuaternion(state.quaternion);
	m_body_interpolation.GetPosition(state.previous_position, 0);
	m_body_interpolation.GetRotation(state.previous_quaternion, 0);
	get_LinearVel(state.linear_vel);
	get_AngularVel(state.angular_vel);
	getForce(state.force);
	getTorque(state.torque);
	if (!isActive())
	{
		state.enabled = false;
		return;
	}
	// Asleep in a hold it does not lie on anything: a save keeps it as awake, see set_State
	state.enabled = dBodyIsEnabled(m_body) || (over_paged_world() && m_shell->asleep_in_hold());
}

void CPHElement::set_State(const SPHNetState& state)
{
	//bUpdate=true;
	m_flags.set(flUpdate,TRUE);
	SetGlobalPositionDynamic(state.position);
	setQuaternion(state.quaternion);
	m_body_interpolation.SetPosition(state.previous_position, 0);
	m_body_interpolation.SetRotation(state.previous_quaternion, 0);
	m_body_interpolation.SetPosition(state.position, 1);
	m_body_interpolation.SetRotation(state.quaternion, 1);
	set_LinearVel(state.linear_vel);
	set_AngularVel(state.angular_vel);
	setForce(state.force);
	setTorque(state.torque);
	if (!isActive()) return;
#if 1
	if (state.enabled && !dBodyIsEnabled(m_body))
	{
		dBodyEnable(m_body);
		m_shell->EnableObject(0);
	}
	if (!state.enabled && dBodyIsEnabled(m_body))
	{
		m_shell->DisableObject();
		Disable();
	}
#endif
	// The object itself is saved as asleep and is put to sleep after this (CPhysicsShellHolder::net_Spawn): the mark stays
	// and CPHWorld::WakeHeld wakes it over its page. Awake, it loses the mark when it next meets the ground
	if (state.enabled && over_paged_world())
		m_shell->mark_held();
	CPHDisablingFull::Reinit();
	m_flags.set(flUpdate,TRUE);
}

void CPHElement::net_Export(NET_Packet& P)
{
	SPHNetState state;
	get_State(state);
	state.net_Export(P);
}

void CPHElement::net_Import(NET_Packet& P)
{
	SPHNetState state;
	state.net_Import(P);
	set_State(state);
}
