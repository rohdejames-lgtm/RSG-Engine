#pragma once
// Script workers (lua_workers): Lua states of their own on threads of their own
// that work out answers about pairs of NPCs ahead of time. NPC updates only
// read the last finished answer from the board (script_answers.h); without one
// the original script is asked, as always.
#include "script_answers.h"

class CGameObject;

namespace script_workers
{
	extern int actor_pairs; // console variable lua_workers_actor: pairs with the player may use answers too
	extern int max_age_enemy_ms; // console variable lua_workers_max_age_enemy
	extern int max_age_script_ms; // console variable lua_workers_max_age_script: kinds asked through lua_workers.answer

	script_answers::boards& boards();

	// The last finished answer of this kind about the two objects, when it is not
	// older than max_age_ms and was made for these very objects. Any thread.
	bool answer(int kind, const CGameObject* observer, const CGameObject* target, u32 max_age_ms, float& value, u32& age_ms);

	// ai_compare 1, after the enemy callback has given "script_result"
	void compare_enemy(const CGameObject* observer, const CGameObject* target, bool script_result);

	// Level unload; scripts loaded again
	void on_level_unload();
	void on_script_reload();
}
