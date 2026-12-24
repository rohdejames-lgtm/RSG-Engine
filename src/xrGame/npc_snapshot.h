#pragma once
// Once a frame all living objects and the pairs "who may ask about whom" are
// written down as plain data (npc_frame.h), but only while somebody reads it:
// the stored relation test, script workers, compare mode, a dump.
#include "npc_frame.h"

class CEntityAlive;

namespace npc_snapshot
{
	extern int enabled; // console variable ai_snapshot: 0 only for script workers, 1 and 2 also for the relation test and ai_compare
	extern int use_relation; // console variable ai_snapshot_relation: the enemy manager takes the stored relation

	// What script workers need, whatever the console variable says
	struct worker_wish
	{
		// Per list: the pairs of an observer are collected again this often; 0: nobody asks for the list
		uint32_t interval_ms[npc_frame_space::list_count];
		bool with_actor; // pairs with the player, too

		worker_wish() : with_actor(false)
		{
			for (int i = 0; i < npc_frame_space::list_count; ++i)
				interval_ms[i] = 0;
		}

		bool any() const
		{
			for (int i = 0; i < npc_frame_space::list_count; ++i)
				if (interval_ms[i])
					return true;
			return false;
		}
	};
	extern worker_wish wanted_by_workers;

	// CEntityAlive tells about its spawn and its end, main thread
	void add_living(CEntityAlive* entity);
	void remove_living(CEntityAlive* entity);

	// Main thread, directly after the objects' frame update and before any task of the frame starts
	void on_frame_moved();
	// The newest frame, or nothing. Any thread.
	std::shared_ptr<const npc_frame> current();
	// Level unload
	void drop();
	// The scripts were loaded again
	void on_script_reload();
	// Console command ai_snapshot_dump: the next frame is built with everything and goes to the log
	void dump();
}
