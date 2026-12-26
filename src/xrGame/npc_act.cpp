#include "stdafx.h"
#include "npc_act.h"
#include "npc_act_core.h"
#include "planner_ahead.h"
#include "ai/stalker/ai_stalker.h"
#include "moving_objects.h"
#include "ai_counters.h"
#include "Level.h"
#include "../xrEngine/xr_collide_form.h"
#include "../xrCore/thread_placement.h"

int npc_act::enabled = 2;
int planner_ahead::compare = 0;
std::atomic<unsigned> planner_ahead::used(0);
std::atomic<unsigned> planner_ahead::different(0);
int npc_act::threads = npc_act::threads_default;
static_assert(npc_act::threads_most == 16, "the limit of mt_npc_act_threads in console_commands.cpp");

namespace
{
	enum { near_objects_run = 16 }; // NPCs per job: most of them have nothing to ask

	xr_vector<CAI_Stalker*> act_npcs;
	xr_vector<u8> act_flags;
	bool act_moving = false;

	struct act_world
	{
		size_t rays;
		size_t obstacles;
		u64 started; // ai_counters: how long this thread is busy with or waits for a parallel phase

		void start() { started = ai_counters::enabled ? CPU::QPC() : 0; }

		void stop(ai_counters::kind kind)
		{
			if (started)
				ai_counters::counters.add(kind, CPU::QPC() - started);
		}

		size_t ahead_begin()
		{
			start();
			rays = CAI_Stalker::fire_rays_begin();
			obstacles = moving_objects::gather_begin();
			// A ray that meets a skeleton another worker is just working out waits for it
			CCF_Skeleton::wait_for_bones(true);
			return rays + obstacles + (act_npcs.size() + near_objects_run - 1) / near_objects_run;
		}

		void ahead(size_t job)
		{
			PROF_EVENT("npc_act ahead", PROF_CAT(AI));
			if (job < rays)
				return CAI_Stalker::fire_rays_trace(job);
			job -= rays;
			if (job < obstacles)
				return moving_objects::gather_one(job);
			job -= obstacles;
			const size_t end = _min(size_t((job + 1) * near_objects_run), size_t(act_npcs.size()));
			for (size_t i = job * near_objects_run; i < end; ++i)
				act_npcs[i]->act_ahead();
		}

		void ahead_end()
		{
			CCF_Skeleton::wait_for_bones(false);
			CAI_Stalker::fire_rays_end();
			stop(ai_counters::npc_ahead);
			act_moving = true;
		}

		void move(size_t i) { Level().Objects.SingleUpdate(act_npcs[i]); }

		bool look_begin(size_t i)
		{
			if (!i)
			{
				act_moving = false;
				start();
				CCF_Skeleton::wait_for_bones(true);
			}
			return act_npcs[i]->act_look_begin();
		}

		void look(size_t i)
		{
			PROF_EVENT("npc_act look", PROF_CAT(AI));
			act_npcs[i]->act_look();
		}

		void look_end()
		{
			act_moving = false;
			CCF_Skeleton::wait_for_bones(false);
			if (!act_npcs.empty())
				stop(ai_counters::npc_look);
		}

		void commit(size_t i, bool looked) { act_npcs[i]->act_commit(looked); }
	};
}

bool npc_act::moving()
{
	return act_moving;
}

void npc_act::update(const xr_vector<CObject*>& objects)
{
	if (!enabled)
		return;

	PROF_EVENT("npc_act::update", PROF_CAT(AI));
	// mt_npc_act 3: every 600 frames, what the answers asked ahead were worth
	planner_ahead::compare = enabled >= 3;
	if (planner_ahead::compare && !(Device.dwFrame % 600))
		Msg("* mt_npc_act 3: %u answers asked ahead, %u of them different when asked again",
		    planner_ahead::used.exchange(0), planner_ahead::different.exchange(0));
	act_npcs.clear();
	for (CObject* object : objects)
	{
		if (!object->UpdateCL_in_phases())
			continue;

		CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(object);
		// An object can be in the list twice
		if (stalker && stalker->act_enlist())
			act_npcs.push_back(stalker);
	}

	// Without NPCs too: the rays and obstacles asked for last frame are dropped there
	act_flags.assign(act_npcs.size() + 1, 0);
	act_world world;
	frame(world, act_npcs.size(), &act_flags.front(), CPU::ParallelThreads(threads),
	      [](size_t lanes, const auto& body)
	      {
		      xr_parallel_for(size_t(0), lanes, [&body](size_t lane) { body(lane); });
	      });
	act_npcs.clear();
}
