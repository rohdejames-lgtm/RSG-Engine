#pragma once
// Script workers (lua_workers): Lua states of their own on threads of their own
// that work out answers about pairs of NPCs ahead of time, from the frame
// snapshot (npc_frame.h). NPC updates only read the last finished answer from
// the board (script_answers.h); without one the original script is asked, as
// always. Worker files are gamedata\scripts_worker\*.lua; the functions the
// game's scripts get are in script_workers_export.cpp.
#include "script_answers.h"

class CGameObject;
struct npc_row;
struct npc_frame_head;

namespace script_workers
{
	extern int setting; // console variable lua_workers: 0 off, 1 to 8 worker threads, -1 auto (as many as it takes)
	extern int actor_pairs; // console variable lua_workers_actor: pairs with the player are worked out and used too
	extern int max_age_enemy_ms; // console variable lua_workers_max_age_enemy
	extern int max_age_script_ms; // console variable lua_workers_max_age_script: kinds asked through lua_workers.answer
	extern int use_jit; // console variable lua_workers_jit
	extern int mem_mb; // console variable lua_workers_mem_mb: limit for one worker state; all 16 must fit the 64 MB arena

	script_answers::boards& boards();

	// Workers are on and their files are loaded
	bool running();
	// The kind has a worker function that has not been switched off
	bool kind_loaded(int kind);

	// The last finished answer of this kind about the two objects, when it is not
	// older than max_age_ms and was made for these very objects. Any thread.
	bool answer(int kind, const CGameObject* observer, const CGameObject* target, u32 max_age_ms, float& value, u32& age_ms);
	// The same for a script, counted as a question for the miss rate. max_age_ms 0: the kind's own limit.
	bool script_answer(const char* kind, const CGameObject* observer, const CGameObject* target, u32 max_age_ms, float& value, u32& age_ms);

	// The enemy manager's route: instead of the enemy callback of an NPC that
	// asked for it (lua_workers.engine_route). False: no answer, ask the callback.
	bool enemy_answer(const CGameObject* observer, const CGameObject* target, bool& result);

	// ai_compare 1, after the enemy callback has given "script_result"
	void compare_enemy(const CGameObject* observer, const CGameObject* target, bool script_result);

	// Facts published by the game's scripts, for the snapshot builder
	void publish(u16 id, u32 spawn_serial, u32 slot, float value);
	void publish_frame(u32 slot, float value);
	void fill_facts(npc_row* rows, size_t count);
	void fill_frame_facts(npc_frame_head& head);

	// Main thread, right after the snapshot of the frame was built
	void on_frame_moved();
	// Level unload
	void on_level_unload();
	// Before the game's Lua state is closed: let go of everything that belongs to it
	void before_script_reload();
	// The game's scripts were loaded again
	void on_script_reload();
	// Game exit
	void shutdown();
	// Console command lua_workers_dump
	void dump();
}
