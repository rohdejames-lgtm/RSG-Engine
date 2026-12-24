#pragma once
// ai_snapshot 1: once a frame all living objects and the pairs "who may ask
// about whom" are written down as plain data (npc_frame.h). Readers: the
// stored relation test, script workers, compare mode.
#include "npc_frame.h"

namespace npc_snapshot
{
	extern int enabled; // console variable ai_snapshot: 0 off, 1 rows and enemy pairs, 2 also the vision pairs
	extern int use_relation; // console variable ai_snapshot_relation: the enemy manager takes the stored relation
	extern int wanted_by_workers; // script workers need it whatever the console variable says; value as above

	// Main thread, directly after the objects' frame update and before any task of the frame starts
	void on_frame_moved();
	// The newest frame, or nothing. Any thread.
	std::shared_ptr<const npc_frame> current();
	// Level unload
	void drop();
	// The scripts were loaded again
	void on_script_reload();
	// Console command ai_snapshot_dump
	void dump();
}
