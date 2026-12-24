#include "pch_script.h"
#include "script_workers.h"
#include "script_workers_lanes.h"
#include "ai_compare.h"
#include "script_game_object.h"
#include "GameObject.h"
#include "CustomMonster.h"
#include "memory_manager.h"
#include "enemy_manager.h"

using namespace luabind;

// What the game's scripts see of the script workers: table lua_workers.

namespace script_workers
{
	void set_finish(const char* kind_name, const ::luabind::functor<bool>& function, bool pure);
}

// lua_workers.publish(npc, slot, number): a fact only scripts know, for npc_row.script[slot] of the
// following snapshots. Slots 0 to 15. Call it when the fact changes, not every frame.
static void lw_publish(CScriptGameObject* npc, u32 slot, float value)
{
	if (npc)
		script_workers::publish(npc->object().ID(), npc->object().spawn_time(), slot, value);
}

// lua_workers.publish_frame(slot, number): a fact about the whole frame (weather, time, a setting),
// for script[slot] of the frame head the worker function gets as its fifth argument
static void lw_publish_frame(u32 slot, float value)
{
	script_workers::publish_frame(slot, value);
}

// local ok, value, age_ms = lua_workers.answer(kind, npc, target)
// ok is false when there is no usable answer: then do what the original did
static bool lw_answer(LPCSTR kind, CScriptGameObject* npc, CScriptGameObject* target, float& value, float& age_ms)
{
	value = 0.f;
	age_ms = 0.f;
	if (!kind || !npc || !target)
		return false;
	u32 age = 0;
	if (!script_workers::script_answer(kind, &npc->object(), &target->object(), 0, value, age))
		return false;
	age_ms = float(age);
	return true;
}

// lua_workers.finish(kind, fn [, pure]): fn(npc, target, worker_verdict) -> final verdict, on the game's
// state, where the enemy manager uses a worker answer (kind "enemy", NPCs with engine_route).
// pure: fn fires no callbacks and changes nothing, so compare mode may call it as well.
static void lw_finish(LPCSTR kind, const functor<bool>& function)
{
	script_workers::set_finish(kind, function, false);
}

static void lw_finish_pure(LPCSTR kind, const functor<bool>& function, bool pure)
{
	script_workers::set_finish(kind, function, pure);
}

// lua_workers.engine_route(npc, true): this NPC's enemy callback is the function the "enemy" worker
// replaces, so the engine may take the worker's answer in its place. Any later set_enemy_callback
// switches it off again.
static void lw_engine_route(CScriptGameObject* npc, bool enable)
{
	CCustomMonster* monster = npc ? smart_cast<CCustomMonster*>(&npc->object()) : nullptr;
	if (monster)
		monster->memory().enemy().worker_route(enable);
}

// lua_workers.compare(kind, npc, target, old): for kinds a script asks for itself. With ai_compare 1
// the script goes on using its own result "old" and reports it here to have it compared.
static void lw_compare(LPCSTR kind, CScriptGameObject* npc, CScriptGameObject* target, float old_value, bool boolean)
{
	if (!ai_compare::enabled || !kind || !npc || !target)
		return;
	float value = 0.f;
	u32 age = 0;
	const bool has = script_workers::script_answer(kind, &npc->object(), &target->object(), 0, value, age);
	const int compare_kind = boolean ? ai_compare::kind_script : ai_compare::kind_visible;
	ai_compare::add(ai_compare::kind_script, kind, &npc->object(), &target->object(), old_value, value, has,
	                !has || ai_compare::same(compare_kind, old_value, value), age,
	                npc->object().Position().distance_to(target->object().Position()), 0, 0);
}

static void lw_compare_bool(LPCSTR kind, CScriptGameObject* npc, CScriptGameObject* target, bool old_value)
{
	lw_compare(kind, npc, target, old_value ? 1.f : 0.f, true);
}

static void lw_compare_number(LPCSTR kind, CScriptGameObject* npc, CScriptGameObject* target, float old_value)
{
	lw_compare(kind, npc, target, old_value, false);
}

// lua_workers.loaded(kind): workers are on and this kind's worker function is in use
static bool lw_loaded(LPCSTR kind)
{
	return kind && script_workers::kind_loaded(script_workers::boards().find(kind));
}

static bool lw_comparing()
{
	return !!ai_compare::enabled;
}

#pragma optimize("s",on)
void script_workers_register(lua_State* L)
{
	module(L, "lua_workers")
	[
		def("publish", &lw_publish),
		def("publish_frame", &lw_publish_frame),
		def("answer", &lw_answer, pure_out_value<4>() + pure_out_value<5>()),
		def("finish", &lw_finish),
		def("finish", &lw_finish_pure),
		def("engine_route", &lw_engine_route),
		def("compare", &lw_compare_bool),
		def("compare", &lw_compare_number),
		def("loaded", &lw_loaded),
		def("comparing", &lw_comparing)
	];
	// The table lua_lanes
	script_workers::lanes::register_script_table(L);
}
