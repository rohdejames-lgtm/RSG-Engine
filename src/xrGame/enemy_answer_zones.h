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
		// Between the two distances (game_object:enemy_answer_between, console variable ai_enemy_between): the rules the
		// script's function has left for this pair there, as its numbers. Below 0: the pair has no such rule
		bool between; // told
		uint8_t weather; // which of the frame's night and rain factors are this pair's
		double memory; // further than this and the enemy does not see me: no enemy
		double height; // further than 0.999 of this, more than this apart in height, neither sees the other: no enemy
		double range, least; // further than least and further than range * night * rain: no enemy
	};

	// What the script says once per frame, in its look: how much of "range" is left by the hour and by the rain. One
	// pair of factors for each kind of pair the script knows (monsters, story characters, all others); a pair names its
	// own when it claims. Only the factors of this very frame are used
	enum { weather_slots = 16 };
	struct weather_now
	{
		double night, rain;
		uint32_t frame;
	};
	extern weather_now weather[weather_slots];
	// Console variable ai_enemy_between: 0 the script answers between the zones, as before; 1 the engine does where the
	// script told its rules; 2 the script answers and the engine's answer is held against it
	extern int between_setting;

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
	// Before the listeners judge (mt_hearing 2), game thread: the look of this frame, which else comes with the first answer
	void before_judging();
	// The script promises that the enemy callback of an NPC with a table (enemy_answer_note) changes nothing that a
	// judgement depends on, whoever it is asked about, besides that table and what it reports (enemy_answers_quiet).
	// Without the promise only an answer with a claim is trusted. Over with every enemy_answers_frame
	extern bool quiet;
	extern uint32_t scripts_generation;
	extern uint32_t given, asked;

	// Why the callback was asked, and what became of the claims. Counted always, in the thread that asks (one at a time)
	struct counts
	{
		uint32_t given, asked; // answers from a zone, answers of the callback
		uint32_t no_table; // asked: this NPC's callback has not been described (enemy_answer_note)
		uint32_t no_claim; // asked: nothing claimed about this pair
		uint32_t old_world, old_self, old_other; // asked: claimed, but something changed since for all, the NPC, the enemy
		uint32_t between; // asked: distance between the zones; also dead, unknown relation, table that cannot be written
		uint32_t claims, claims_refused; // enemy_answer_holds: taken, not taken
		uint32_t cleared; // NPCs whose claims were all dropped: callback or table set again
		uint32_t world_changes, object_changes; // enemy_answers_changed
		uint32_t looks; // calls of the script's function of the frame
		// ai_enemy_between: rules told, answers given from them, and with 2 answers compared and found different
		uint32_t between_claims, between_given, between_compared, between_different;
	};
	extern counts count;
	// ai_counters 1: a line for the last period, frames 0 - the period begins
	void report(uint32_t frames);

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

	inline bool between_valid(double memory, double height, double range, double least, int slot)
	{
		return (memory == memory) && (memory >= 0) && (height == height) && (range == range) && (least == least) &&
		       (slot >= 0) && (slot < weather_slots);
	}

	enum { sees_unknown = -1, sees_no = 0, sees_yes = 1 };

	// The answer for a distance between the zones of a claim that still holds: the lines of the script's function that
	// are left for two ordinary stalkers, in its order and with its comparisons. The script works with doubles and gets
	// distance and heights as floats; "range * night * rain" is multiplied from the left, so nothing here may be
	// reordered or fused by the compiler.
	//   sees(false): does the enemy see me, sees(true): do I see the enemy; asked only when a rule needs it, each at
	//   most once. sees_unknown (a thread that may not ask): the answer is "ask" then.
#ifdef _MSC_VER
#pragma float_control(precise, on, push)
#endif
	template <typename Sees>
	inline int decide_between(const claim& c, double night, double rain, float distance, float y_self, float y_other, Sees&& sees)
	{
		if (!c.between)
			return ask;
		const double d = distance;
		int enemy_sees = 2; // not asked yet
		// "if dist > memoryDistance and not enemy:see(npc) then return false"
		if (d > c.memory)
		{
			enemy_sees = sees(false);
			if (enemy_sees == sees_unknown)
				return ask;
			if (enemy_sees == sees_no)
				return no;
		}
		// "if height and dist > height * 0.999 and abs(npc.y - enemy.y) > height and not npc:see(enemy) and not enemy:see(npc)"
		if (c.height >= 0)
		{
			const double edge = c.height * 0.999;
			double apart = double(y_self) - double(y_other);
			if (apart < 0)
				apart = -apart;
			if ((d > edge) && (apart > c.height))
			{
				const int self_sees = sees(true);
				if (self_sees == sees_unknown)
					return ask;
				if (self_sees == sees_no)
				{
					if (enemy_sees == 2)
						enemy_sees = sees(false);
					if (enemy_sees == sees_unknown)
						return ask;
					if (enemy_sees == sees_no)
						return no;
				}
			}
		}
		// "if dist > range then return false" without a least range; with one, only beyond it, and then also
		// "range = range * night * rain * 1; if dist > range then return false"
		if (c.range >= 0)
		{
			if (c.least < 0)
			{
				if (d > c.range)
					return no;
			}
			else if (d > c.least)
			{
				if (d > c.range)
					return no;
				volatile double left = c.range * night;
				left = left * rain;
				left = left * 1.0;
				if (d > left)
					return no;
			}
		}
		return yes;
	}
#ifdef _MSC_VER
#pragma float_control(pop)
#endif
}
