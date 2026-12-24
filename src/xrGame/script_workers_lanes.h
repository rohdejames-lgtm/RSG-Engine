#pragma once
// Script lanes (lua_lanes): copies of hot script functions in Lua states of the engine's own,
// asked at the moment the engine needs the answer, on whichever thread asks. See
// script_workers_lanes_core.h for the rules and docs/script-lanes.md for the whole picture.
// Lane files are gamedata\scripts_lanes\*.lua; what the game's scripts see is the table lua_lanes
// (script_workers_lanes_api.h).
#include "script_workers_lanes_core.h"

class CCustomMonster;
class CGameObject;
struct lua_State;

namespace script_workers
{
	namespace lanes
	{
		extern int setting; // console variable lua_lanes: 0 off, 1 lanes answer, 2 the scripts answer and the lanes are compared

		// ---- "how much more does observer see of target": visual_memory_manager.get_visible_value ----

		// The game thread, where the script would be called. The numbers are the script's arguments.
		//   1: value is what the script would have returned
		//   0: call the script
		//   2: call the script, then visible_compare with its answer (lua_lanes 2)
		int visible_answer(const CCustomMonster* observer, const CGameObject* target, float time_delta, float time_quant,
		                   float luminocity, float velocity_factor, float velocity, float distance, float object_distance,
		                   float always_visible_distance, float& value);
		void visible_compare(const CCustomMonster* observer, const CGameObject* target, float script_value);

		// ---- for a read-only phase on several threads ----
		// Any thread, while no script runs and nothing is committed. All questions of one observer are
		// asked in their old order by one thread with the same row. Nothing is used before commit(),
		// which also refuses the answers of a row that follow one the script had to give.
		bool visible_ask(const CCustomMonster* observer, const CGameObject* target, float time_delta, float time_quant,
		                 float luminocity, float velocity_factor, float velocity, float distance, float object_distance,
		                 float always_visible_distance, script_lanes::answer& out, script_lanes::job* row);
		// Game thread, in the order the script would have been asked. True: value is the script's answer.
		// False: call the script (everything needed for that has been done).
		bool commit(script_lanes::answer& answer, float& value);
		// Game thread: the script is about to be called for a question no lane answered
		void before_script(int kind, u32 observer_id);

		// ---- called from script_workers.cpp ----
		void on_frame_moved(); // main thread, before any NPC thinks
		void on_level_unload();
		void before_script_reload();
		void on_script_reload();
		void shutdown();
		void dump();
		void register_script_table(lua_State* L);
	}
}
