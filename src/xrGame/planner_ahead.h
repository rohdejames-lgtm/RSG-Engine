#pragma once
#include <atomic>

// mt_npc_act 2: the check "does the plan for the weapon still hold" asks its evaluators on a worker, before the NPCs
// move one after the other, see CProblemSolver::answers_ahead. 3: the answers are asked again when they are used, the
// fresh one counts, and the two are compared
namespace planner_ahead
{
	extern int compare; // set once a frame by npc_act::update
	extern std::atomic<unsigned> used; // answers taken from ahead, since the last report
	extern std::atomic<unsigned> different; // of them not the same when asked again (compare only)
}
