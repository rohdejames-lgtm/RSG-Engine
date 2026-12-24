#include "pch_script.h"
#include "script_game_object.h"
#include "script_game_object_impl.h"
#include "script_entity.h"
#include "ai_monster_space.h"
#include "property_evaluator.h"
#include "npc_evaluator_rules.h"
#include <luabind/adopt_policy.hpp>

using namespace luabind;

// Answers for scripts that run per NPC and update; all optional, no script of the game needs them.
// docs/script-help.md, tests/script_help.

static CScriptEntity* script_entity(const CScriptGameObject* object, LPCSTR member)
{
	CScriptEntity* entity = smart_cast<CScriptEntity*>(&object->object());
	if (!entity)
		ai().script_engine().script_log(ScriptStorage::eLuaMessageTypeError,
		                                "CScriptEntity : cannot access class member %s!", member);
	return entity;
}

void CScriptGameObject::set_script_sound_filter(u32 kinds, double max_distance)
{
	if (CScriptEntity* entity = script_entity(this, "set_script_sound_filter"))
		entity->m_script_sound_filter.set(kinds, max_distance);
}

void CScriptGameObject::clear_script_sound_filter()
{
	if (CScriptEntity* entity = script_entity(this, "set_script_sound_filter"))
		entity->m_script_sound_filter.clear();
}

static npc_evaluator::state_goal::part goal_part(const ::luabind::object& wanted)
{
	npc_evaluator::state_goal::part part;
	if (wanted.type() == LUA_TNUMBER)
	{
		lua_State* L = wanted.lua_state();
		wanted.pushvalue();
		part.demanded = true;
		part.value = lua_tonumber(L, -1);
		lua_pop(L, 1);
	}
	return part;
}

// For the evaluators below. A number, or nil for "no demand"
void CScriptGameObject::set_state_goal(const ::luabind::object& movement, const ::luabind::object& mental,
                                       const ::luabind::object& body)
{
	CScriptEntity* entity = script_entity(this, "set_state_goal");
	if (!entity)
		return;
	npc_evaluator::state_goal& goal = entity->m_script_state_goal;
	goal.movement = goal_part(movement);
	goal.mental = goal_part(mental);
	goal.body = goal_part(body);
	goal.known = true;
}

// property_evaluator_npc(kind, value [, negate]): an evaluator for planner:add_evaluator that answers without Lua.
// nil for an unknown kind.
namespace
{
	// The calls a script evaluator makes, with their messages for objects that are no stalkers
	struct npc_values
	{
		CScriptGameObject* object;
		const npc_evaluator::state_goal* wanted;

		double movement() const { return double(int(SAFE_WRAP(&CScriptGameObject::target_movement_type)(object))); }
		double mental() const { return double(int(SAFE_WRAP(&CScriptGameObject::target_mental_state)(object))); }
		double body() const { return double(int(SAFE_WRAP(&CScriptGameObject::target_body_state)(object))); }
		bool turning() const { return SAFE_WRAP(&CScriptGameObject::is_body_turning)(object); }
		const npc_evaluator::state_goal& goal() const { return *wanted; }
	};

	class CScriptPropertyEvaluatorNpc : public CScriptPropertyEvaluator
	{
	public:
		CScriptPropertyEvaluatorNpc(npc_evaluator::kind kind, double value, bool negate) :
			CScriptPropertyEvaluator(nullptr, npc_evaluator::names()[kind]),
			m_kind(kind),
			m_value(value),
			m_negate(negate)
		{
		}

		virtual _value_type evaluate()
		{
			// A script evaluator raises an error here, which ends the game. False, negated or not
			if (!m_object)
			{
				ai().script_engine().script_log(ScriptStorage::eLuaMessageTypeError,
				                                "SCRIPT RUNTIME ERROR : evaluator [%s] has no object!", m_evaluator_name);
				return false;
			}
			const npc_evaluator::state_goal* goal = nullptr;
			if (npc_evaluator::needs_goal(m_kind))
			{
				CScriptEntity* entity = script_entity(m_object, "property_evaluator_npc");
				if (!entity || !entity->m_script_state_goal.known)
				{
					ai().script_engine().script_log(ScriptStorage::eLuaMessageTypeError,
					                                "SCRIPT RUNTIME ERROR : evaluator [%s] without set_state_goal!", m_evaluator_name);
					return false;
				}
				goal = &entity->m_script_state_goal;
			}
			return npc_evaluator::holds(m_kind, m_value, npc_values{m_object, goal}) != m_negate;
		}

	private:
		npc_evaluator::kind m_kind;
		double m_value;
		bool m_negate;
	};
}

static CScriptPropertyEvaluator* property_evaluator_npc(LPCSTR name, double value, bool negate)
{
	const npc_evaluator::kind kind = npc_evaluator::find(name);
	if (kind == npc_evaluator::unknown)
		return nullptr;
	return xr_new<CScriptPropertyEvaluatorNpc>(kind, value, negate);
}

static CScriptPropertyEvaluator* property_evaluator_npc(LPCSTR name, double value)
{
	return property_evaluator_npc(name, value, false);
}

#pragma optimize("s",on)
void script_help_register(lua_State* L)
{
	module(L)
	[
		// Belongs to Lua until add_evaluator takes it over, as one made by a constructor
		def("property_evaluator_npc", (CScriptPropertyEvaluator* (*)(LPCSTR, double)) &property_evaluator_npc, adopt<0>()),
		def("property_evaluator_npc", (CScriptPropertyEvaluator* (*)(LPCSTR, double, bool)) &property_evaluator_npc, adopt<0>())
	];
}
