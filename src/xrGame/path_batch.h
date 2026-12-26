#pragma once

#include "path_stamps.h"

// Builds the level and detail paths of several NPCs at once, on several cores.
//
// A search normally uses the one graph engine and marks closed vertices in the level graph's one access mask.
// A worker gets its own engine and its own marks instead: while g_path_context is set, CAI_Space::graph_engine()
// and the CLevelGraph mask functions use it. Everything that touches other objects stays on the calling thread.

class CGraphEngine;
class CLevelPathBuilder;

struct CPathContext
{
	CGraphEngine* engine;
	CPathStamps stamps; // vertex is closed if its stamp is the current epoch
	u32 epoch;

	IC bool masked(u32 vertex_id) const { return stamps[vertex_id] == epoch; }
	IC void mask(u32 vertex_id) { stamps[vertex_id] = epoch; }
	IC void unmask(u32 vertex_id) { stamps[vertex_id] = 0; }

	IC void open_all()
	{
		if (++epoch)
			return;
		stamps.clear();
		epoch = 1;
	}
};

// Not thread_local: that adds an initialisation check to every use in another file
extern __declspec(thread) CPathContext* g_path_context;

namespace path_batch
{
	extern int workers; // console variable mt_paths, 0 = off
	extern int level_path_max_per_frame; // console variable ai_level_path_max_per_frame, 0 = no limit

	// False when this frame's level path searches are used up: the NPC asks again on its next update
	bool admit();

	void add(CLevelPathBuilder* builder);
	void remove(CLevelPathBuilder* builder);
	void free_contexts();

	// Restrictions are shared between NPCs, set up on first use and counted without atomics.
	// Does nothing outside a batch.
	struct restriction_lock
	{
		restriction_lock();
		~restriction_lock();
	};
}
