#include "pch_script.h"
#include "script_game_object.h"
#include "script_game_object_impl.h"
#include "script_entity.h"
#include "ai_monster_space.h"
#include "property_evaluator.h"
#include "npc_evaluator_rules.h"
#include <luabind/adopt_policy.hpp>
#include <luabind/raw_policy.hpp>
#include "memory_manager.h"
#include "enemy_manager.h"
#include "danger_manager.h"
#include "entity_alive.h"
#include "InventoryOwner.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "enemy_answer_zones.h"
#include "ai_counters.h"
#include "custommonster.h"
#include "character_info.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "alife_registry_container.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "level.h"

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

void CScriptGameObject::skip_zero_hits(bool skip)
{
	if (CScriptEntity* entity = script_entity(this, "skip_zero_hits"))
		entity->m_script_skip_zero_hits = skip;
}

// While the object has a best_enemy() its sound callback is not called. Belongs to set_script_sound_filter: without a
// filter every sound is delivered
void CScriptGameObject::skip_fight_sounds(bool skip)
{
	if (CScriptEntity* entity = script_entity(this, "skip_fight_sounds"))
		entity->m_script_skip_fight_sounds = skip;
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

// npc_script_flags(npc): what most scheme evaluators ask first, in one number. The values at the time of the call.
static u32 npc_script_flags(lua_State* L, CScriptGameObject* npc)
{
	enum : u32
	{
		alive = 1,
		has_enemy = 2,
		has_danger = 4,
		critically_wounded = 8,
		in_smart_cover = 16,
		talking = 32,
		companion = 64,
	};

	// As npc:alive() with npc == nil
	if (!npc)
		return luaL_error(L, "npc_script_flags: npc is nil");

	u32 flags = 0;
	CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(&npc->object());
	if (!stalker)
	{
		// The calls themselves, with their messages and with what they say about a mutant
		if (SAFE_WRAP(&CScriptGameObject::Alive)(npc)) flags |= alive;
		if (npc->GetBestEnemy()) flags |= has_enemy;
		if (npc->GetBestDanger()) flags |= has_danger;
		if (SAFE_WRAP(&CScriptGameObject::critically_wounded)(npc)) flags |= critically_wounded;
		if (SAFE_WRAP(&CScriptGameObject::in_smart_cover)(npc)) flags |= in_smart_cover;
		if (npc->IsTalking()) flags |= talking;
		if (npc->HasInfo("npcx_is_companion")) flags |= companion;
		return flags;
	}

	static const shared_str companion_info = "npcx_is_companion";

	if (stalker->g_Alive()) flags |= alive;
	const CEntityAlive* enemy = stalker->memory().enemy().selected();
	if (enemy && enemy->lua_game_object()) flags |= has_enemy;
	if (stalker->memory().danger().selected()) flags |= has_danger;
	if (stalker->critically_wounded()) flags |= critically_wounded;
	if (stalker->movement().in_smart_cover()) flags |= in_smart_cover;
	CInventoryOwner* owner = stalker;
	if (owner->IsTalking()) flags |= talking;
	if (owner->HasInfo(companion_info)) flags |= companion;
	return flags;
}

// The ids of what best_enemy() and active_item() give, 65535 for nil
xr_object_id CScriptGameObject::best_enemy_id()
{
	const CScriptGameObject* enemy = GetBestEnemy();
	return enemy ? enemy->ID() : xr_object_id::invalid();
}

xr_object_id CScriptGameObject::active_item_id()
{
	const CScriptGameObject* item = GetActiveItem();
	return item ? item->ID() : xr_object_id::invalid();
}

// object:position():distance_to_sqr(other:position())
float npc_distance_to_sqr(CScriptGameObject* object, lua_State* L, CScriptGameObject* other)
{
	if (!object || !other)
	{
		luaL_error(L, "distance_to_sqr: object is nil");
		return 0.f;
	}
	return object->Position().distance_to_sqr(other->Position());
}

// object:position():distance_to(other:position()), the same bits
float npc_distance_to(CScriptGameObject* object, lua_State* L, CScriptGameObject* other)
{
	if (!object || !other)
	{
		luaL_error(L, "distance_to: object is nil");
		return 0.f;
	}
	return object->Position().distance_to(other->Position());
}

// enemy_answer_zones.h
namespace enemy_zones
{
	void frame(const ::luabind::functor<void>* function);
}

static CEnemyManager* enemy_manager_of(const CScriptGameObject* object, LPCSTR member)
{
	CCustomMonster* monster = smart_cast<CCustomMonster*>(&object->object());
	if (!monster)
	{
		ai().script_engine().script_log(ScriptStorage::eLuaMessageTypeError,
		                                "CCustomMonster : cannot access class member %s!", member);
		return nullptr;
	}
	return &monster->memory().enemy();
}

// npc:enemy_answer_note(table): the table whose field enemy_id this NPC's enemy callback writes. Anything else: none
static void enemy_answer_note(lua_State* L, CScriptGameObject* npc, const ::luabind::object& table)
{
	if (!npc)
		return;
	CEnemyManager* manager = enemy_manager_of(npc, "enemy_answer_note");
	if (!manager)
		return;
	if (table.is_valid() && (table.type() == LUA_TTABLE))
	{
		table.pushvalue();
		manager->answer_note(table.lua_state());
		lua_pop(table.lua_state(), 1);
	}
	else
		manager->answer_note(nullptr);
}

bool CScriptGameObject::enemy_answer_holds(CScriptGameObject* enemy, double true_upto, double false_beyond)
{
	CEnemyManager* manager = enemy ? enemy_manager_of(this, "enemy_answer_holds") : nullptr;
	if (!manager)
		return false;
	return manager->answer_holds(smart_cast<const CEntityAlive*>(&enemy->object()), true_upto, false_beyond);
}

// The rules between the two distances of the claim just made (ai_enemy_between, enemy_answer_zones.h)
bool CScriptGameObject::enemy_answer_between(CScriptGameObject* enemy, double memory, double height, double range, double least,
                                             int weather)
{
	CEnemyManager* manager = enemy ? enemy_manager_of(this, "enemy_answer_between") : nullptr;
	if (!manager)
		return false;
	return manager->answer_between(smart_cast<const CEntityAlive*>(&enemy->object()), memory, height, range, least, weather);
}

void CScriptGameObject::enemy_answers_changed()
{
	if (CEntityAlive* entity = smart_cast<CEntityAlive*>(&object()))
	{
		entity->m_enemy_answers = enemy_zones::next_serial();
		++enemy_zones::count.object_changes;
	}
}

static void enemy_answers_changed_all()
{
	enemy_zones::world().store(enemy_zones::next_serial(), std::memory_order_relaxed);
	++enemy_zones::count.world_changes;
}

static void enemy_answers_frame(const ::luabind::functor<void>& function)
{
	enemy_zones::frame(&function);
}

static void enemy_answers_frame_none()
{
	enemy_zones::frame(nullptr);
}

// In the script's look of a frame: what the hour and the rain leave of "range" for the pairs that named this slot.
// False: no such slot, or not a number
static bool enemy_answers_weather(int slot, double night, double rain)
{
	if ((slot < 0) || (slot >= enemy_zones::weather_slots) || !(night == night) || !(rain == rain))
		return false;
	enemy_zones::weather_now& weather = enemy_zones::weather[slot];
	weather.night = night;
	weather.rain = rain;
	weather.frame = Device.dwFrame;
	return true;
}

// enemy_zones::quiet
static void enemy_answers_quiet(bool quiet) { enemy_zones::quiet = quiet; }

static u32 enemy_answers_given() { return enemy_zones::given; }
static u32 enemy_answers_asked() { return enemy_zones::asked; }
// ai_counters 1: the scripts may count for the log why they claimed nothing
static bool enemy_answers_counting() { return ai_counters::enabled != 0; }

// enemy_answers_facts(ids, count, facts): what the server side and the registries say about many objects at once, five
// fields each, for ids[i] from facts[i * 5 - 4] on:
//   alife():object(id) is there; its group_id, false for none (65535) or no such field; alife():object(group_id) is there;
//   alife():has_info(id, "npcx_is_companion"); object:character_community() of the object online, false without one.
// Second result: whether the dead may be left out from now on (console variable ai_answers_leave_dead)
// Returns false, and writes nothing, without a simulator
int g_ai_answers_leave_dead = 1;
static int enemy_answers_facts(lua_State* L)
{
	luaL_checktype(L, 1, LUA_TTABLE);
	const int count = luaL_checkint(L, 2);
	luaL_checktype(L, 3, LUA_TTABLE);
	const CALifeSimulator* const alife = ai().get_alife();
	if (!alife || !g_pGameLevel)
	{
		lua_pushboolean(L, 0);
		return (1);
	}
	static shared_str companion_info = "npcx_is_companion";
	for (int i = 1; i <= count; ++i)
	{
		lua_rawgeti(L, 1, i);
		const ALife::_OBJECT_ID id = ALife::_OBJECT_ID::from_number(lua_tonumber(L, -1));
		lua_pop(L, 1);

		CSE_ALifeDynamicObject* const object = alife->objects().object(id, true);
		CSE_ALifeMonsterAbstract* const monster = smart_cast<CSE_ALifeMonsterAbstract*>(object);
		const bool grouped = monster && (monster->m_group_id.valid());
		const KNOWN_INFO_VECTOR* const known = alife->registry().get<CInfoPortionRegistry>().object(id, true);
		const bool companion = known &&
			(std::find_if(known->begin(), known->end(), CFindByIDPred(companion_info)) != known->end());
		const CInventoryOwner* const owner = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(id));

		const int first = i * 5 - 4;
		lua_pushboolean(L, !!object);
		lua_rawseti(L, 3, first);
		if (grouped)
			lua_pushnumber(L, lua_Number(monster->m_group_id.value()));
		else
			lua_pushboolean(L, 0);
		lua_rawseti(L, 3, first + 1);
		lua_pushboolean(L, grouped && alife->objects().object(monster->m_group_id, true));
		lua_rawseti(L, 3, first + 2);
		lua_pushboolean(L, companion);
		lua_rawseti(L, 3, first + 3);
		if (owner)
			lua_pushstring(L, *owner->CharacterInfo().Community().id());
		else
			lua_pushboolean(L, 0);
		lua_rawseti(L, 3, first + 4);
	}
	lua_pushboolean(L, 1);
	lua_pushboolean(L, g_ai_answers_leave_dead != 0);
	return (2);
}

static u32 level_frame()
{
	return Device.dwFrame;
}

#pragma optimize("s",on)
void script_help_register(lua_State* L)
{
	lua_register(L, "enemy_answers_facts", &enemy_answers_facts);
	module(L)
	[
		def("npc_script_flags", &npc_script_flags, raw<1>()),
		def("enemy_answer_note", &enemy_answer_note, raw<1>()),
		def("enemy_answers_changed", &enemy_answers_changed_all),
		def("enemy_answers_frame", &enemy_answers_frame),
		def("enemy_answers_frame", &enemy_answers_frame_none),
		def("enemy_answers_quiet", &enemy_answers_quiet),
		def("enemy_answers_weather", &enemy_answers_weather),
		def("enemy_answers_given", &enemy_answers_given),
		def("enemy_answers_asked", &enemy_answers_asked),
		def("enemy_answers_counting", &enemy_answers_counting),
		// Belongs to Lua until add_evaluator takes it over, as one made by a constructor
		def("property_evaluator_npc", (CScriptPropertyEvaluator* (*)(LPCSTR, double)) &property_evaluator_npc, adopt<0>()),
		def("property_evaluator_npc", (CScriptPropertyEvaluator* (*)(LPCSTR, double, bool)) &property_evaluator_npc, adopt<0>())
	];

	module(L, "level")
	[
		def("frame", &level_frame)
	];
}
