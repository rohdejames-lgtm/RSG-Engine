////////////////////////////////////////////////////////////////////////////
//	Module 		: agent_manager.cpp
//	Created 	: 24.05.2004
//  Modified 	: 24.05.2004
//	Author		: Dmitriy Iassenev
//	Description : Agent manager
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "agent_manager.h"
#include "agent_corpse_manager.h"
#include "agent_enemy_manager.h"
#include "agent_explosive_manager.h"
#include "agent_location_manager.h"
#include "agent_member_manager.h"
#include "agent_memory_manager.h"
#include "agent_manager_planner.h"
#include "profiler.h"

CAgentManager::CAgentManager()
{
	init_scheduler();
	init_components();
}

CAgentManager::~CAgentManager()
{
	VERIFY(member().members().empty());
#ifdef USE_SCHEDULER_IN_AGENT_MANAGER
	remove_scheduler			();
#endif // USE_SCHEDULER_IN_AGENT_MANAGER
	remove_components();
}

void CAgentManager::init_scheduler()
{
#ifdef USE_SCHEDULER_IN_AGENT_MANAGER
	shedule.t_min				= 1000;
	shedule.t_max				= 1000;
	shedule_register			();
#else // USE_SCHEDULER_IN_AGENT_MANAGER
	m_last_update_time = 0;
	m_update_rate = 1000;
#endif // USE_SCHEDULER_IN_AGENT_MANAGER
}

void CAgentManager::init_components()
{
	m_corpse = xr_new<CAgentCorpseManager>(this);
	m_enemy = xr_new<CAgentEnemyManager>(this);
	m_explosive = xr_new<CAgentExplosiveManager>(this);
	m_location = xr_new<CAgentLocationManager>(this);
	m_member = xr_new<CAgentMemberManager>(this);
	m_memory = xr_new<CAgentMemoryManager>(this);
	m_brain = xr_new<CAgentManagerPlanner>();
	brain().setup(this);
}

#ifdef USE_SCHEDULER_IN_AGENT_MANAGER
void CAgentManager::remove_scheduler	()
{
	shedule_unregister			();
}
#endif // USE_SCHEDULER_IN_AGENT_MANAGER

void CAgentManager::remove_components()
{
	xr_delete(m_corpse);
	xr_delete(m_enemy);
	xr_delete(m_explosive);
	xr_delete(m_location);
	xr_delete(m_member);
	xr_delete(m_memory);
	xr_delete(m_brain);
}

void CAgentManager::remove_links(CObject* object)
{
	corpse().remove_links(object);
	enemy().remove_links(object);
	explosive().remove_links(object);
	location().remove_links(object);
	member().remove_links(object);
	memory().remove_links(object);
	brain().remove_links(object);
}

void CAgentManager::update_impl()
{
	PROF_EVENT("CAgentManager::update_impl", PROF_CAT(AI));
	VERIFY(!member().members().empty());

	memory().update();
	corpse().update();
	enemy().update();
	explosive().update();
	location().update();
	member().update();
	brain().update();
}

#ifdef USE_SCHEDULER_IN_AGENT_MANAGER
void CAgentManager::shedule_Update		(u32 time_delta)
{
	START_PROFILE("Agent_Manager")

	ISheduled::shedule_Update	(time_delta);

	update_impl					();

	STOP_PROFILE
}

float CAgentManager::shedule_Scale		()
{
	return						(.5f);
}

#else // USE_SCHEDULER_IN_AGENT_MANAGER

// Console: ai_squad_updates_per_frame. Every group works out once a second who fights whom, all in one call. Groups that
// came up together do it in the same frame, every second again. A number above 0: at most so many groups per frame,
// the others in the next frames; after half a second of waiting a group goes ahead in any case. 0: as before
int g_ai_squad_updates_per_frame = 0;

void CAgentManager::update()
{
	if (Device.dwTimeGlobal <= m_last_update_time)
		return;

	const u32 passed = Device.dwTimeGlobal - m_last_update_time;
	if (passed < m_update_rate)
		return;

	if (g_ai_squad_updates_per_frame > 0 && passed < m_update_rate + 500)
	{
		// only the game's own thread updates the groups
		static u32 s_frame = u32(-1);
		static int s_updates = 0;
		if (s_frame != Device.dwFrame)
		{
			s_frame = Device.dwFrame;
			s_updates = 0;
		}
		if (s_updates >= g_ai_squad_updates_per_frame)
			return;
		++s_updates;
	}

	m_last_update_time = Device.dwTimeGlobal;
	update_impl();
}

#endif // USE_SCHEDULER_IN_AGENT_MANAGER
