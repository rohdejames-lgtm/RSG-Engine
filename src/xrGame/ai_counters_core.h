#pragma once
// Call and time counters for the places where NPC thinking enters Lua or does
// work that could move to other cores. No engine headers: tests/ai_counters
// builds this file alone.
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace ai_counters
{
	enum kind
	{
		enemy_script = 0, // CEnemyManager::useful -> enemy callback
		visible_script, // visual_memory_manager.get_visible_value
		evaluator_script, // every script property evaluator (friend in line of fire is one of them)
		relation, // is_relation_enemy in CEnemyManager::useful
		planner_search, // graph search in CProblemSolver::solve
		snapshot_build, // ai_snapshot: rows and pairs
		// The per-frame update, main thread. Times include what is nested: level_objects holds all
		// the others, npc_update the npc_* ones, npc_move npc_doors and npc_obstacles
		level_objects, // IGame_Level::OnFrame: every object's UpdateCL
		npc_update, // CAI_Stalker::UpdateCL
		npc_handler, // weapon planner (script callbacks, firing)
		npc_move, // CMovementManager::on_frame, monsters included
		npc_doors, // doors near the NPC
		npc_obstacles, // physics objects in the way
		npc_animation, // choice of the animations, monsters included
		npc_physics, // CCharacterPhysicsSupport::in_UpdateCL
		npc_sight, // where to look
		npc_cover_look, // SetLessCoverLook, part of npc_sight
		npc_steps, // foot steps
		npc_gather, // mt_npc_gather: the batch before the updates
		npc_ahead, // mt_npc_act: first parallel phase, as long as the main thread is in it
		npc_look, // mt_npc_act: second one, likewise. npc_sight is the sum over all threads then
		net_update, // state of all online objects to their server entities, game thread
		snapshot_rows, // objects
		snapshot_pairs, // who may ask about whom, with the next
		snapshot_relation, // relations looked up again, the others came from the cache
		workers_post, // handing the frame to the script workers
		kind_count
	};

	inline const char* name(int k)
	{
		static const char* const names[kind_count] = {
			"enemy_script", "visible_script", "evaluator_script", "relation", "planner_search", "snapshot_build",
			"level_objects", "npc_update", "npc_handler", "npc_move", "npc_doors", "npc_obstacles",
			"npc_animation", "npc_physics", "npc_sight", "npc_cover_look", "npc_steps", "npc_gather", "npc_ahead", "npc_look", "net_update",
			"snapshot_rows", "snapshot_pairs", "snapshot_relation", "workers_post"
		};
		return (k >= 0 && k < kind_count) ? names[k] : "?";
	}

	struct totals
	{
		uint64_t calls[kind_count];
		uint64_t ticks[kind_count];
	};

	// Added to from the main thread and from the game thread, read by whoever prints
	class table
	{
	public:
		table()
		{
			for (int i = 0; i < kind_count; ++i)
			{
				m_calls[i].store(0, std::memory_order_relaxed);
				m_ticks[i].store(0, std::memory_order_relaxed);
			}
		}

		void add(kind k, uint64_t ticks)
		{
			m_calls[k].fetch_add(1, std::memory_order_relaxed);
			m_ticks[k].fetch_add(ticks, std::memory_order_relaxed);
		}

		// Returns what was counted since the last take and starts again from zero
		void take(totals& out)
		{
			for (int i = 0; i < kind_count; ++i)
			{
				out.calls[i] = m_calls[i].exchange(0, std::memory_order_relaxed);
				out.ticks[i] = m_ticks[i].exchange(0, std::memory_order_relaxed);
			}
		}

	private:
		std::atomic<uint64_t> m_calls[kind_count];
		std::atomic<uint64_t> m_ticks[kind_count];
	};

	// One log line for one kind, averaged over the frames of the period
	inline int format(char* buffer, size_t size, int k, const totals& t, uint64_t ticks_per_second, uint32_t frames)
	{
		if (!frames)
			frames = 1;
		if (!ticks_per_second)
			ticks_per_second = 1;
		const double ms = double(t.ticks[k]) * 1000.0 / double(ticks_per_second);
		return snprintf(buffer, size, "%-16s %8.1f calls/frame %8.3f ms/frame %8.2f us/call", name(k),
		                double(t.calls[k]) / frames, ms / frames, t.calls[k] ? ms * 1000.0 / double(t.calls[k]) : 0.0);
	}
}
