#pragma once
#include <atomic>
#include <cstdint>

// "Is this my enemy": what the script's answer about a pair of NPCs will be, said by the script itself.
//
// The enemy callback of an NPC is a script. In a fight nearly all the time of its answer goes into finding out, again,
// what did not change: who the two are, their squads, their jobs. What does change from one question to the next is
// the distance. So a script that knows its own rules may say after an answer (game_object:enemy_answer_holds):
//     "until I say otherwise this callback answers true up to this distance and false beyond that one,
//      and all it does besides is write the enemy's id, or nil, to the field enemy_id of the table I gave you"
// and the engine answers such questions itself, with that write. "Until I say otherwise" is three numbers: one for
// everything (enemy_answers_changed()), one for each of the two objects (game_object:enemy_answers_changed()). The
// script raises them when something its answer depends on has changed; the engine asks it once per frame to look,
// before the first answer of that frame is taken from a zone (enemy_answers_frame).
//
// Without a script that says so nothing here is used. docs/hearing.md.
namespace enemy_zones
{
	struct claim
	{
		uint32_t world; // 0 - none
		uint32_t self;
		uint32_t other;
		double true_upto;
		double false_beyond;
	};

	enum { ask = -1, no = 0, yes = 1 };

	// Numbers that are never given twice, so one of a new object is never the one of an old object with its id
	inline std::atomic<uint32_t>& serial()
	{
		static std::atomic<uint32_t> value(1);
		return value;
	}

	inline uint32_t next_serial()
	{
		uint32_t value = serial().fetch_add(1, std::memory_order_relaxed);
		if (!value)
			value = serial().fetch_add(1, std::memory_order_relaxed);
		return value;
	}

	inline std::atomic<uint32_t>& world()
	{
		static std::atomic<uint32_t> value(next_serial());
		return value;
	}

	// xrGame, enemy_manager.cpp. frame: the function the engine calls once per frame before it takes the first answer
	// from a zone, 0 - none. scripts_closing: before the scripts' state is closed, nothing of it may be kept
	// (luabind's functor is not named here: this file is also compiled without the engine)
	void scripts_closing();
	extern uint32_t scripts_generation;
	extern uint32_t given, asked;

	// The claim a script may make: the zones do not overlap and are numbers. They may touch: "true up to 60, false
	// beyond 60" leaves no distance to ask about
	inline bool valid(double true_upto, double false_beyond)
	{
		return (true_upto == true_upto) && (false_beyond == false_beyond) && (true_upto <= false_beyond);
	}

	// The script compares the distance, a float, with its numbers, doubles: "dist > range" is false, "dist <= least"
	// lets through. The same comparisons here
	inline int decide(const claim& c, uint32_t world_now, uint32_t self_now, uint32_t other_now, float distance)
	{
		if (!c.world || (c.world != world_now) || (c.self != self_now) || (c.other != other_now))
			return ask;
		const double d = distance;
		if (d <= c.true_upto)
			return yes;
		if (d > c.false_beyond)
			return no;
		return ask;
	}
}
