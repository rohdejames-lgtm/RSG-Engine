#pragma once

class CObject;

// The per-frame update of the NPCs on several cores, see npc_act_core.h and docs/npc-act.md
namespace npc_act
{
	extern int enabled; // console variable mt_npc_act
	extern int threads; // console variable mt_npc_act_threads, 1 to 16

	// True while an NPC's UpdateCL stops after moving; looking around and foot steps follow for all of them
	bool moving();

	// Main thread, inside the object updates of the frame, before the first of them
	void update(const xr_vector<CObject*>& objects);
}
