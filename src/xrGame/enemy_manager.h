////////////////////////////////////////////////////////////////////////////
//	Module 		: enemy_manager.h
//	Created 	: 30.12.2003
//  Modified 	: 30.12.2003
//	Author		: Dmitriy Iassenev
//	Description : Enemy manager
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "object_manager.h"
#include "entity_alive.h"
#include "custommonster.h"
#include "script_callback_ex.h"

class CAI_Stalker;

struct lua_State;
#include "enemy_answer_zones.h"

struct cached_useful
{
    u32 check_time = 0;
    u32 asked = 0; // when the script answered
    bool result = false;
};

namespace Feel
{
	struct sound_facts;
}

// What a listener's judgement of a sound says about "is this my enemy" (mt_hearing 2)
struct heard_enemy
{
	bool known = false; // in: the remembered answer is the one below, not the one in the cache
	bool store = false; // out: the answer is a new one, remember it
	bool given = false; // out: a zone answered
	bool between = false; // out: and it was a rule between the zones (ai_enemy_between), for the counter
	bool note = false, note_id = false; // out: write to the script's table; the enemy's id or nil
	cached_useful cache;
};

class CEnemyManager : public CObjectManager<const CEntityAlive>
{
public:
	typedef CObjectManager<const CEntityAlive> inherited;
	typedef OBJECTS ENEMIES;
	typedef CScriptCallbackEx<bool> USEFULE_CALLBACK;

private:
	CCustomMonster* m_object;
    mutable xr_unordered_flat_map<xr_object_id, cached_useful> m_useful_cache;
	CAI_Stalker* m_stalker;
	float m_ignore_monster_threshold;
	float m_max_ignore_distance;
	float m_visible_enemy_bias_actor;
	float m_visible_enemy_bias_npc;
	float m_hit_redirect_max;
	float m_hit_redirect_falloff;
	mutable bool m_ready_to_save;
	u32 m_last_enemy_time;
	const CEntityAlive* m_last_enemy;
	USEFULE_CALLBACK m_useful_callback;
	bool m_enable_enemy_change;
	bool m_worker_route; // lua_workers.engine_route: a script worker answer may stand in for the callback
	mutable bool m_heard; // inside is_useful_heard
	mutable const Feel::sound_facts* m_heard_facts; // inside is_useful_heard of mt_hearing
	// enemy_answer_zones.h
	mutable xr_unordered_flat_map<xr_object_id, enemy_zones::claim> m_answer_zones;
	u32 m_answer_generation;
	int m_answer_note; // the table whose field enemy_id the callback writes, in the registry of the scripts; -1 none
	mutable const CEntityAlive* m_asking; // the callback is running about this one
	mutable bool m_asking_claimed;
	int zone_answer(const CEntityAlive* object) const;
	// ai_enemy_between: the answer between the zones from the rules the script told, or enemy_zones::ask.
	// may_see: this thread may ask who sees whom (the game thread)
	int between_answer(const enemy_zones::claim& claim, const CEntityAlive* object, bool may_see) const;
	mutable int m_between_expected; // ai_enemy_between 2: what zone_answer would have answered, for ask_script
	int zone_judged(const CEntityAlive* object, ALife::ERelationType relation, heard_enemy& answer) const;
	mutable u32 m_note_turn; // take_judged
	mutable bool m_note_set;
	mutable xr_object_id m_note_id;
	bool write_note(bool set, xr_object_id id) const;
	CEntityAlive const* m_smart_cover_enemy;

private:
	u32 m_last_enemy_change;

private:
	IC bool enemy_inertia(const CEntityAlive* previous_enemy) const;
	bool need_update(const bool& only_wounded) const;
	void process_wounded(bool& only_wounded);
	bool change_from_wounded(const CEntityAlive* current, const CEntityAlive* previous) const;
	void remove_wounded();
	void try_change_enemy();

protected:
	void on_enemy_change(const CEntityAlive* previous_enemy);
	bool expedient(const CEntityAlive* object) const;

public:
	CEnemyManager(CCustomMonster* object);
	virtual ~CEnemyManager();
	// enemy_answer_zones.h. answer_note: 0 - none. answer_holds: false when the claim was not taken
	void answer_note(lua_State* state_with_table_on_top);
	bool answer_holds(const CEntityAlive* enemy, double true_upto, double false_beyond);
	// Right after a claim that was taken: the rules between its two distances. A number below 0: no such rule
	bool answer_between(const CEntityAlive* enemy, double memory, double height, double range, double least, int weather);
	void answers_reset();
	virtual void reload(LPCSTR section);
	virtual bool useful(const CEntityAlive* object) const;
	virtual bool is_useful(const CEntityAlive* object) const;
	// is_useful for a noise: g_heard_enemy_answer_ms lets an older answer of the script stand
	// facts: of the sound (mt_hearing), the relation is taken from them while they hold
	bool is_useful_heard(const CEntityAlive* object, const Feel::sound_facts* facts = 0) const;
	// mt_hearing 2. useful_judged: what useful() will answer for a noise, any thread, changes nothing; relation is
	// tfGetRelationType(object). enemy_zones::ask: a script has to be asked, or something not made for threads.
	// take_judged: game thread, does what useful() does besides answering. False: it cannot, and did nothing
	int useful_judged(const CEntityAlive* object, ALife::ERelationType relation, heard_enemy& answer) const;
	bool take_judged(xr_object_id id, const heard_enemy& answer, u32 turn) const;
	u32 useful_until(const CEntityAlive* object, bool answer) const; // how long useful() remembers an answer
	bool ask_script(const CEntityAlive* object) const;
	bool relation_enemy(const CEntityAlive* object) const;
	void worker_route(bool value) { m_worker_route = value; }
	virtual float evaluate(const CEntityAlive* object) const;
	virtual float do_evaluate(const CEntityAlive* object) const;
	virtual void update();
	virtual void set_ready_to_save();
	IC u32 last_enemy_time() const;
	IC const CEntityAlive* last_enemy() const;
	IC USEFULE_CALLBACK& useful_callback();
	void remove_links(CObject* object);

	// Ask the script again on the next check instead of using the cached answer
	void forget_useful() { m_useful_cache.clear(); }
	void forget_useful(xr_object_id id) { m_useful_cache.erase(id); }

public:
	void ignore_monster_threshold(const float& ignore_monster_threshold);
	void restore_ignore_monster_threshold();
	float ignore_monster_threshold() const;
	void max_ignore_monster_distance(const float& max_ignore_monster_distance);
	void restore_max_ignore_monster_distance();
	float max_ignore_monster_distance() const;
	void set_visible_enemy_bias(float actor_bias, float npc_bias);
	void set_hit_redirect(float max, float falloff);

public:
	void wounded(const CEntityAlive* wounded_enemy);
	IC const CEntityAlive* wounded() const;
	IC CEntityAlive const* selected() const;
	IC void set_enemy(CEntityAlive const* enemy);
	IC void invalidate_enemy();

public:
	IC void enable_enemy_change(const bool& value);
	IC bool enable_enemy_change() const;
};

#include "enemy_manager_inline.h"
