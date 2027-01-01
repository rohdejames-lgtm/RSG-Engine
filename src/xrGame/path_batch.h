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
	CPathMarks marks; // the closed vertices

	// max_vertex_count: what CGraphEngine takes
	explicit CPathContext(u32 max_vertex_count);
	~CPathContext();
	CPathContext(const CPathContext&) = delete;
	CPathContext& operator=(const CPathContext&) = delete;

	IC bool masked(u32 vertex_id) const { return marks.closed(vertex_id); }
	IC void mask(u32 vertex_id) { marks.close(vertex_id); }
	IC void unmask(u32 vertex_id) { marks.open(vertex_id); }
	IC void open_all() { marks.open_all(); }

	// bytes taken by now: the search memory of the engine and the closed vertices
	size_t memory() const;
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
