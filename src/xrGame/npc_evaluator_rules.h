#pragma once
#include <cstring>

// What the evaluators made by property_evaluator_npc answer. Npc gives movement(), mental(), body() as numbers, as the
// scripts get them, turning() and goal(), the wanted state set by game_object:set_state_goal. Tested against the evaluators of state_mgr_*.script in tests/script_help.

namespace npc_evaluator
{
	enum kind
	{
		movement, // target_movement_type() == value
		mental,   // target_mental_state() == value
		body,     // target_body_state() == value
		// These ask the goal; without one there is no answer
		want_movement, // the goal's movement == value
		want_mental,
		want_body,
		movement_reached, // no demand, or target_movement_type() is the goal's and the body does not turn; value not used
		mental_reached,   // no demand, or target_mental_state() is the goal's
		body_reached,
		unknown
	};

	inline const char* const* names()
	{
		static const char* const all[] = {
			"movement", "mental", "body", "want_movement", "want_mental", "want_body",
			"movement_reached", "mental_reached", "body_reached"
		};
		return all;
	}

	inline kind find(const char* name)
	{
		for (int i = 0; name && i < unknown; ++i)
			if (!strcmp(names()[i], name))
				return kind(i);
		return unknown;
	}

	// movement, mental and bodystate of the entry in state_lib.states
	struct state_goal
	{
		struct part
		{
			bool demanded = false; // false: nil in the script
			double value = 0;

			bool is(double v) const { return demanded && value == v; }
		};

		bool known = false;
		part movement, mental, body;
	};

	inline bool needs_goal(kind what) { return what >= want_movement && what < unknown; }

	template <typename Npc>
	bool holds(kind what, double value, const Npc& npc)
	{
		switch (what)
		{
		case movement: return npc.movement() == value;
		case mental: return npc.mental() == value;
		case body: return npc.body() == value;
		case want_movement: return npc.goal().movement.is(value);
		case want_mental: return npc.goal().mental.is(value);
		case want_body: return npc.goal().body.is(value);
		case movement_reached:
			return !npc.goal().movement.demanded || (npc.goal().movement.value == npc.movement() && !npc.turning());
		case mental_reached: return !npc.goal().mental.demanded || npc.goal().mental.value == npc.mental();
		case body_reached: return !npc.goal().body.demanded || npc.goal().body.value == npc.body();
		default: return false;
		}
	}
}
