#include "pch_script.h"
#include "evaluator_answers.h"
#include "script_answer_rules.h"
#include "script_property_evaluator_wrapper.h"
#include "script_game_object.h"
#include "script_game_object_impl.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "action_planner.h"
#include "memory_manager.h"
#include "enemy_manager.h"
#include "danger_manager.h"
#include "entity_alive.h"
#include "InventoryOwner.h"
#include "inventory.h"
#include "ai_space.h"
#include "script_engine.h"
#include <luabind/raw_policy.hpp>
#include <luabind/detail/pcall.hpp>

CScriptActionPlanner* script_action_planner(CScriptGameObject* obj); // script_game_object_use.cpp

namespace evaluator_answers
{
	using namespace answer_rules;

	int setting = 0;

	static xr_vector<program*> programs; // number - 1
	static context_table contexts;
	static u32 generation = 1; // tables of an older state of the scripts are gone with it

	// The same questions the scripts ask, asked when a rule comes to them
	class npc_facts
	{
	public:
		npc_facts(CScriptGameObject* object, CAI_Stalker* stalker) : m_object(object), m_stalker(stalker) {}

		value get(fact what)
		{
			switch (what)
			{
			case fact_alive: return value::of(!!m_stalker->g_Alive());
			case fact_enemy:
				return enemy() ? value::of(double(enemy()->ID())) : value::none();
			case fact_enemy_alive:
				return enemy() ? value::of(!!enemy()->g_Alive()) : value::none();
			case fact_enemy_seen:
				// Asked by a dead NPC the call writes to the log
				if (!m_stalker->g_Alive())
					return value::not_known();
				return enemy() ? value::of(m_object->CheckObjectVisibility(enemy()->lua_game_object())) : value::none();
			case fact_enemy_wounded:
			{
				// As far as the scripts ask it: of stalkers
				CAI_Stalker* other = enemy() ? smart_cast<CAI_Stalker*>(const_cast<CEntityAlive*>(enemy())) : nullptr;
				return value::of(other && other->wounded());
			}
			case fact_enemy_distance_sqr:
				return enemy() ? value::of(double(enemy()->Position().distance_to_sqr(m_stalker->Position()))) : value::none();
			case fact_danger: return value::of(m_stalker->memory().danger().selected() != nullptr);
			case fact_critically_wounded: return value::of(m_stalker->critically_wounded());
			case fact_smart_cover: return value::of(m_stalker->movement().in_smart_cover());
			case fact_turning: return value::of(m_object->is_body_turning());
			case fact_companion:
			{
				static const shared_str info = "npcx_is_companion";
				const CInventoryOwner* owner = m_stalker;
				return value::of(owner->HasInfo(info));
			}
			case fact_community: return value::of_text(m_object->CharacterCommunity());
			case fact_item: return id_of(item());
			case fact_item_class: return class_of(item());
			case fact_item_state: return item() ? value::of(double(item()->GetState())) : value::none();
			case fact_item_strapping: return strapping(item());
			case fact_weapon: return id_of(m_object->best_weapon());
			case fact_weapon_class: return class_of(m_object->best_weapon());
			case fact_weapon_strapping: return strapping(m_object->best_weapon());
			case fact_strapped: return value::of(m_object->weapon_strapped());
			case fact_unstrapped: return value::of(m_object->weapon_unstrapped());
			case fact_action:
			{
				CScriptActionPlanner* planner = script_action_planner(m_object); // motivation_action_manager()
				return planner && planner->initialized() ? value::of(double(planner->current_action_id())) : value::none();
			}
			case fact_time: return value::of(double(Device.dwTimeGlobal));
			default: return value::not_known();
			}
		}

		bool touches(lua_State* L, int table)
		{
			for (CObject* touched : m_stalker->feel_touch)
			{
				if (!touched)
					continue;
				const shared_str visual = touched->cNameVisual();
				lua_pushstring(L, visual.size() ? *visual : "");
				lua_rawget(L, table);
				const bool wanted = !!lua_toboolean(L, -1);
				lua_pop(L, 1);
				if (wanted)
					return true;
			}
			return false;
		}

	private:
		// As best_enemy(): nothing for one that has no script object
		const CEntityAlive* enemy()
		{
			if (!m_enemy_asked)
			{
				m_enemy_asked = true;
				m_enemy = m_stalker->memory().enemy().selected();
				if (m_enemy && !m_enemy->lua_game_object())
					m_enemy = nullptr;
			}
			return m_enemy;
		}

		CScriptGameObject* item() { return m_object->GetActiveItem(); }
		static value id_of(CScriptGameObject* o) { return o ? value::of(double(o->ID())) : value::none(); }
		static value class_of(CScriptGameObject* o) { return o ? value::of(double(o->clsid())) : value::none(); }
		value strapping(CScriptGameObject* o) { return o ? value::of(m_object->is_weapon_going_to_be_strapped(o)) : value::none(); }

		CScriptGameObject* m_object;
		CAI_Stalker* m_stalker;
		const CEntityAlive* m_enemy = nullptr;
		bool m_enemy_asked = false;
	};

	static bool alive(const link& rules)
	{
		return rules.program && rules.generation == generation && rules.program <= programs.size();
	}

	void link::cut()
	{
		if (program && generation == evaluator_answers::generation)
			if (lua_State* L = ai().script_engine().lua())
				contexts.remove(L, context);
		program = 0;
	}

	int answer(const link& rules, CScriptGameObject* object)
	{
		if (!alive(rules) || !object)
			return ask;
		CAI_Stalker* stalker = object->object().cast_stalker();
		lua_State* L = ai().script_engine().lua();
		if (!stalker || !L)
			return ask;
		// What waits to be written into the scripts' tables comes first, as in front of a call (docs/script-lanes.md)
		if (const auto before = ::luabind::detail::pcall_before)
			before(L);
		program& p = *programs[rules.program - 1];
		npc_facts facts(object, stalker);
		const answer_rules::answer result = runner<npc_facts>(L, p, facts).run(rules.context);
		++(result == answer_rules::ask ? p.asked : p.answered);
		return result;
	}

	void compare(const link& rules, int answered, bool script, CScriptGameObject* object)
	{
		if (!alive(rules) || (answered == ask) || ((answered == yes) == script))
			return;
		program& p = *programs[rules.program - 1];
		if (p.wrong++ < 5)
			Msg("! ai_evaluator_rules: [%s] of [%s]: rules %s, script %s", p.name.c_str(), object ? object->Name() : "?",
			    answered == yes ? "true" : "false", script ? "true" : "false");
	}

	void scripts_closing()
	{
		for (program*& p : programs)
			xr_delete(p);
		programs.clear();
		contexts.forget();
		++generation;
	}

	void report(u32 frames)
	{
		u32 answered = 0, asked = 0, wrong = 0;
		for (program* p : programs)
		{
			answered += p->answered;
			asked += p->asked;
			wrong += p->wrong;
		}
		if (frames && (answered || asked))
		{
			Msg("*   script evaluators with rules: %.1f answered, %.1f asked a frame; different (ai_evaluator_rules 2): %u",
			    float(answered) / frames, float(asked) / frames, wrong);
			for (program* p : programs)
				if (p->answered || p->asked)
					Msg("*     %-32s %8.1f answered %8.1f asked, different %u", p->name.c_str(), float(p->answered) / frames,
					    float(p->asked) / frames, p->wrong);
		}
		for (program* p : programs)
			p->answered = p->asked = p->wrong = 0;
	}

	// evaluator_answers(name, rules, class, globals, db): the number of the rules for evaluators of a script class with the
	// "evaluate" it has now; nil and a line in the log if a rule cannot be read
	static int make(lua_State* L)
	{
		lua_settop(L, 5);
		if (lua_type(L, 1) != LUA_TSTRING || !lua_istable(L, 2) || !::luabind::detail::is_class_rep(L, 3) || !lua_istable(L, 4) || !lua_istable(L, 5))
		{
			Msg("! evaluator_answers: wrong arguments for [%s]", lua_type(L, 1) == LUA_TSTRING ? lua_tostring(L, 1) : "?");
			return 0;
		}
		static_cast<::luabind::detail::class_rep*>(lua_touserdata(L, 3))->get_table(L); // 6
		lua_pushliteral(L, "evaluate");
		lua_rawget(L, 6); // 7
		if (!lua_isfunction(L, 7))
			return 0;
		push_constants(L, 4, 5, 6, 7, contexts); // 8
		program* p = xr_new<program>();
		p->name = lua_tostring(L, 1);
		bool good;
		{
			std::string error;
			good = compiler(L, *p).run(2, error);
			if (!good)
				Msg("! evaluator_answers: [%s] cannot read [%s]", p->name.c_str(), error.c_str());
		}
		if (!good)
		{
			xr_delete(p);
			return 0;
		}
		lua_settop(L, 8);
		p->constants = script_own_ref::add(L);
		programs.push_back(p);
		lua_pushinteger(L, programs.size());
		return 1;
	}

	// evaluator_answer_by(evaluator, number, k): from now on the rules are asked before this evaluator is called. k is the
	// table the rules call k, with the NPC's id in k.id. False: no evaluator of a script class, or its class is another one
	static bool attach(lua_State* L, CScriptPropertyEvaluator* evaluator, u32 number, const ::luabind::object& k)
	{
		CScriptPropertyEvaluatorWrapper* wrapper = dynamic_cast<CScriptPropertyEvaluatorWrapper*>(evaluator);
		::luabind::detail::object_rep* rep = ::luabind::detail::is_class_object(L, 1);
		if (!wrapper || !rep || !number || number > programs.size() || k.type() != LUA_TTABLE)
			return false;
		const int top = lua_gettop(L);
		rep->crep()->get_table(L);
		script_own_ref::push(L, programs[number - 1]->constants);
		lua_rawgeti(L, -1, slot_class);
		const bool same_class = !!lua_rawequal(L, -1, -3);
		lua_settop(L, top);
		if (!same_class)
			return false;
		link& rules = wrapper->m_answers;
		rules.cut();
		lua_pushvalue(L, 3);
		rules.context = contexts.add(L);
		lua_settop(L, top);
		rules.program = number;
		rules.generation = generation;
		return true;
	}
}

namespace planner_answers
{
	int setting = 0;

	static u32 known = 0, different = 0, lines = 0;

	void used(u32 property, bool same, bool value)
	{
		++known;
		if (same)
			return;
		++different;
		if (lines++ < 40)
			Msg("! ai_planner_answers: property %u: %s in the check, %s in the search after it", property,
			    value ? "false" : "true", value ? "true" : "false");
	}

	void report(u32 frames)
	{
		if (frames && known)
			Msg("*   answers a new plan knew from the check before it: %.1f a frame; different (ai_planner_answers 2): %u",
			    float(known) / frames, different);
		known = different = 0;
	}
}

#pragma optimize("s",on)
void evaluator_answers_register(lua_State* L)
{
	lua_register(L, "evaluator_answers", &evaluator_answers::make);
	::luabind::module(L)
	[
		::luabind::def("evaluator_answer_by", &evaluator_answers::attach, ::luabind::raw<1>())
	];
}
