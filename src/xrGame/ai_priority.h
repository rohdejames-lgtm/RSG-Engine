#pragma once
// ai_priority: how much each NPC matters right now, and what may be left out when there is too much to think about.
// The rules are in xrEngine/xrShedulerPriority.h, the scheduler acts on them. This side collects the facts.
#include "../xrEngine/xrShedulerPriority.h"

class CObject;
class CCustomMonster;

namespace ai_priority
{
	extern int skip_optional; // console variable ai_priority_skip_optional
	extern int log; // console variable ai_priority_log

	// Kept in every CCustomMonster. Not saved: a script that pins an NPC does it again after loading
	struct state
	{
		sheduler_priority::importance found; // before the places of the top tiers are given out
		u32 judged = 0;
		u32 hit_time = 0; // 0 - never
		u32 player_hit_time = 0;
		u32 pin_until = 0; // u32(-1) - until it is taken back
		u8 pin = sheduler_priority::tier_none;
		bool listed = false;
	};

	// The questions below are a few reads each and may be asked anywhere NPC code runs (UpdateCL included)

	// 1 critical, 2 high, 3 normal, 4 low, 5 idle; 0 - dead, not looked at yet, or ai_priority is 0
	u8 tier(const CCustomMonster& npc);
	// 0 - no overload, nothing is put off; 1 - everything that may wait waits as long as it may
	float load();
	// Last resort: this NPC should leave out optional work now
	bool trim(const CCustomMonster& npc);
	// ... and has done so
	void trimmed(const CCustomMonster& npc);

	void pin(CCustomMonster& npc, u8 tier, u32 time_ms); // tier 0 - no longer
	void on_hit(CCustomMonster& npc, const CObject* who);

	void add(CCustomMonster& npc);
	void remove(CCustomMonster& npc);
	// Main thread, directly after the objects' frame update and before any task of the frame starts
	void on_frame_moved();

	// Counters to the log; console command ai_priority_stats [reset]
	void dump();
	void reset();
}
