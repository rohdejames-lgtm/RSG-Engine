#pragma once
#include <atomic>
#include <cstddef>

// mt_npc_act: the per-frame update of the NPCs in phases, so that several cores work on it. No engine headers:
// tests/npc_act builds this file alone.
//
//   ahead    several threads  reads the world as the last frame left it, writes only what belongs to one NPC
//   move     one, in order    weapon handling, scripts, physics, sounds: everything that touches others
//   look     several threads  every NPC has moved. Reads the others, writes only the NPC itself. What the others
//                             read as well (its body matrix) is kept back
//   commit   one, in order    what look kept back, foot steps, and the whole look of NPCs that may not run on a worker
//
// Which thread does an NPC never decides anything, so the result is the same for every number of threads.
namespace npc_act
{
	enum { threads_default = 8, threads_most = 16 };

	// The jobs 0 .. count - 1 on at most "threads" threads, the caller among them. Each thread takes the next job
	// from one counter. Parallel: (lanes, body) calls body(0 .. lanes - 1) at the same time and returns when all are done
	template <typename Parallel, typename Body>
	inline void share(size_t count, unsigned threads, const Parallel& parallel, const Body& body)
	{
		if (threads > threads_most)
			threads = threads_most;
		if (threads < 2 || count < 2)
		{
			for (size_t i = 0; i < count; ++i)
				body(i);
			return;
		}
		std::atomic<size_t> next(0);
		parallel(count < threads ? count : size_t(threads), [&next, &body, count](size_t)
		{
			for (size_t i; (i = next.fetch_add(1, std::memory_order_relaxed)) < count;)
				body(i);
		});
	}

	// World: ahead_begin() returns the number of jobs of ahead(job); ahead_end(); move(npc); look_begin(npc) is true if
	// look(npc) may run on a worker; look_end(); commit(npc, looked). on_worker: room for one flag per NPC
	template <typename World, typename Parallel>
	inline void frame(World& world, size_t npcs, unsigned char* on_worker, unsigned threads, const Parallel& parallel)
	{
		share(world.ahead_begin(), threads, parallel, [&world](size_t job) { world.ahead(job); });
		world.ahead_end();

		for (size_t i = 0; i < npcs; ++i)
			world.move(i);

		for (size_t i = 0; i < npcs; ++i)
			on_worker[i] = world.look_begin(i) ? 1 : 0;
		share(npcs, threads, parallel, [&world, on_worker](size_t i)
		{
			if (on_worker[i])
				world.look(i);
		});
		world.look_end();

		for (size_t i = 0; i < npcs; ++i)
			world.commit(i, on_worker[i] != 0);
	}

	// Who stands in the line of fire. The rays are traced on workers, all of them; this goes through the hits with the
	// early exits of CAI_Stalker::can_kill_entity_from: ahead, below, above, left, right
	enum { fire_rays = 5 };

	struct fire_answer
	{
		bool enemy;
		bool member;
		float distance;
	};

	// Hit: m_entity (0 - nobody alive), m_pick_distance
	template <typename Hit, typename IsEnemy>
	inline fire_answer fire_line(const Hit* hits, const IsEnemy& is_enemy)
	{
		fire_answer result = {false, false, 0.f};
		bool enemy_ahead = false;
		for (int i = 0; i < fire_rays; ++i)
		{
			if (hits[i].m_entity)
			{
				if (is_enemy(hits[i].m_entity))
					result.enemy = true;
				else
					result.member = true;
			}
			if (hits[i].m_pick_distance > result.distance)
				result.distance = hits[i].m_pick_distance;

			if (i < 2)
			{
				if (result.member && result.enemy)
					break;
				continue;
			}

			// The rays to the sides look for friends only
			if (i == 2)
				enemy_ahead = result.enemy;
			else
				result.enemy = enemy_ahead;

			if (result.member)
				break;
		}
		return result;
	}
}
