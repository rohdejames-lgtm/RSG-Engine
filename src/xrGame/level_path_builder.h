////////////////////////////////////////////////////////////////////////////
//	Module 		: level_path_builder.h
//  Modified 	: 21.02.2005
//  Modified 	: 21.02.2005
//	Author		: Dmitriy Iassenev
//	Description : Level path builder
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "movement_manager.h"
#include "CustomMonster.h"
#include "level_path_manager.h"
#include "detail_path_builder.h"
#include "path_batch.h"

class CLevelPathBuilder : public CDetailPathBuilder
{
private:
	typedef CDetailPathBuilder inherited;

private:
	Fvector m_temp;
	u32 m_start_vertex_id;
	u32 m_dest_vertex_id;
	const Fvector* m_precise_position;
	u32 m_next_retry_time;
	u32 m_fail_count; // searches failed in a row for this destination, large levels only
	bool m_extrapolate_path;
	bool m_use_delay_after_fail;

private:
	enum
	{
		time_to_wait_after_fail_min = u32(1500),
		time_to_wait_after_fail_max = u32(2500),
	};

public:
	IC CLevelPathBuilder(CMovementManager* object) :
		inherited(object),
		m_next_retry_time(0),
		m_fail_count(0),
		m_use_delay_after_fail(true)
	{
	}

	IC const u32& dest_vertex_id() const
	{
		return (m_dest_vertex_id);
	}

	IC void use_delay_after_fail(bool const value)
	{
		m_use_delay_after_fail = value;
		if (!value) m_next_retry_time = 0;
	}

	IC void setup(const u32& start_vertex_id, const u32& dest_vertex_id, bool extrapolate_path,
	              const Fvector* precise_position)
	{
		VERIFY(ai().level_graph().valid_vertex_id(start_vertex_id));
		m_start_vertex_id = start_vertex_id;

		VERIFY(ai().level_graph().valid_vertex_id(dest_vertex_id));
		if (m_dest_vertex_id != dest_vertex_id)
		{
			// The long wait belongs to the old destination, a new one waits no longer than on any level
			if (m_fail_count)
				m_next_retry_time = _min(m_next_retry_time, Device.dwTimeGlobal + u32(time_to_wait_after_fail_max));
			m_fail_count = 0;
		}
		m_dest_vertex_id = dest_vertex_id;

		m_extrapolate_path = extrapolate_path;
		if (!precise_position)
			m_precise_position = 0;
		else
		{
			m_temp = *precise_position;
			m_precise_position = &m_temp;
		}
	}

	void register_to_process()
	{
		// demonized: Move next_retry_time check above m_object->m_wait_for_distributed_computation set to fix never resetting flag leading to stuck monsters
		if (Device.dwTimeGlobal < m_next_retry_time)
			return;

		if (!path_batch::admit())
			return;

		m_object->m_wait_for_distributed_computation = true;
		if (path_batch::workers > 0)
			path_batch::add(this);
		else
			Device.seqParallel.push_back(xr_make_delegate(this, &CLevelPathBuilder::process));
	}

	IC CMovementManager& object() const
	{
		return (*m_object);
	}

	// Touches only this NPC, so several can run at once in a path batch
	void compute()
	{
		m_object->m_wait_for_distributed_computation = false;
		m_object->level_path().build_path(m_start_vertex_id, m_dest_vertex_id);

		if (m_object->level_path().failed())
			return;

		m_object->level_path().select_intermediate_vertex();

		m_object->detail().set_state_patrol_path(m_extrapolate_path);
		m_object->detail().set_start_position(m_object->object().Position());
		m_object->detail().set_start_direction(Fvector().setHP(-m_object->m_body.current.yaw, 0));

		if (m_precise_position)
			m_object->detail().set_dest_position(*m_precise_position);

		inherited::setup(m_object->level_path().path(), m_object->level_path().intermediate_index());
		inherited::compute();
	}

	void apply()
	{
		if (m_object->level_path().failed())
		{
			if (m_use_delay_after_fail)
			{
				if (path_batch::level_path_max_per_frame > 0)
				{
					// Retry time spread by object and frame, without the shared random generator (Quark)
					const u32 retry_span = time_to_wait_after_fail_max - time_to_wait_after_fail_min;
					const u32 retry_seed = u32(m_object->object().ID()) * 1664525u + Device.dwFrame * 1013904223u;
					m_next_retry_time = Device.dwTimeGlobal + time_to_wait_after_fail_min + retry_seed % retry_span;
				}
				else
					m_next_retry_time = Device.dwTimeGlobal + Random.randI(time_to_wait_after_fail_min, time_to_wait_after_fail_max);
				// A failed search on a large level may have gone through the whole node limit, so the wait
				// doubles with every failure in a row for the same destination, up to 8 times (12 to 20 s)
				if (ai().level_graph().large())
				{
					if (!m_fail_count && ai().level_graph().paged())
						Msg("[AI-WORLD] event=path_failed object=%s from=%u to=%u distance=%.0f", m_object->object().cName().c_str(), m_start_vertex_id, m_dest_vertex_id,
							ai().level_graph().vertex_position(m_start_vertex_id).distance_to_xz(ai().level_graph().vertex_position(m_dest_vertex_id)));
					m_next_retry_time += (m_next_retry_time - Device.dwTimeGlobal) * ((1u << m_fail_count) - 1);
					if (m_fail_count < 3)
						++m_fail_count;
				}
			}

			m_object->m_path_state = CMovementManager::ePathStateBuildLevelPath;
			return;
		}

		m_fail_count = 0;
		m_object->m_path_state = CMovementManager::ePathStateBuildDetailPath;
		inherited::apply();
	}

	void __stdcall process()
	{
		PROF_EVENT("CLevelPathBuilder::process", PROF_CAT(Navigation));
		// demonized: disable the check since we already do it in register_to_process
		/*if (Device.dwTimeGlobal < m_next_retry_time)
			return;*/

		m_object->build_level_path();
	}

	IC void remove()
	{
		if (m_object->m_wait_for_distributed_computation)
			m_object->m_wait_for_distributed_computation = false;

		path_batch::remove(this);
		Device.remove_from_seq_parallel(
			xr_make_delegate(
				this,
				&CLevelPathBuilder::process
			)
		);
	}
};
