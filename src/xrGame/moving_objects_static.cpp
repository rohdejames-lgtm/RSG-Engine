////////////////////////////////////////////////////////////////////////////
//	Module 		: moving_objects_static.cpp
//	Created 	: 27.03.2007
//  Modified 	: 14.05.2007
//	Author		: Dmitriy Iassenev
//	Description : moving objects with static objects, i.e stable dynamic objects  
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "moving_objects.h"
#include "ai_space.h"
#include "level_graph.h"
#include "moving_object.h"
#include "moving_objects_impl.h"
#include "ai/stalker/ai_stalker.h"
#include "ai_counters.h"
#include "npc_act.h"

int g_ai_obstacle_clear_time = 200; // console variable ai_obstacle_clear_time, ms, 0 = off
int g_mt_npc_gather = 0; // console variable mt_npc_gather, 0 = off

namespace
{
	// How far the asked sphere may have moved or grown since last frame, metres
	const float gather_margin = .5f;
	// Fewer are not worth waking other threads for: then the updates ask for themselves
	const u32 gather_min_jobs = 4;

	struct gather_request
	{
		xr_object_id m_id;
		Fvector m_position;
		float m_radius;
	};

	struct gather_job
	{
		moving_object* m_object;
		Fvector m_position;
		float m_radius;
	};

	// Filled by the object updates and emptied by gather_static, both on the main thread
	xr_vector<gather_request> gather_requests;
	xr_vector<gather_job> gather_jobs;
	bool gather_open = false; // between gather_static and gather_done

	struct not_ai_obstacle
	{
		IC bool operator()(const CObject* object) const
		{
			const CGameObject* game_object = smart_cast<const CGameObject*>(object);
			return !game_object || !game_object->is_ai_obstacle();
		}
	};

	void gather_list(const gather_job& job)
	{
		moving_object::gathered_obstacles& to = job.m_object->gathered();
		Level().ObjectSpace.GetNearest(to.m_objects, job.m_position, job.m_radius,
		                               const_cast<CEntityAlive*>(&job.m_object->object()));
		to.m_objects.erase(std::remove_if(to.m_objects.begin(), to.m_objects.end(), not_ai_obstacle()),
		                   to.m_objects.end());
		to.m_position = job.m_position;
		to.m_radius = job.m_radius;
		to.m_frame = Device.dwFrame;
	}
}

void moving_objects::gather_static()
{
	if (gather_requests.empty())
		return;

	ai_counters::scope counter(ai_counters::npc_gather);
	const size_t count = gather_begin();
	if (!count)
		return;

	PROF_EVENT("gather_static", PROF_CAT(AI));
	xr_parallel_for(size_t(0), count, [](size_t i) { gather_one(i); });
}

size_t moving_objects::gather_begin()
{
	gather_jobs.clear();
	if ((g_mt_npc_gather || npc_act::enabled) && (gather_requests.size() >= gather_min_jobs))
	{
		for (const gather_request& request : gather_requests)
		{
			CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(Level().Objects.net_Find(request.m_id));
			if (!stalker || stalker->getDestroy() || !stalker->g_Alive() || !stalker->get_moving_object())
				continue;

			// One job per object, or two workers would write the same list
			moving_object* object = stalker->get_moving_object();
			bool known = false;
			for (const gather_job& other : gather_jobs)
				known |= other.m_object == object;
			if (known)
				continue;

			gather_job job;
			job.m_object = object;
			job.m_position = request.m_position;
			job.m_radius = request.m_radius + additional_radius + gather_margin;
			gather_jobs.push_back(job);
		}
	}
	gather_requests.clear();

	if (gather_jobs.size() < gather_min_jobs)
		return 0;

	gather_open = true; // the lists are filled before anybody asks for them
	return gather_jobs.size();
}

void moving_objects::gather_one(size_t job)
{
	PROF_EVENT("gather_one", PROF_CAT(AI));
	gather_list(gather_jobs[job]);
}

void moving_objects::gather_done()
{
	gather_open = false;
}

bool moving_objects::collided_static(const Fvector& position, const float& radius)
{
	NEAREST_STATIC::const_iterator I = m_nearest_static.begin();
	NEAREST_STATIC::const_iterator E = m_nearest_static.end();
	for (; I != E; ++I)
	{
		if (collided(*I, position, radius))
			return (true);
	}

	return (false);
}

bool moving_objects::collided_static(moving_object* object, const Fvector& dest_position)
{
	float radius = object->radius() + ai().level_graph().header().cell_size() * .5f;
	float linear_velocity = dest_position.distance_to(object->position()) / time_to_check;
	float distance_to_check = time_to_check * linear_velocity;
	u32 step_count = iFloor(distance_to_check / step_to_check + .5f);
	for (u32 i = 0; i < step_count; ++i)
	{
		if (!i)
		{
			if (collided_static(object->position(), radius))
				return (true);

			continue;
		}

		if ((i + 1) == step_count)
		{
			if (collided_static(dest_position, radius))
				return (true);

			continue;
		}

		if (collided_static(object->predict_position(i * step_to_check), radius))
			return (true);
	}

	return (false);
}

void moving_objects::fill_static(obstacles_query& query)
{
	NEAREST_STATIC::const_iterator I = m_nearest_static.begin();
	NEAREST_STATIC::const_iterator E = m_nearest_static.end();
	for (; I != E; ++I)
		query.add(smart_cast<const CGameObject*>(*I));
}

void moving_objects::fill_static(obstacles_query& query, const Fvector& position, const float& radius)
{
	NEAREST_STATIC::const_iterator I = m_nearest_static.begin();
	NEAREST_STATIC::const_iterator E = m_nearest_static.end();
	for (; I != E; ++I)
	{
		if (!collided(*I, position, radius))
			continue;

		query.add(smart_cast<const CGameObject*>(*I));
	}
}

void moving_objects::fill_all_static(moving_object* object, const Fvector& dest_position)
{
	float radius = object->radius() + ai().level_graph().header().cell_size() * .5f;
	float linear_velocity = dest_position.distance_to(object->position()) / time_to_check;
	float distance_to_check = time_to_check * linear_velocity;
	u32 step_count = iFloor(distance_to_check / step_to_check + .5f);
	for (u32 i = 0; i < step_count; ++i)
	{
		if (!i)
		{
			fill_static(object->static_query(), object->position(), radius);
			continue;
		}

		if ((i + 1) == step_count)
		{
			fill_static(object->static_query(), dest_position, radius);
			continue;
		}

		fill_static(object->static_query(), object->predict_position(i * step_to_check), radius);
	}
}

class ignore_predicate
{
private:
	moving_object* m_object;

public:
	IC ignore_predicate(moving_object* object) :
		m_object(object)
	{
	}

	IC bool operator()(const CObject* object) const
	{
		if (m_object->ignored(object))
			return (true);

		const CGameObject* game_object = smart_cast<const CGameObject*>(object);
		VERIFY(game_object);
		if (!game_object->is_ai_obstacle())
			return (true);

		return (false);
	}
};

// The list of this frame's gather_static in place of a query. An obstacle has to have come more than
// gather_margin closer since the start of the frame to be missing here
bool moving_objects::fill_from_gathered(const Fvector& position, const float& radius, moving_object* object)
{
	const moving_object::gathered_obstacles& from = object->gathered();
	if (!gather_open || (from.m_frame != Device.dwFrame))
		return (false);

	if (!npc_clear_sphere::within(position.x - from.m_position.x, position.y - from.m_position.y,
	                              position.z - from.m_position.z, radius, from.m_radius))
		return (false);

	// As CObjectSpace::GetNearest, on where the objects are now
	Fsphere sphere;
	sphere.set(position, radius);
	m_nearest_static.clear_not_free();
	for (CObject* obstacle : from.m_objects)
	{
		const auto& spatial = obstacle->SpatialComponent->spatial;
		if (!spatial.node_ptr || !(spatial.type & STYPE_COLLIDEABLE) || object->ignored(obstacle))
			continue;

		Fsphere other;
		other.set(spatial.sphere.P, spatial.sphere.R);
		if (sphere.intersect(other))
			m_nearest_static.push_back(obstacle);
	}
	return (true);
}

// ai_obstacle_clear_time: true if a wide query not long ago met no obstacle around this sphere
bool moving_objects::known_clear(const Fvector& position, const float& radius, moving_object* object)
{
	const u32 now = Device.dwTimeGlobal;
	const u32 max_age = u32(g_ai_obstacle_clear_time);
	npc_clear_sphere& clear_sphere = object->clear_sphere();
	if (clear_sphere.covers(position.x, position.y, position.z, radius, now, max_age))
		return (true);

	if (!clear_sphere.worth_trying(now, max_age))
		return (false);

	const float wide_radius = radius + npc_clear_sphere::margin();
	Level().ObjectSpace.GetNearest(m_spatial_objects, m_nearest_static, position, wide_radius,
	                               const_cast<CEntityAlive*>(&object->object()));
	// The ignored object counts here: it may not be ignored any more next time
	for (const CObject* obstacle : m_nearest_static)
	{
		if (not_ai_obstacle()(obstacle))
			continue;

		clear_sphere.set_crowded(now);
		return (false);
	}

	clear_sphere.set_clear(position.x, position.y, position.z, wide_radius, now);
	return (true);
}

void moving_objects::fill_nearest_list(const Fvector& position, const float& radius, moving_object* object)
{
	if (fill_from_gathered(position, radius, object))
		return;

	Level().ObjectSpace.GetNearest(
		m_spatial_objects,
		m_nearest_static,
		position,
		radius,
		const_cast<CEntityAlive*>(&object->object())
	);

	m_nearest_static.erase(
		std::remove_if(
			m_nearest_static.begin(),
			m_nearest_static.end(),
			ignore_predicate(object)
		),
		m_nearest_static.end()
	);
}

void moving_objects::query_action_static(moving_object* object, const Fvector& _start_position,
                                         const Fvector& dest_position)
{
	Fvector start_position = _start_position;
	start_position.average(dest_position);

	fill_nearest_list(
		start_position,
		dest_position.distance_to(start_position) + EPS,
		object
	);

	if (m_nearest_static.empty())
		return;

	if (!collided_static(object, dest_position))
		return;

	fill_nearest_list(
		start_position,
		dest_position.distance_to(start_position) + additional_radius + EPS,
		object
	);

	fill_static(object->static_query());
	//	fill_all_static			(object,dest_position);
}

void moving_objects::query_action_static(moving_object* object)
{
	const Fvector dest_position = object->predict_position(time_to_check);

	// The sphere the query below looks at
	Fvector center = object->position();
	center.average(dest_position);
	const float radius = dest_position.distance_to(center) + EPS;

	if (g_ai_obstacle_clear_time && known_clear(center, radius, object))
		return;

	if (g_mt_npc_gather || npc_act::enabled)
	{
		// Asked in this frame, so probably again in the next one: its batch will have the list ready
		gather_request request;
		request.m_id = object->object().ID();
		request.m_position = center;
		request.m_radius = radius;
		gather_requests.push_back(request);
	}

	query_action_static(object, object->position(), dest_position);
}
