////////////////////////////////////////////////////////////////////////////
//	Module 		: enemy_manager.cpp
//	Created 	: 30.12.2003
//  Modified 	: 30.12.2003
//	Author		: Dmitriy Iassenev
//	Description : Enemy manager
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "enemy_manager.h"
#include "memory_manager.h"
#include "visual_memory_manager.h"
#include "hit_memory_manager.h"
#include "ef_storage.h"
#include "ef_pattern.h"
#include "autosave_manager.h"
#include "ai_object_location.h"
#include "level_graph.h"
#include "level.h"
#include "script_game_object.h"
#include "ai_space.h"
#include "profiler.h"
#include "actor.h"
#include "actor_memory.h"
#include "ai/stalker/ai_stalker.h"
#include "movement_manager.h"
#include "agent_manager.h"
#include "agent_enemy_manager.h"
#include "ai_counters.h"
#include "ai_compare.h"
#include "npc_snapshot.h"
#include "script_workers.h"
#include "script_own_ref.h"
#include "heard_answer.h"
#include "sound_memory_manager.h"
#include "hearing_scripts.h"
#include "../xrEngine/feel_sound.h"

u32 ENEMY_INERTIA_TIME_TO_SOMEBODY = 3000;
u32 ENEMY_INERTIA_TIME_TO_ACTOR = 0;
u32 ENEMY_INERTIA_TIME_FROM_ACTOR = 6000;

#ifdef _DEBUG
bool g_enemy_manager_second_update	 = false;
#endif // _DEBUG

#define USE_EVALUATOR

CEnemyManager::CEnemyManager(CCustomMonster* object)
{
	VERIFY(object);
	m_object = object;
	m_ignore_monster_threshold = 1.f;
	m_max_ignore_distance = 0.f;
	m_ready_to_save = true;
	m_last_enemy_time = 0;
	m_last_enemy_change = 0;
	m_stalker = smart_cast<CAI_Stalker*>(object);
	m_enable_enemy_change = true;
	m_worker_route = false;
	m_heard = false;
	m_heard_facts = 0;
	m_answer_note = -1;
	m_answer_generation = 0;
	m_asking = 0;
	m_asking_claimed = false;
	m_between_expected = enemy_zones::ask;
	m_note_turn = 0;
	m_note_set = false;
	m_note_id = xr_object_id();
	m_smart_cover_enemy = 0;
	m_visible_enemy_bias_actor = -1.f;
	m_visible_enemy_bias_npc = -1.f;
    m_last_enemy = nullptr;
    m_hit_redirect_max = -1.f;
    m_hit_redirect_falloff = 60.f;
}

CEnemyManager::~CEnemyManager()
{
	answers_reset();
}

// ---------------------------------------------------------------------------------------------------------------------
// enemy_answer_zones.h
// ---------------------------------------------------------------------------------------------------------------------
namespace enemy_zones
{
	void frame(const ::luabind::functor<void>* function);
	::luabind::functor<void>* frame_function = 0; // the script's look at what changed
	u32 frame_looked = u32(-1);
	uint32_t given = 0; // answers taken from a zone
	uint32_t asked = 0; // answers of the callback
	counts count = {};
	uint32_t scripts_generation = 1; // tables of an older state of the scripts are gone with it
	bool quiet = false;
	weather_now weather[weather_slots] = {};
	int between_setting = 1;

	void scripts_closing()
	{
		xr_delete(frame_function);
		++scripts_generation;
		quiet = false;
	}

	void frame(const ::luabind::functor<void>* function)
	{
		xr_delete(frame_function);
		if (function)
			frame_function = xr_new<::luabind::functor<void>>(*function);
		quiet = false;
		frame_looked = u32(-1);
	}

	// Once per frame, before the first answer from a zone
	static void look()
	{
		if (frame_looked == Device.dwFrame)
			return;
		frame_looked = Device.dwFrame;
		++count.looks;
		if (frame_function)
			(*frame_function)();
		// ai_enemy_between 2: what the comparison found, every 600 frames with a look
		static u32 compare_looks = 0;
		static uint32_t compared_before = 0, different_before = 0;
		if ((between_setting == 2) && !(++compare_looks % 600))
		{
			Msg("* ai_enemy_between 2: %u answers between the zones compared with the script's, %u of them different",
			    count.between_compared - compared_before, count.between_different - different_before);
			compared_before = count.between_compared;
			different_before = count.between_different;
		}
	}

	void before_judging()
	{
		if (frame_function)
			look();
	}

	void report(uint32_t frames)
	{
		static counts before = {};
		count.given = given;
		count.asked = asked;
		const counts now = count, old = before;
		before = now;
		if (!frames)
			return;
#define XR_SINCE(name) (now.name - old.name)
		Msg("*   enemy zones: answered %u, script asked %u (no table %u, no claim %u, changed: all %u npc %u enemy %u, between %u)"
			" | claims %u, refused %u, npcs cleared %u | changes: all %u, objects %u | looks %u in %u frames"
			" | between: rules told %u, answered %u, compared %u, different %u",
			XR_SINCE(given), XR_SINCE(asked), XR_SINCE(no_table), XR_SINCE(no_claim), XR_SINCE(old_world), XR_SINCE(old_self),
			XR_SINCE(old_other), XR_SINCE(between), XR_SINCE(claims), XR_SINCE(claims_refused), XR_SINCE(cleared),
			XR_SINCE(world_changes), XR_SINCE(object_changes), XR_SINCE(looks), frames, XR_SINCE(between_claims),
			XR_SINCE(between_given), XR_SINCE(between_compared), XR_SINCE(between_different));
#undef XR_SINCE
	}
}

void CEnemyManager::answers_reset()
{
	if (!m_answer_zones.empty())
		++enemy_zones::count.cleared;
	m_answer_zones.clear();
	if (m_answer_note < 0)
		return;
	if ((m_answer_generation == enemy_zones::scripts_generation) && ai().script_engine().lua())
		script_own_ref::remove(ai().script_engine().lua(), m_answer_note);
	m_answer_note = -1;
}

// The table is on top of "state", which may be a coroutine of the scripts; it stays there
void CEnemyManager::answer_note(lua_State* state)
{
	answers_reset();
	lua_State* const L = ai().script_engine().lua();
	if (!state || !L || !lua_istable(state, -1))
		return;
	lua_pushvalue(state, -1);
	if (state != L)
		lua_xmove(state, L, 1);
	m_answer_note = script_own_ref::add(L);
	m_answer_generation = enemy_zones::scripts_generation;
}

// From the script, while its callback answers about "enemy". A claim made at any other time says nothing about
// what the callback would answer, and is not taken
bool CEnemyManager::answer_holds(const CEntityAlive* enemy, double true_upto, double false_beyond)
{
	if (!enemy || (m_asking != enemy) || (m_answer_note < 0) || !enemy_zones::valid(true_upto, false_beyond))
	{
		++enemy_zones::count.claims_refused;
		return (false);
	}
	++enemy_zones::count.claims;

	enemy_zones::claim& claim = m_answer_zones[enemy->ID()];
	claim.world = enemy_zones::world().load(std::memory_order_relaxed);
	claim.self = m_object->m_enemy_answers;
	claim.other = enemy->m_enemy_answers;
	claim.true_upto = true_upto;
	claim.false_beyond = false_beyond;
	claim.between = false; // told anew with every claim, or not at all
	m_asking_claimed = true;
	return (true);
}

// From the script, right after answer_holds was taken for this enemy in the same answer of the callback
bool CEnemyManager::answer_between(const CEntityAlive* enemy, double memory, double height, double range, double least, int weather)
{
	if (!enemy || (m_asking != enemy) || !m_asking_claimed || !enemy_zones::between_valid(memory, height, range, least, weather))
		return (false);
	const auto zone = m_answer_zones.find(enemy->ID());
	if (zone == m_answer_zones.end())
		return (false);
	enemy_zones::claim& claim = zone->second;
	claim.memory = memory;
	claim.height = height;
	claim.range = range;
	claim.least = least;
	claim.weather = u8(weather);
	claim.between = true;
	++enemy_zones::count.between_claims;
	return (true);
}

// The claim holds and the distance lies between its zones. The factors of the weather are those the script gave in
// its look of this frame, which the caller has made sure of; without them, or on a thread that may not ask who sees
// whom when a rule needs that, the script is asked
int CEnemyManager::between_answer(const enemy_zones::claim& claim, const CEntityAlive* entity_alive, bool may_see) const
{
	if (!claim.between)
		return (enemy_zones::ask);
	const enemy_zones::weather_now& weather = enemy_zones::weather[claim.weather % enemy_zones::weather_slots];
	if (weather.frame != Device.dwFrame)
		return (enemy_zones::ask);
	const CCustomMonster* const self = m_object;
	// npc:see(enemy) and enemy:see(npc) of the script, through the same function
	const auto sees = [self, entity_alive, may_see](bool self_looks) -> int
	{
		if (!may_see)
			return (enemy_zones::sees_unknown);
		CScriptGameObject* const who = self_looks ? self->lua_game_object() : entity_alive->lua_game_object();
		CScriptGameObject* const whom = self_looks ? entity_alive->lua_game_object() : self->lua_game_object();
		if (!who || !whom)
			return (enemy_zones::sees_unknown);
		return (who->CheckObjectVisibility(whom) ? enemy_zones::sees_yes : enemy_zones::sees_no);
	};
	return (enemy_zones::decide_between(claim, weather.night, weather.rain,
	                                    entity_alive->Position().distance_to(m_object->Position()), m_object->Position().y,
	                                    entity_alive->Position().y, sees));
}

// table.enemy_id = id or nil, as the script's assignment does it for a table without a metatable. False: the table
// is not such a one, the callback has to do it
bool CEnemyManager::write_note(bool set, xr_object_id id) const
{
	m_note_turn = 0;
	lua_State* const L = ai().script_engine().lua();
	if (!L || !lua_checkstack(L, 4))
		return (false);
	script_own_ref::push(L, m_answer_note);
	if (!lua_istable(L, -1))
	{
		lua_pop(L, 1);
		return (false);
	}
	if (lua_getmetatable(L, -1))
	{
		lua_pop(L, 2);
		return (false);
	}
	lua_pushlstring(L, "enemy_id", 8);
	if (set)
		lua_pushnumber(L, lua_Number(id));
	else
		lua_pushnil(L);
	lua_rawset(L, -3);
	lua_pop(L, 1);
	return (true);
}

// The callback's answer about "object" where the script said what it will be; enemy_zones::ask otherwise
int CEnemyManager::zone_answer(const CEntityAlive* entity_alive) const
{
	if ((m_answer_note < 0) || (m_answer_generation != enemy_zones::scripts_generation))
	{
		++enemy_zones::count.no_table;
		return (enemy_zones::ask);
	}
	if (m_answer_zones.find(entity_alive->ID()) == m_answer_zones.end())
	{
		++enemy_zones::count.no_claim;
		return (enemy_zones::ask);
	}

	// The zones are about two that are alive, as the script's first lines are
	if (!m_object->g_Alive() || !entity_alive->g_Alive())
		return (enemy_zones::ask);

	// The script may raise numbers, or take the callback away, which empties the zones
	enemy_zones::look();
	const auto zone = m_answer_zones.find(entity_alive->ID());
	if ((m_answer_note < 0) || (zone == m_answer_zones.end()))
		return (enemy_zones::ask);

	// pos2:distance_to(pos1) of the script: the enemy's position first
	bool from_between = false; // answered by a rule between the zones: counted where the answer is given
	int answer = enemy_zones::decide(zone->second, enemy_zones::world().load(std::memory_order_relaxed),
	                                 m_object->m_enemy_answers, entity_alive->m_enemy_answers,
	                                 entity_alive->Position().distance_to(m_object->Position()));
	if (answer == enemy_zones::ask)
	{
		if (zone->second.world != enemy_zones::world().load(std::memory_order_relaxed))
			++enemy_zones::count.old_world;
		else if (zone->second.self != m_object->m_enemy_answers)
			++enemy_zones::count.old_self;
		else if (zone->second.other != entity_alive->m_enemy_answers)
			++enemy_zones::count.old_other;
		else
		{
			// ai_enemy_between: the claim holds, the distance lies between its zones
			const int between = enemy_zones::between_setting ? between_answer(zone->second, entity_alive, true) : int(enemy_zones::ask);
			if (enemy_zones::between_setting == 2)
				m_between_expected = between; // the script answers, ask_script compares
			else
				answer = between;
			if (answer == enemy_zones::ask)
				++enemy_zones::count.between;
			else
				from_between = true;
		}
		if (answer == enemy_zones::ask)
			return (answer);
	}

	// What the callback writes: the enemy's id with "true" when npc:relation(enemy) is at least "enemy", nil with
	// "false"
	if (answer == enemy_zones::yes)
	{
		const ALife::ERelationType relation = m_object->tfGetRelationType(entity_alive);
		if ((relation == ALife::eRelationTypeEnemy) || (relation == ALife::eRelationTypeWorstEnemy))
		{
			if (!write_note(true, entity_alive->ID()))
				return (enemy_zones::ask);
		}
		else if (relation != ALife::eRelationTypeFriend && relation != ALife::eRelationTypeNeutral)
			return (enemy_zones::ask);
	}
	else if (!write_note(false, 0))
		return (enemy_zones::ask);

	++enemy_zones::given;
	if (from_between)
		++enemy_zones::count.between_given;
	return (answer);
}

// zone_answer without the write, on any thread. The look of this frame has been taken before (before_judging)
int CEnemyManager::zone_judged(const CEntityAlive* entity_alive, ALife::ERelationType relation, heard_enemy& answer) const
{
	if ((m_answer_note < 0) || (m_answer_generation != enemy_zones::scripts_generation))
		return (enemy_zones::ask);
	const auto zone = m_answer_zones.find(entity_alive->ID());
	if ((zone == m_answer_zones.end()) || !m_object->g_Alive() || !entity_alive->g_Alive())
		return (enemy_zones::ask);
	if (enemy_zones::frame_looked != Device.dwFrame)
		return (enemy_zones::ask);

	int result = enemy_zones::decide(zone->second, enemy_zones::world().load(std::memory_order_relaxed),
	                                 m_object->m_enemy_answers, entity_alive->m_enemy_answers,
	                                 entity_alive->Position().distance_to(m_object->Position()));
	// ai_enemy_between 1: between the zones, as far as no rule needs to know who sees whom (the game thread asks that).
	// 2: the script answers there, on the game thread, where the comparison is
	if ((result == enemy_zones::ask) && (enemy_zones::between_setting == 1) &&
	    (zone->second.world == enemy_zones::world().load(std::memory_order_relaxed)) &&
	    (zone->second.self == m_object->m_enemy_answers) && (zone->second.other == entity_alive->m_enemy_answers))
	{
		result = between_answer(zone->second, entity_alive, false);
		answer.between = result != enemy_zones::ask; // counted by take_judged, on the game thread
	}
	if (result == enemy_zones::ask)
		return (result);
	if (result == enemy_zones::yes)
	{
		if ((relation == ALife::eRelationTypeEnemy) || (relation == ALife::eRelationTypeWorstEnemy))
			answer.note = answer.note_id = true;
		else if (relation != ALife::eRelationTypeFriend && relation != ALife::eRelationTypeNeutral)
			return (enemy_zones::ask);
	}
	else
	{
		answer.note = true;
		answer.note_id = false;
	}
	answer.given = true;
	return (result);
}

void CEnemyManager::set_visible_enemy_bias(float actor_bias, float npc_bias)
{
	m_visible_enemy_bias_actor = actor_bias;
	m_visible_enemy_bias_npc = npc_bias;
}

void CEnemyManager::set_hit_redirect(float max, float falloff)
{
	m_hit_redirect_max = max;
	m_hit_redirect_falloff = (falloff > 0.f) ? falloff : 60.f;
}

bool CEnemyManager::is_useful(const CEntityAlive* entity_alive) const
{
	return (m_object->useful(this, entity_alive));
}

// How old the script's answer may be for a noise, 0 - as old as for everything else. The question is still asked as
// often as before by sight, by the choice of the enemy and by the squad, and what they get counts here as well.
// Never for the actor. Death and relation are tested before, and a hit forgets the answer
int g_heard_enemy_answer_ms = 0;

bool CEnemyManager::is_useful_heard(const CEntityAlive* entity_alive, const Feel::sound_facts* facts) const
{
	m_heard = (g_heard_enemy_answer_ms > 0) && !smart_cast<const CActor*>(entity_alive);
	m_heard_facts = facts;
	const bool result = is_useful(entity_alive);
	m_heard = false;
	m_heard_facts = 0;
	return (result);
}

// The relation test in front of the script. ai_snapshot_relation 1: the answer
// stored in this frame's snapshot, as long as no relation changed since it was
// built; the live test otherwise. ai_compare 1: the live test decides and the
// stored answer is only compared with it.
bool CEnemyManager::relation_enemy(const CEntityAlive* entity_alive) const
{
	if (!npc_snapshot::use_relation && !ai_compare::enabled)
		return (m_object->is_relation_enemy(entity_alive));

	const std::shared_ptr<const npc_frame> frame = npc_snapshot::current();
	const int stored = npc_frame_space::stored_relation_enemy(
		frame.get(), npc_frame_space::relation_changes().load(std::memory_order_relaxed),
		m_object->ID(), m_object->spawn_time(), entity_alive->ID(), entity_alive->spawn_time());

	if (!ai_compare::enabled)
		return ((stored >= 0) ? (stored == 1) : m_object->is_relation_enemy(entity_alive));

	const bool live = m_object->is_relation_enemy(entity_alive);
	// Without a snapshot there is nothing to compare, and nothing to count either
	if (frame)
		ai_compare::add(ai_compare::kind_relation, nullptr, m_object, entity_alive, live ? 1.f : 0.f,
		                (stored == 1) ? 1.f : 0.f, stored >= 0, (stored < 0) || ((stored == 1) == live),
		                Device.dwTimeGlobal - frame->head.time_ms,
		                m_object->Position().distance_to(entity_alive->Position()), stored, 0);
	return (live);
}

// The script's answer to "is this my enemy"; true when no script asked to be called
bool CEnemyManager::ask_script(const CEntityAlive* entity_alive) const
{
	if (!m_useful_callback)
		return (true);

	// What the script said its answer will be (enemy_answer_zones.h)
	int between_expected = enemy_zones::ask; // ai_enemy_between 2
	if (!ai_compare::enabled)
	{
		m_between_expected = enemy_zones::ask;
		const int zone = zone_answer(entity_alive);
		if (zone != enemy_zones::ask)
			return (zone == enemy_zones::yes);
		between_expected = m_between_expected;
		m_between_expected = enemy_zones::ask;
	}

	// lua_workers: a finished worker answer in place of the callback, for NPCs whose script asked for
	// that. In compare mode the callback decides as always.
	bool result;
	if (m_worker_route && !ai_compare::enabled && script_workers::enemy_answer(m_object, entity_alive, result))
		return (result);

	{
		ai_counters::scope counter(ai_counters::enemy_script);
		// A claim counts for the answer it was made with: one the callback does not repeat is over
		const CEntityAlive* const asking_before = m_asking;
		const bool claimed_before = m_asking_claimed;
		m_asking = entity_alive;
		m_asking_claimed = false;
		const xr_object_id id = entity_alive->ID();
		result = m_useful_callback(m_object->lua_game_object(), entity_alive->lua_game_object());
		if (!m_asking_claimed)
			m_answer_zones.erase(id);
		m_note_turn = 0; // the table is not as take_judged left it
		if (!m_asking_claimed && !(enemy_zones::quiet && (m_answer_note >= 0) && (m_answer_generation == enemy_zones::scripts_generation)))
			++hearing_scripts::ran();
		m_asking = asking_before;
		m_asking_claimed = claimed_before;
		++enemy_zones::asked;
		if (between_expected != enemy_zones::ask)
		{
			++enemy_zones::count.between_compared;
			if ((between_expected == enemy_zones::yes) != result)
			{
				if (!(enemy_zones::count.between_different++ % 100))
					Msg("! ai_enemy_between 2: the engine says %d, the script %d: npc %u, enemy %u, distance %f",
					    between_expected, int(result), u32(m_object->ID()), u32(id),
					    entity_alive->Position().distance_to(m_object->Position()));
			}
		}
	}
	if (ai_compare::enabled)
		script_workers::compare_enemy(m_object, entity_alive, result);
	return (result);
}

int enemy_manager_useful_cache_time = 200;
// Lifetime of a "yes, an enemy" answer about anyone but the actor, 0 - same as the others.
// Death and relation changes are checked before the cache, so they are never late
int enemy_manager_useful_cache_enemy_time = 0;
u32 CEnemyManager::useful_until(const CEntityAlive* entity_alive, bool result) const
{
	// Add id based jitter so that next updates will be spread between frames for different entities
	int jitter = (entity_alive->ID() % 97 + 1) * (entity_alive->ID() & 1 ? -1 : 1);
	int cache_time = enemy_manager_useful_cache_time;
	if (result && enemy_manager_useful_cache_enemy_time > cache_time && !smart_cast<const CActor*>(entity_alive))
	{
		cache_time = enemy_manager_useful_cache_enemy_time;
		// Spread by the pair, otherwise everyone who fights the same enemy asks in the same frame
		const u32 pair = (u32(m_object->ID()) * 2654435761u) ^ (u32(entity_alive->ID()) * 2246822519u);
		jitter = int((pair >> 16) % u32(cache_time / 2 + 1)) - cache_time / 4;
	}
	return (Device.dwTimeGlobal + _max(0, cache_time + jitter));
}

bool CEnemyManager::useful(const CEntityAlive* entity_alive) const
{
	PROF_EVENT("CEnemyManager::useful", PROF_CAT(AI));
	const bool heard = m_heard;
	const Feel::sound_facts* const heard_facts = m_heard_facts;
	m_heard = false; // the script may ask about others
	m_heard_facts = 0;
	if (!entity_alive->g_Alive())
		return (false);

	if ((entity_alive->SpatialComponent->spatial.type & STYPE_VISIBLEFORAI) != STYPE_VISIBLEFORAI)
		return (false);

	if (m_object->ID() == entity_alive->ID())
		return (false);

	{
		ai_counters::scope counter(ai_counters::relation);
		if (heard_facts && !npc_snapshot::use_relation && !ai_compare::enabled)
		{
			// is_relation_enemy with the relation the sound came with, while that still holds
			const ALife::ERelationType relation = m_object->memory().sound().heard_relation(*heard_facts, entity_alive);
			if ((relation != ALife::eRelationTypeEnemy) && (relation != ALife::eRelationTypeWorstEnemy))
				return (false);
		}
		else if (!relation_enemy(entity_alive))
			return (false);
	}

	if (!ai().get_level_graph() || !ai().level_graph().valid_vertex_id(entity_alive->ai_location().level_vertex_id()))
		return (false);

	if (
		m_object->human_being() &&
		!entity_alive->human_being() &&
		!expedient(entity_alive) &&
		(evaluate(entity_alive) >= m_ignore_monster_threshold) &&
		(m_object->Position().distance_to(entity_alive->Position()) >= m_max_ignore_distance)
	)
		return (false);

    // Disable caching if time is negative for testing
    if (enemy_manager_useful_cache_time < 0)
        return ask_script(entity_alive);

    // demonized: Cache useful checks to avoid expensive Lua calls
    u32 current_time = Device.dwTimeGlobal;
    const auto cached = m_useful_cache.find(entity_alive->ID());
    if (cached != m_useful_cache.end() && current_time < cached->second.check_time)
        return cached->second.result;
    if (heard && cached != m_useful_cache.end() &&
        heard_answer_usable(current_time, cached->second.asked, g_heard_enemy_answer_ms, m_object->ID(), entity_alive->ID()))
        return cached->second.result;

    bool result = ask_script(entity_alive);

    // Looked up again: the script may have changed the cache
    auto& cache = m_useful_cache[entity_alive->ID()];
    cache.result = result;
    cache.asked = current_time;
    cache.check_time = useful_until(entity_alive, result);

	return result;
}

// The steps of useful() in their order, for is_useful_heard. What useful() writes is said in "answer"
int CEnemyManager::useful_judged(const CEntityAlive* entity_alive, ALife::ERelationType relation, heard_enemy& answer) const
{
	if (npc_snapshot::use_relation || ai_compare::enabled)
		return (enemy_zones::ask);

	if (!entity_alive->g_Alive())
		return (enemy_zones::no);

	if ((entity_alive->SpatialComponent->spatial.type & STYPE_VISIBLEFORAI) != STYPE_VISIBLEFORAI)
		return (enemy_zones::no);

	if (m_object->ID() == entity_alive->ID())
		return (enemy_zones::no);

	if ((relation != ALife::eRelationTypeEnemy) && (relation != ALife::eRelationTypeWorstEnemy))
		return (enemy_zones::no);

	if (!ai().get_level_graph() || !ai().level_graph().valid_vertex_id(entity_alive->ai_location().level_vertex_id()))
		return (enemy_zones::no);

	// expedient() and evaluate() work with one storage for everybody
	if (m_object->human_being() && !entity_alive->human_being())
		return (enemy_zones::ask);

	const u32 current_time = Device.dwTimeGlobal;
	const bool remembers = enemy_manager_useful_cache_time >= 0;
	if (remembers)
	{
		bool cached = answer.known;
		if (!cached)
		{
			const auto found = m_useful_cache.find(entity_alive->ID());
			cached = found != m_useful_cache.end();
			if (cached)
				answer.cache = found->second;
		}
		if (cached && current_time < answer.cache.check_time)
			return (answer.cache.result ? enemy_zones::yes : enemy_zones::no);
		if (cached && (g_heard_enemy_answer_ms > 0) && !smart_cast<const CActor*>(entity_alive) &&
			heard_answer_usable(current_time, answer.cache.asked, g_heard_enemy_answer_ms, m_object->ID(), entity_alive->ID()))
			return (answer.cache.result ? enemy_zones::yes : enemy_zones::no);
	}

	const int result = m_useful_callback ? zone_judged(entity_alive, relation, answer) : int(enemy_zones::yes);
	if ((result == enemy_zones::ask) || !remembers)
		return (result);

	answer.store = true;
	answer.cache.result = result == enemy_zones::yes;
	answer.cache.asked = current_time;
	answer.cache.check_time = useful_until(entity_alive, answer.cache.result);
	return (result);
}

// "turn": as long as it is the same no script has run, so the table still holds what was written last
bool CEnemyManager::take_judged(xr_object_id id, const heard_enemy& answer, u32 turn) const
{
	if (answer.note && ((m_note_turn != turn) || (m_note_set != answer.note_id) || (answer.note_id && (m_note_id != id))))
	{
		if (!write_note(answer.note_id, id))
			return (false);
		m_note_turn = turn;
		m_note_set = answer.note_id;
		m_note_id = id;
	}
	if (answer.given)
	{
		++enemy_zones::given;
		if (answer.between)
			++enemy_zones::count.between_given;
	}
	if (answer.store)
		m_useful_cache[id] = answer.cache;
	return (true);
}

float CEnemyManager::do_evaluate(const CEntityAlive* object) const
{
	return (m_object->evaluate(this, object));
}

float CEnemyManager::evaluate(const CEntityAlive* object) const
{
	//	Msg						("[%6d] enemy manager %s evaluates %s",Device.dwTimeGlobal,*m_object->cName(),*object->cName());

	const CActor* actor = const_cast<CEntityAlive*>(object)->cast_actor();
	if (actor)
		m_ready_to_save = false;

	const CAI_Stalker* stalker = const_cast<CEntityAlive*>(object)->cast_stalker();
	bool wounded = stalker ? stalker->wounded(&m_object->movement().restrictions()) : false;
	if (wounded)
	{
		if (m_stalker && m_stalker->agent_manager().enemy().assigned_wounded(object, m_stalker))
			return (0.f);

		float distance = m_object->Position().distance_to_sqr(object->Position());
		return (distance);
	}

	float d2 = m_object->Position().distance_to_sqr(object->Position());

	float penalty = 10000.f;

	// if we are hit
	if (object->ID() == m_object->memory().hit().last_hit_object_id())
	{
		if (m_hit_redirect_max >= 0.f)
		{
			// per-NPC bonus, decays to 0 by m_hit_redirect_falloff distance
			float falloff2 = m_hit_redirect_falloff * m_hit_redirect_falloff;
			if (d2 < falloff2)
				penalty -= m_hit_redirect_max * (1.f - d2 / falloff2);
		}
		// In CQB (< 30m), the distance score variance is only 0 to 9 points.
		// A tiny -5 penalty ensures they turn to a flanker at 15m, 
		// but WON'T ignore a guy actively fighting them at 5m just because they got shot!
		else if (m_object->Position().distance_to(object->Position()) < 30.f)
			penalty -= 5.f;
			
		// For medium/long range, give a standard 100m aggro advantage
		// so they still react to snipers if they aren't busy with a close target.
		else
			penalty -= 100.f;
	}

	// if we see object
	if (m_object->memory().visual().visible_now(object))
		penalty -= 1000.f;

	// if object is actor and he/she sees us
	if (actor) {
		if (actor->memory().visual().visible_now(m_object))
			penalty -= (m_visible_enemy_bias_actor >= 0.f) ? m_visible_enemy_bias_actor : 900.f;
	}
	else {
		// if object is npc and it sees us
		const CCustomMonster	*monster = smart_cast<const CCustomMonster*>(object);
		if (monster && monster->memory().visual().visible_now(m_object))
			penalty -= (m_visible_enemy_bias_npc >= 0.f) ? m_visible_enemy_bias_npc : 300.f;
	}

#ifdef USE_EVALUATOR
	ai().ef_storage().non_alife().member_item() = 0;
	ai().ef_storage().non_alife().enemy_item() = 0;
	ai().ef_storage().non_alife().member() = m_object;
	ai().ef_storage().non_alife().enemy() = object;

	return (
		penalty +
		d2 / 100.f
	);
#else // USE_EVALUATOR
	float					distance = m_object->Position().distance_to_sqr(object->Position());
	return					(
		1000.f*(visible ? 0.f : 1.f) +
		distance
	);
#endif // USE_EVALUATOR
}

bool CEnemyManager::expedient(const CEntityAlive* object) const
{
	ai().ef_storage().non_alife().member() = m_object;
	VERIFY(ai().ef_storage().non_alife().member());
	ai().ef_storage().non_alife().enemy() = object;

	if (ai().ef_storage().m_pfExpediency->dwfGetDiscreteValue())
		return (true);

	if (m_object->memory().hit().hit(ai().ef_storage().non_alife().enemy()))
		return (true);
	return (false);
}

void CEnemyManager::reload(LPCSTR section)
{
	m_ignore_monster_threshold = READ_IF_EXISTS(pSettings, r_float, section, "ignore_monster_threshold", 1.f);
	m_max_ignore_distance = READ_IF_EXISTS(pSettings, r_float, section, "max_ignore_distance", 0.f);
	m_last_enemy_time = 0;
	m_last_enemy = 0;
	m_last_enemy_change = 0;
	m_useful_callback.clear();
	m_worker_route = false;
	answers_reset();
	forget_useful();
	VERIFY(m_ready_to_save);
}

void CEnemyManager::set_ready_to_save()
{
	if (m_ready_to_save)
		return;

	//	Msg							("%6d %s DEcreased enemy counter for player (%d -> %d)",Device.dwTimeGlobal,*m_object->cName(),Level().autosave_manager().not_ready_count(),Level().autosave_manager().not_ready_count()-1);
	Level().autosave_manager().dec_not_ready();
	m_ready_to_save = true;
}

void CEnemyManager::remove_links(CObject* object)
{
	// Object ids are reused, the next owner of this one must not inherit the answer
	forget_useful(object->ID());
	m_answer_zones.erase(object->ID());
	if (m_asking == object)
		m_asking = 0;

	// since we use no members in CEntityAlive during search,
	// we just use the pinter itself, we can just statically cast object
	OBJECTS::iterator I = std::find(m_objects.begin(), m_objects.end(), (CEntityAlive*)object);
	if (I != m_objects.end())
		m_objects.erase_fast(I);

	if (m_last_enemy == object)
		m_last_enemy = 0;

	if (m_selected == object)
		m_selected = 0;
}

void CEnemyManager::ignore_monster_threshold(const float& ignore_monster_threshold)
{
	m_ignore_monster_threshold = ignore_monster_threshold;
}

void CEnemyManager::restore_ignore_monster_threshold()
{
	m_ignore_monster_threshold = READ_IF_EXISTS(pSettings, r_float, *m_object->cNameSect(), "ignore_monster_threshold",
	                                            1.f);
}

float CEnemyManager::ignore_monster_threshold() const
{
	return (m_ignore_monster_threshold);
}

void CEnemyManager::max_ignore_monster_distance(const float& max_ignore_monster_distance)
{
	m_max_ignore_distance = max_ignore_monster_distance;
}

void CEnemyManager::restore_max_ignore_monster_distance()
{
	m_max_ignore_distance = READ_IF_EXISTS(pSettings, r_float, *m_object->cNameSect(), "max_ignore_distance", 0.f);
}

float CEnemyManager::max_ignore_monster_distance() const
{
	return (m_max_ignore_distance);
}

bool CEnemyManager::change_from_wounded(const CEntityAlive* current, const CEntityAlive* previous) const
{
	const CAI_Stalker* current_stalker = smart_cast<const CAI_Stalker*>(current);
	if (!current_stalker)
		return (false);

	if (current_stalker->wounded())
		return (false);

	const CAI_Stalker* previous_stalker = smart_cast<const CAI_Stalker*>(previous);
	if (!previous_stalker)
		return (false);

	if (!previous_stalker->wounded())
		return (false);

	return (true);
}

IC bool CEnemyManager::enemy_inertia(const CEntityAlive* previous_enemy) const
{
	if (smart_cast<CActor const*>(m_selected))
		return (Device.dwTimeGlobal <= (m_last_enemy_change + ENEMY_INERTIA_TIME_TO_ACTOR));

	if (previous_enemy && smart_cast<CActor const*>(previous_enemy))
		return (Device.dwTimeGlobal <= (m_last_enemy_change + ENEMY_INERTIA_TIME_FROM_ACTOR));

	return (Device.dwTimeGlobal <= (m_last_enemy_change + ENEMY_INERTIA_TIME_TO_SOMEBODY));
}

void CEnemyManager::on_enemy_change(const CEntityAlive* previous_enemy)
{
	VERIFY(previous_enemy);
	VERIFY(selected());

	if (!previous_enemy->g_Alive())
	{
		m_last_enemy_change = Device.dwTimeGlobal;
		return;
	}

	if (change_from_wounded(selected(), previous_enemy))
	{
		m_last_enemy_change = Device.dwTimeGlobal;
		return;
	}

	if (enemy_inertia(previous_enemy))
	{
		m_selected = previous_enemy;
		return;
	}

	if (!m_object->memory().visual().visible_now(previous_enemy) && m_object->memory().visual().visible_now(selected()))
	{
		m_last_enemy_change = Device.dwTimeGlobal;
		return;
	}

	m_last_enemy_change = Device.dwTimeGlobal;
}

void CEnemyManager::remove_wounded()
{
	struct no_wounded
	{
		IC static bool predicate(const CEntityAlive* enemy)
		{
			const CAI_Stalker* stalker = smart_cast<const CAI_Stalker*>(enemy);
			if (!stalker)
				return (false);

			if (!stalker->wounded())
				return (false);

			return (true);
		}
	};

	m_objects.erase(
		std::remove_if(
			m_objects.begin(),
			m_objects.end(),
			&no_wounded::predicate
		),
		m_objects.end()
	);
}

void CEnemyManager::process_wounded(bool& only_wounded)
{
	only_wounded = true;
	ENEMIES::const_iterator I = m_objects.begin();
	ENEMIES::const_iterator E = m_objects.end();
	for (; I != E; ++I)
	{
		const CAI_Stalker* stalker = smart_cast<const CAI_Stalker*>(*I);
		if (stalker && stalker->wounded())
			continue;

		only_wounded = false;
		break;
	}

	if (only_wounded)
	{
#if 0//def _DEBUG
		if (g_enemy_manager_second_update)
			Msg					("%6d ONLY WOUNDED LEFT %s",Device.dwTimeGlobal,*m_object->cName());
#endif // _DEBUG
		return;
	}

	remove_wounded();
}

bool CEnemyManager::need_update(const bool& only_wounded) const
{
	if (!selected())
		return (true);

	if (!selected()->g_Alive())
		return (true);

	if (!m_object->is_relation_enemy(selected()))
		return (true);

	if (enable_enemy_change() && !m_object->memory().visual().visible_now(selected()))
		return (true);

	if (only_wounded)
		return (false);

	const CAI_Stalker* stalker = smart_cast<const CAI_Stalker*>(selected());
	if (stalker && stalker->wounded())
		return (true);

	u32 last_hit_time = m_object->memory().hit().last_hit_time();
	if (last_hit_time && (last_hit_time > m_last_enemy_change))
	{
		ALife::_OBJECT_ID enemy_id = m_object->memory().hit().last_hit_object_id();
		VERIFY(enemy_id != ALife::_OBJECT_ID(-1));
		CObject const* enemy = Level().Objects.net_Find(enemy_id);
		VERIFY(enemy);
		CEntityAlive const* alive_enemy = smart_cast<CEntityAlive const*>(enemy);
		if (alive_enemy && m_object->is_relation_enemy(alive_enemy))
			return (true);
	}

	//	if (Actor() && m_object->memory().visual().visible_now(Actor()))
	//		return					(true);

	return (false);
}

void CEnemyManager::try_change_enemy()
{
	const CEntityAlive* previous_selected = selected();

	bool only_wounded;
	process_wounded(only_wounded);
	if (!need_update(only_wounded))
		return;

	inherited::update();

	if (selected() != previous_selected)
	{
		if (selected() && previous_selected)
			on_enemy_change(previous_selected);
		else
			m_last_enemy_change = Device.dwTimeGlobal;
	}

	if (selected() != previous_selected)
		m_object->on_enemy_change(previous_selected);

	if (selected() != previous_selected)
	{
		::luabind::functor<void> funct;
		if (ai().script_engine().functor("_G.CAI_Stalker__OnEnemySelected", funct))
			funct(m_object->lua_game_object(), selected() ? selected()->lua_game_object() : nullptr);
	}
}

void CEnemyManager::update()
{
	START_PROFILE("Memory Manager/enemies::update", PROF_CAT(AI))
		if (!m_ready_to_save)
		{
			//		Msg						("%6d %s DEcreased enemy counter for player (%d -> %d)",Device.dwTimeGlobal,*m_object->cName(),Level().autosave_manager().not_ready_count(),Level().autosave_manager().not_ready_count()-1);
			Level().autosave_manager().dec_not_ready();
		}

		m_ready_to_save = true;

		try_change_enemy();

		if (selected())
		{
			m_last_enemy_time = Device.dwTimeGlobal;
			m_last_enemy = selected();
		}

		if (!m_ready_to_save)
		{
			//		Msg						("%6d %s INcreased enemy counter for player (%d -> %d)",Device.dwTimeGlobal,*m_object->cName(),Level().autosave_manager().not_ready_count(),Level().autosave_manager().not_ready_count()+1);
			Level().autosave_manager().inc_not_ready();
		}

#if 0//def _DEBUG
	if (g_enemy_manager_second_update && selected() && smart_cast<const CAI_Stalker*>(selected()) && smart_cast<const CAI_Stalker*>(selected())->wounded())
		Msg						("%6d WOUNDED CHOOSED %s",Device.dwTimeGlobal,*m_object->cName());
#endif // _DEBUG

	STOP_PROFILE
}
