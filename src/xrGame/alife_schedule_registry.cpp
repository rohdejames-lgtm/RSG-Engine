////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_schedule_registry.cpp
//	Created 	: 15.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife schedule registry
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "alife_schedule_registry.h"

CALifeScheduleRegistry::~CALifeScheduleRegistry()
{
}

void CALifeScheduleRegistry::add(CSE_ALifeDynamicObject* object)
{
	CSE_ALifeSchedulable* schedulable = smart_cast<CSE_ALifeSchedulable*>(object);
	if (!schedulable)
		return;

	if (!schedulable->need_update(object))
		return;

	inherited::add(object->ID, schedulable);
}

void CALifeScheduleRegistry::remove(CSE_ALifeDynamicObject* object, bool no_assert)
{
	CSE_ALifeSchedulable* schedulable = smart_cast<CSE_ALifeSchedulable*>(object);
	if (!schedulable)
		return;

	inherited::remove(object->ID, no_assert || !schedulable->need_update(object));
	m_smart_runtime.erase(object->ID);
}

int g_alife_smart_cost_limit = 0;

// From Quark/NextRay alife_schedule_registry.cpp: the same pass as update(), but a smart terrain
// whose update took al_smart_cost_limit ms or more is left out for 0.5 to 30 s and ends the pass.
// Their second rule (wait while the A-Life time slice is nearly used up) and its cost average
// are not taken: this registry runs without that time limit here.
void CALifeScheduleRegistry::update_limited()
{
	if (empty())
		return;

	start_timer();
	++m_cycle_count;

	const u32 total_objects = u32(m_objects.size());
	const float time_limit = m_objects_per_update < total_objects ? m_time_limit : 0.f;
	const u32 slow_us = u32(g_alife_smart_cost_limit) * 1000u;
	u32 scanned = 0;
	u32 updated = 0;

	while (!m_objects.empty() && scanned < total_objects && updated < m_objects_per_update)
	{
		if (updated && time_limit > 0.f && m_timer.GetElapsed_sec() >= time_limit)
			break;

		_iterator current = next();
		if (current == m_objects.end())
			break;

		CSE_ALifeSchedulable* const scheduled_object = current->second;
		if (scheduled_object->m_schedule_counter == m_cycle_count)
			break;

		scheduled_object->m_schedule_counter = m_cycle_count;
		const ALife::_OBJECT_ID object_id = current->first;
		update_next();
		++scanned;

		CSE_Abstract* const base = scheduled_object->base();
		const bool smart_object = base && base->cast_smart_zone();
		if (smart_object)
		{
			xr_map<ALife::_OBJECT_ID, SSmartRuntime>::const_iterator runtime = m_smart_runtime.find(object_id);
			if (runtime != m_smart_runtime.end() && s32(Device.dwTimeGlobal - runtime->second.next_allowed_time) < 0)
				continue; // still cooling down, the next round asks again
		}

		const u64 started_ticks = smart_object ? CPU::QPC() : 0;
		START_PROFILE("ALife/scheduled/update", PROF_CAT(AI))
			scheduled_object->update();
		STOP_PROFILE
		++updated;

		if (!smart_object)
			continue;

		const u32 cost_us = u32(_min<u64>((CPU::QPC() - started_ticks) * 1000000ull / CPU::qpc_freq, u32(-1)));

		// the script may have removed the object
		_iterator still_present = m_objects.find(object_id);
		if (still_present == m_objects.end() || still_present->second != scheduled_object)
			continue;

		SSmartRuntime& state = m_smart_runtime[object_id];
		if (cost_us < slow_us)
		{
			if (state.slow_strikes)
				--state.slow_strikes;
			continue;
		}

		if (state.slow_strikes < u16(-1))
			++state.slow_strikes;

		u32 cooldown = 500u;
		if (cost_us >= 250000u) cooldown = 5000u;
		else if (cost_us >= 128000u) cooldown = 3000u;
		else if (cost_us >= 32000u) cooldown = 1000u;
		else if (cost_us >= 16000u) cooldown = 750u;

		// repeated slow updates: up to 8 times longer, never above 30 s
		cooldown <<= _min<u32>(state.slow_strikes - 1u, 3u);
		cooldown = _min(cooldown, 30000u);
		state.next_allowed_time = Device.dwTimeGlobal + cooldown + (object_id % 33u);

		// this update already used the pass
		break;
	}
}
