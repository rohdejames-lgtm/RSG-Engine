////////////////////////////////////////////////////////////////////////////
//	Module 		: sound_memory_manager.cpp
//	Created 	: 02.10.2001
//  Modified 	: 19.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Sound memory manager
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "sound_memory_manager.h"
#include "memory_manager.h"
#include "hit_memory_manager.h"
#include "visual_memory_manager.h"
#include "enemy_manager.h"
#include "find_remembered.h"
#include "memory_space_impl.h"
#include "custommonster.h"
#include "ai_object_location.h"
#include "level_graph.h"
#include "sound_user_data_visitor.h"
#include "agent_manager.h"
#include "agent_member_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "profiler.h"
#include "client_spawn_manager.h"
#include "../xrEngine/IGame_Persistent.h"

#include "stalker_movement_manager_smart_cover.h"
#include "movement_manager_space.h"
#include "stalker_planner.h"
#include "ai_sounds.h"
#include "relation_cache.h"
#include "stalker_sound_data_visitor.h"
#include "hearing_scripts.h"
#include "enemy_answer_zones.h"
#include "game_object_space.h"
#include "agent_enemy_manager.h"
#include "character_community.h"
#include "InventoryOwner.h"
#include "../xrEngine/feel_sound.h"

#ifndef MASTER_GOLD
#	include "actor.h"
#	include "ai_debug.h"
#endif // MASTER_GOLD

#define SILENCE
//#define SAVE_OWN_SOUNDS
//#define SAVE_OWN_ITEM_SOUNDS
// #define SAVE_NON_ALIVE_OBJECT_SOUNDS
// #define SAVE_FRIEND_ITEM_SOUNDS
// #define SAVE_FRIEND_SOUNDS
//#define SAVE_VISIBLE_OBJECT_SOUNDS

const float COMBAT_SOUND_PERCEIVE_RADIUS_SQR = _sqr(5.f);

CSoundMemoryManager::~CSoundMemoryManager()
{
	clear_delayed_objects();
#ifdef USE_SELECTED_SOUND
	xr_delete				(m_selected_sound);
#endif
}

void CSoundMemoryManager::Load(LPCSTR section)
{
}

void CSoundMemoryManager::reinit()
{
	m_sounds = 0;
	m_priorities.clear();
	m_last_sound_time = 0;
	m_sound_threshold = m_min_sound_threshold;
	VERIFY(_valid(m_sound_threshold));
#ifdef USE_SELECTED_SOUND
	xr_delete				(m_selected_sound);
#endif
}

void CSoundMemoryManager::reload(LPCSTR section)
{
	m_max_sound_count = READ_IF_EXISTS(pSettings, r_s32, section, "DynamicSoundsCount", 1);
	m_min_sound_threshold = READ_IF_EXISTS(pSettings, r_float, section, "sound_threshold", 0.05f);
	m_self_sound_factor = READ_IF_EXISTS(pSettings, r_float, section, "self_sound_factor", 0.f);
	m_sound_decrease_quant = READ_IF_EXISTS(pSettings, r_u32, section, "self_decrease_quant", 250);
	m_decrease_factor = READ_IF_EXISTS(pSettings, r_float, section, "self_decrease_factor", .95f);

	LPCSTR sound_perceive_section = READ_IF_EXISTS(pSettings, r_string, section, "sound_perceive_section", section);
	m_weapon_factor = READ_IF_EXISTS(pSettings, r_float, sound_perceive_section, "weapon", 10.f);
	m_item_factor = READ_IF_EXISTS(pSettings, r_float, sound_perceive_section, "item", 1.f);
	m_npc_factor = READ_IF_EXISTS(pSettings, r_float, sound_perceive_section, "npc", 1.f);
	m_anomaly_factor = READ_IF_EXISTS(pSettings, r_float, sound_perceive_section, "anomaly", 1.f);
	m_world_factor = READ_IF_EXISTS(pSettings, r_float, sound_perceive_section, "world", 1.f);
}

IC void CSoundMemoryManager::update_sound_threshold()
{
	VERIFY(_valid(m_self_sound_factor));
	VERIFY(_valid(m_sound_threshold));
	VERIFY(_valid(m_min_sound_threshold));
	VERIFY(!fis_zero(m_decrease_factor));
	VERIFY(m_sound_decrease_quant);
	// t = max(t*f^((tc - tl)/tq),min_threshold)
	m_sound_threshold = _max(
		m_self_sound_factor *
		m_sound_threshold *
		exp(
			float(Device.dwTimeGlobal - m_last_sound_time) /
			float(m_sound_decrease_quant) *
			log(m_decrease_factor)
		),
		m_min_sound_threshold
	);
	VERIFY(_valid(m_sound_threshold));
}

IC u32 CSoundMemoryManager::priority(const MemorySpace::CSoundObject& sound) const
{
	u32 priority = u32(-1);
	xr_map<ESoundTypes, u32>::const_iterator I = m_priorities.begin();
	xr_map<ESoundTypes, u32>::const_iterator E = m_priorities.end();
	for (; I != E; ++I)
		if (((*I).second < priority) && ((*I).first & sound.m_sound_type) == (*I).first)
			priority = (*I).second;
	return (priority);
}

void CSoundMemoryManager::enable(const CObject* object, bool enable)
{
	xr_vector<CSoundObject>::iterator J = std::find(m_sounds->begin(), m_sounds->end(), object_id(object));
	if (J == m_sounds->end())
		return;
	(*J).m_enabled = enable;
}

IC bool is_sound_type(int s, const ESoundTypes& t)
{
	return ((s & t) == t);
}

void CSoundMemoryManager::feel_sound_new(CObject* object, int sound_type, CSound_UserDataPtr user_data,
                                         const Fvector& position, float sound_power)
{
	PROF_EVENT("CSoundMemoryManager::feel_sound_new", PROF_CAT(AI));
#ifndef MASTER_GOLD
	if (object && smart_cast<CActor*>(object) && psAI_Flags.test(aiIgnoreActor))
		return;
#endif // MASTER_GOLD

	VERIFY(_valid(sound_power));
	if (!m_sounds)
		return;

	if (user_data)
		user_data->accept(m_visitor);

	CObject* self = m_object;
	VERIFY(self);
#ifndef SILENCE
	Msg						("%s (%d) - sound type %x from %s at %d in (%.2f,%.2f,%.2f) with power %.2f",*self->cName(),Device.dwTimeGlobal,sound_type,object ? *object->cName() : "world",Device.dwTimeGlobal,position.x,position.y,position.z,sound_power);
#endif

	VERIFY(_valid(m_sound_threshold));
	{
		PROF_EVENT("Sound: NPC hearing callback", PROF_CAT(AI));
		m_object->sound_callback(object, sound_type, position, sound_power);
	}
	VERIFY(_valid(m_sound_threshold));

	update_sound_threshold();

	CEntityAlive* entity_alive = m_object;
	if (!entity_alive->g_Alive())
		return;

	VERIFY(_valid(sound_power));
	if (is_sound_type(sound_type, SOUND_TYPE_WEAPON))
		sound_power *= m_weapon_factor;

	VERIFY(_valid(sound_power));
	if (is_sound_type(sound_type, SOUND_TYPE_ITEM))
		sound_power *= m_item_factor;

	VERIFY(_valid(sound_power));
	if (is_sound_type(sound_type, SOUND_TYPE_MONSTER))
		sound_power *= m_npc_factor;

	VERIFY(_valid(sound_power));
	if (is_sound_type(sound_type, SOUND_TYPE_ANOMALY))
		sound_power *= m_anomaly_factor;

	VERIFY(_valid(sound_power));
	if (is_sound_type(sound_type, SOUND_TYPE_WORLD))
		sound_power *= m_world_factor;

	VERIFY(_valid(sound_power));
	if (sound_power >= m_sound_threshold)
	{
		if (is_sound_type(sound_type, SOUND_TYPE_WEAPON_SHOOTING))
		{
			// this is fake!
			CEntityAlive* _entity_alive = smart_cast<CEntityAlive*>(object);
			if (_entity_alive && (self->ID() != _entity_alive->ID()) && (_entity_alive->g_Team() != entity_alive->
				g_Team()))
				m_object->memory().hit().add(_entity_alive);
		}
		if (!m_stalker || !m_stalker->memory().enemy().selected())
			add(object, sound_type, position, sound_power);
		else
		{
			if (object)
			{
				//				bool		is_shooting = is_sound_type(sound_type,SOUND_TYPE_WEAPON_SHOOTING);
				//				bool		is_colliding = is_sound_type(sound_type,SOUND_TYPE_WORLD_OBJECT_COLLIDING);
				//				bool		very_close = m_stalker->Position().distance_to_sqr(object->Position()) <= COMBAT_SOUND_PERCEIVE_RADIUS_SQR;
				//				if (is_shooting || is_colliding || very_close)
				add(object, sound_type, position, sound_power);
			}
		}
	}

	m_last_sound_time = Device.dwTimeGlobal;
	VERIFY(_valid(m_sound_threshold));
	m_sound_threshold = _max(m_sound_threshold, sound_power);
	VERIFY(_valid(m_sound_threshold));
}

void CSoundMemoryManager::add(const CSoundObject& sound_object, bool check_for_existance)
{
	if (check_for_existance)
	{
		if (m_sounds->end() != std::find(m_sounds->begin(), m_sounds->end(), object_id(sound_object.m_object)))
			return;
	}

	VERIFY(m_max_sound_count);
	if (m_max_sound_count <= m_sounds->size())
	{
		xr_vector<CSoundObject>::iterator I = std::min_element(m_sounds->begin(), m_sounds->end(),
		                                                       SLevelTimePredicate<CGameObject>());
		VERIFY(m_sounds->end() != I);
		*I = sound_object;
	}
	else
		m_sounds->push_back(sound_object);
}

void CSoundMemoryManager::add(const CObject* object, int sound_type, const Fvector& position, float sound_power)
{
	PROF_EVENT("SoundMemory::add", PROF_CAT(AI));
#ifndef SAVE_OWN_SOUNDS
	// we do not want to save our own sounds
	if (object && (m_object->ID() == object->ID()))
		return;
#endif

#ifndef SAVE_OWN_ITEM_SOUNDS
	// we do not want to save the sounds which was from the items we own
	if (object && object->H_Parent() && (object->H_Parent()->ID() == m_object->ID()))
		return;
#endif

#ifndef SAVE_NON_ALIVE_OBJECT_SOUNDS
	// we do not want to save sounds from the non-alive objects (?!)
	if (object && !m_object->memory().enemy().selected() && !smart_cast<const CEntityAlive*>(object))
		return;
#endif

	// we do not want to save sounds from the teammates and neutrals items
	// Each relation below is asked once: this runs for every sound an NPC hears, and one answer costs
	// two registry searches plus rank and reputation lookups. The old conditions asked twice.
	CEntityAlive *me_entity_alive = m_object;
	if (object && object->H_Parent())
	{
		const CEntityAlive* parent_entity_alive = smart_cast<const CEntityAlive*>(object->H_Parent());
		if (parent_entity_alive)
		{
			const ALife::ERelationType relation = me_entity_alive->tfGetRelationType(parent_entity_alive);
			if (relation == ALife::eRelationTypeFriend || relation == ALife::eRelationTypeNeutral)
				return;
		}
	}

	const CEntityAlive *who_entity_alive = smart_cast<const CEntityAlive*>(object);
	// we do not want to save sounds from the teammates and neutrals
	if (who_entity_alive && me_entity_alive)
	{
		const ALife::ERelationType relation = me_entity_alive->tfGetRelationType(who_entity_alive);
		if (relation == ALife::eRelationTypeFriend || relation == ALife::eRelationTypeNeutral)
			return;
	}

	if(who_entity_alive && !m_object->memory().enemy().is_useful_heard(who_entity_alive))
		return;

	const CGameObject* game_object = smart_cast<const CGameObject*>(object);
	if (!game_object && object)
		return;

	bool heavy_sound = ((sound_type&SOUND_TYPE_WEAPON_SHOOTING) == SOUND_TYPE_WEAPON_SHOOTING ||
					(sound_type&SOUND_TYPE_WEAPON_BULLET_HIT) == SOUND_TYPE_WEAPON_BULLET_HIT ||
					(sound_type&SOUND_TYPE_WEAPON_EMPTY_CLICKING) == SOUND_TYPE_WEAPON_EMPTY_CLICKING || 
					(sound_type&SOUND_TYPE_STEP) == SOUND_TYPE_STEP);

	if(heavy_sound && sound_power >= 4.f)
	{
		if(CAI_Stalker *stalker = smart_cast<CAI_Stalker*>(m_object))
		{
			if(who_entity_alive && who_entity_alive->g_Alive() && !m_object->memory().visual().visible_now(who_entity_alive))
			{
				stalker->movement().set_mental_state(eMentalStateDanger);
				CNotYetVisibleObject        new_object;
				new_object.m_object         = smart_cast<const CGameObject*>(object);
				new_object.m_value          = 1.0f;
				new_object.m_prev_time      = Device.dwTimeGlobal-1;
				new_object.m_update_time    = Device.dwTimeGlobal;
				m_object->memory().visual().add_not_yet_visible_object(new_object);
				m_object->memory().visual().add_visible_object(object, Device.fTimeDelta);
				//Msg("sound_power %f", sound_power);
			}
		}
	}

	const CGameObject* self = m_object;

	xr_vector<CSoundObject>::iterator J = find_remembered(m_sounds->begin(), m_sounds->end(), game_object, object_id(object));
	if (m_sounds->end() == J)
	{
		CSoundObject sound_object;

		sound_object.fill(game_object, self, ESoundTypes(sound_type), sound_power,
		                  !m_stalker ? squad_mask_type(-1) : m_stalker->agent_manager().member().mask(m_stalker));
		if (!game_object)
			sound_object.m_object_params.m_position = position;
#ifdef USE_FIRST_GAME_TIME
		sound_object.m_first_game_time	= Level().GetGameTime();
#endif
#ifdef USE_FIRST_LEVEL_TIME
		sound_object.m_first_level_time	= Device.dwTimeGlobal;
#endif
		add(sound_object);
	}
	else
	{
		(*J).fill(game_object, self, ESoundTypes(sound_type), sound_power,
		          (!m_stalker
			           ? (*J).m_squad_mask.get()
			           : ((*J).m_squad_mask.get() | m_stalker->agent_manager().member().mask(m_stalker))));
		if (!game_object)
			(*J).m_object_params.m_position = position;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// mt_hearing 1. feel_sound_new and add above, written again for a sound that comes with facts. The steps, their order and
// what they write are the same; the differences, none of which changes a result:
//   * what kind of object the source is comes from the facts (a cast gives the same answer for the same object)
//   * the relation to the source is worked out once per sound, on another core, and used while the ranks,
//     reputations and communities of both, the table between their communities and the relation registry are as they
//     were then (heard_relation). The old code works it out up to three times per sound
//   * exp() is not called for a second sound in the same millisecond: it would return 1
// ---------------------------------------------------------------------------------------------------------------------
enum { heard_has_relation = 1 };

void CSoundMemoryManager::facts(const CObject* object, Feel::sound_facts& F, const Feel::sound_facts* same_pair) const
{
	if (!object)
		return;

	if (same_pair)
	{
		F = *same_pair;
		return;
	}

	const CEntityAlive* entity_alive = smart_cast<const CEntityAlive*>(object);
	F.who = object;
	F.p[0] = smart_cast<const CGameObject*>(object);
	F.p[1] = entity_alive;
	if (!entity_alive || !m_stalker)
		return;

	// The case CAI_Stalker::tfGetRelationType gives to the relation registry
	const CInventoryOwner* other = smart_cast<const CInventoryOwner*>(entity_alive);
	if (!other || const_cast<CEntityAlive*>(entity_alive)->cast_base_monster())
		return;

	const CInventoryOwner* self = m_stalker;
	F.stamp = relation_cache::changes(); // before the registry is read
	F.v[1] = int(self->Rank());
	F.v[2] = int(self->Reputation());
	F.v[3] = int(self->Community());
	F.v[4] = int(other->Rank());
	F.v[5] = int(other->Reputation());
	F.v[6] = int(other->Community());
	F.v[7] = int(CHARACTER_COMMUNITY::relation(self->Community(), other->Community()));
	F.v[0] = int(m_stalker->tfGetRelationType(entity_alive));
	F.p[2] = other;
	F.state |= heard_has_relation;
}

ALife::ERelationType CSoundMemoryManager::heard_relation(const Feel::sound_facts& F, const CEntityAlive* who) const
{
	if ((F.state & heard_has_relation) && (F.p[1] == who) && m_stalker)
	{
		const CInventoryOwner* self = m_stalker;
		const CInventoryOwner* other = static_cast<const CInventoryOwner*>(F.p[2]);
		if (
			(F.stamp == relation_cache::changes()) &&
			(F.v[1] == int(self->Rank())) &&
			(F.v[2] == int(self->Reputation())) &&
			(F.v[3] == int(self->Community())) &&
			(F.v[4] == int(other->Rank())) &&
			(F.v[5] == int(other->Reputation())) &&
			(F.v[6] == int(other->Community())) &&
			(F.v[7] == int(CHARACTER_COMMUNITY::relation(self->Community(), other->Community())))
		)
			return (ALife::ERelationType(F.v[0]));
	}
	const CEntityAlive* me_entity_alive = m_object;
	return (me_entity_alive->tfGetRelationType(who));
}

void CSoundMemoryManager::heard_in_full(CObject* object, int sound_type, CSound_UserDataPtr user_data,
                                        const Fvector& position, float sound_power, const Feel::sound_facts& F)
{
	PROF_EVENT("CSoundMemoryManager::heard", PROF_CAT(AI));
	if (F.who != object)
	{
		feel_sound_new(object, sound_type, user_data, position, sound_power);
		return;
	}

#ifndef MASTER_GOLD
	if (object && smart_cast<CActor*>(object) && psAI_Flags.test(aiIgnoreActor))
		return;
#endif // MASTER_GOLD

	VERIFY(_valid(sound_power));
	if (!m_sounds)
		return;

	if (user_data)
		user_data->accept(m_visitor);

	CObject* self = m_object;
	VERIFY(self);

	m_object->sound_callback_known(!!F.p[0], object, sound_type, position, sound_power);

	// t*f^0 is t, when f^0 can be worked out at all
	if ((Device.dwTimeGlobal != m_last_sound_time) || !(m_decrease_factor > 0.f) || !m_sound_decrease_quant)
		update_sound_threshold();
	else
		m_sound_threshold = _max(m_self_sound_factor * m_sound_threshold * 1.f, m_min_sound_threshold);

	CEntityAlive* entity_alive = m_object;
	if (!entity_alive->g_Alive())
		return;

	if (is_sound_type(sound_type, SOUND_TYPE_WEAPON))
		sound_power *= m_weapon_factor;

	if (is_sound_type(sound_type, SOUND_TYPE_ITEM))
		sound_power *= m_item_factor;

	if (is_sound_type(sound_type, SOUND_TYPE_MONSTER))
		sound_power *= m_npc_factor;

	if (is_sound_type(sound_type, SOUND_TYPE_ANOMALY))
		sound_power *= m_anomaly_factor;

	if (is_sound_type(sound_type, SOUND_TYPE_WORLD))
		sound_power *= m_world_factor;

	VERIFY(_valid(sound_power));
	if (sound_power >= m_sound_threshold)
	{
		if (is_sound_type(sound_type, SOUND_TYPE_WEAPON_SHOOTING))
		{
			// this is fake!
			const CEntityAlive* _entity_alive = static_cast<const CEntityAlive*>(F.p[1]);
			if (_entity_alive && (self->ID() != _entity_alive->ID()) && (_entity_alive->g_Team() != entity_alive->
				g_Team()))
				m_object->memory().hit().add_heard(_entity_alive, F);
		}
		if (!m_stalker || !m_stalker->memory().enemy().selected())
			add_heard(object, sound_type, position, sound_power, F);
		else
		{
			if (object)
				add_heard(object, sound_type, position, sound_power, F);
		}
	}

	m_last_sound_time = Device.dwTimeGlobal;
	VERIFY(_valid(m_sound_threshold));
	m_sound_threshold = _max(m_sound_threshold, sound_power);
	VERIFY(_valid(m_sound_threshold));
}

void CSoundMemoryManager::add_heard(const CObject* object, int sound_type, const Fvector& position, float sound_power,
                                    const Feel::sound_facts& F)
{
	PROF_EVENT("SoundMemory::add_heard", PROF_CAT(AI));
	// we do not want to save our own sounds
	if (object && (m_object->ID() == object->ID()))
		return;

	// we do not want to save the sounds which was from the items we own
	if (object && object->H_Parent() && (object->H_Parent()->ID() == m_object->ID()))
		return;

	const CEntityAlive* who_entity_alive = static_cast<const CEntityAlive*>(F.p[1]);
	// we do not want to save sounds from the non-alive objects (?!)
	if (object && !m_object->memory().enemy().selected() && !who_entity_alive)
		return;

	// we do not want to save sounds from the teammates and neutrals items
	CEntityAlive* me_entity_alive = m_object;
	if (object && object->H_Parent())
	{
		const CEntityAlive* parent_entity_alive = smart_cast<const CEntityAlive*>(object->H_Parent());
		if (parent_entity_alive)
		{
			const ALife::ERelationType relation = me_entity_alive->tfGetRelationType(parent_entity_alive);
			if (relation == ALife::eRelationTypeFriend || relation == ALife::eRelationTypeNeutral)
				return;
		}
	}

	// we do not want to save sounds from the teammates and neutrals
	if (who_entity_alive && me_entity_alive)
	{
		const ALife::ERelationType relation = heard_relation(F, who_entity_alive);
		if (relation == ALife::eRelationTypeFriend || relation == ALife::eRelationTypeNeutral)
			return;
	}

	if (who_entity_alive && !m_object->memory().enemy().is_useful_heard(who_entity_alive, &F))
		return;

	const CGameObject* game_object = static_cast<const CGameObject*>(F.p[0]);
	if (!game_object && object)
		return;

	bool heavy_sound = ((sound_type&SOUND_TYPE_WEAPON_SHOOTING) == SOUND_TYPE_WEAPON_SHOOTING ||
					(sound_type&SOUND_TYPE_WEAPON_BULLET_HIT) == SOUND_TYPE_WEAPON_BULLET_HIT ||
					(sound_type&SOUND_TYPE_WEAPON_EMPTY_CLICKING) == SOUND_TYPE_WEAPON_EMPTY_CLICKING ||
					(sound_type&SOUND_TYPE_STEP) == SOUND_TYPE_STEP);

	if(heavy_sound && sound_power >= 4.f)
	{
		if(CAI_Stalker *stalker = smart_cast<CAI_Stalker*>(m_object))
		{
			if(who_entity_alive && who_entity_alive->g_Alive() && !m_object->memory().visual().visible_now(who_entity_alive))
			{
				stalker->movement().set_mental_state(eMentalStateDanger);
				CNotYetVisibleObject        new_object;
				new_object.m_object         = game_object;
				new_object.m_value          = 1.0f;
				new_object.m_prev_time      = Device.dwTimeGlobal-1;
				new_object.m_update_time    = Device.dwTimeGlobal;
				m_object->memory().visual().add_not_yet_visible_object(new_object);
				m_object->memory().visual().add_visible_object(object, Device.fTimeDelta);
			}
		}
	}

	const CGameObject* self = m_object;

	xr_vector<CSoundObject>::iterator J = find_remembered(m_sounds->begin(), m_sounds->end(), game_object, object_id(object));
	if (m_sounds->end() == J)
	{
		CSoundObject sound_object;

		sound_object.fill(game_object, self, ESoundTypes(sound_type), sound_power,
		                  !m_stalker ? squad_mask_type(-1) : m_stalker->agent_manager().member().mask(m_stalker));
		if (!game_object)
			sound_object.m_object_params.m_position = position;
#ifdef USE_FIRST_GAME_TIME
		sound_object.m_first_game_time	= Level().GetGameTime();
#endif
#ifdef USE_FIRST_LEVEL_TIME
		sound_object.m_first_level_time	= Device.dwTimeGlobal;
#endif
		add(sound_object);
	}
	else
	{
		(*J).fill(game_object, self, ESoundTypes(sound_type), sound_power,
		          (!m_stalker
			           ? (*J).m_squad_mask.get()
			           : ((*J).m_squad_mask.get() | m_stalker->agent_manager().member().mask(m_stalker))));
		if (!game_object)
			(*J).m_object_params.m_position = position;
	}
}
// ---------------------------------------------------------------------------------------------------------------------
// mt_hearing 2. Every listener first judges all of its sounds of the frame on some core (judge): threshold, relation,
// "is this my enemy" as far as it is remembered or a zone answers it. decide() says what heard_in_full will do with a
// sound and writes nothing; the state it starts from is the one after the listener's sound before. The game thread then
// goes through all sounds in the old order and does what was decided (commit), so the memories, which a whole group
// shares, are filled in the old order.
// A decision is used while
//   * no script has run since that did not promise to change nothing (facts.turn is the turn of now), and
//   * the listener is in the state the decision starts from (facts.order is m_run.next).
// Otherwise it is made again, here and now. What needs a script goes the old way: heard_in_full. The threshold after such
// a sound is known beforehand, so the judging goes on behind it; only the answer to "is this my enemy" is not, so sounds
// of the same source that need it wait until they are given out.
// A voice (what other stalkers tell by shouting) runs in commit without making anything out of date: see voice_effect.
// ---------------------------------------------------------------------------------------------------------------------
enum
{
	heard_decided = 2,
	heard_hit = 4, // remember a hit of 0
	heard_store = 8, // remember the sound
	heard_remember = 16, // a new answer to "is this my enemy"
	heard_enemy_yes = 32,
	heard_given = 64, // by a zone
	heard_note = 128,
	heard_note_id = 256,
	heard_placed = 512, // source_vertex, source_at
	heard_refused = 1024, // decide could not
	heard_repeated = 2048, // the listener had this source before in this frame
	heard_waits = 4096, // an earlier sound of this source was refused: the answer is not known here
	heard_measured = 8192, // loud and threshold are set
	heard_spoken = 16384, // comes with a voice
	heard_told = 32768, // which will tell the listener something
	heard_seen = 65536, // decided so because the source is in sight
	heard_between = 131072, // heard_given by a rule between the zones (ai_enemy_between): for the counter
	heard_reason_shift = 20, // hearing_scripts::reason, with heard_refused
	// Of the listener's sound before from the same source: its answer is not in the cache yet
	heard_kept = heard_has_relation | heard_remember | heard_enemy_yes | heard_placed | heard_waits,
};

static bool heard_refuse(Feel::sound_facts& F, hearing_scripts::reason why)
{
	F.state |= heard_refused | (unsigned(why) << heard_reason_shift);
	return (false);
}

namespace hearing_scripts
{
	void report(uint32_t frames)
	{
		static counts before = {};
		const counts now = count(), old = before;
		before = now;
		if (!frames || (now.sounds == old.sounds))
			return;
		Msg("*   hearing: %u sounds given to stalkers, %u of a source heard before in the frame | judged beforehand %u, "
			"judged again %u, in full %u | judgements out of date %u times in %u frames",
			now.sounds - old.sounds, now.repeated - old.repeated, now.ready - old.ready, now.live - old.live,
			now.in_full - old.in_full, now.doubted - old.doubted, frames);
		const auto why = [&](reason r) { return (now.why[r] - old.why[r]); };
		Msg("*   hearing, beforehand: too quiet %u, voices that told something %u | again without a script in between %u | "
			"in full: enemy callback %u, hit callback %u, loud and unseen %u, script's table %u, no facts %u, other %u | "
			"out of date by a script %u, relations %u, enemy_answers_changed %u",
			now.quiet - old.quiet, now.voices - old.voices, now.late - old.late, why(why_enemy), why(why_hit),
			why(why_unseen), why(why_note), why(why_no_facts), why(why_other), now.by_script - old.by_script,
			now.by_relation - old.by_relation, now.by_answers - old.by_answers);
	}
}

// What update_sound_threshold makes of these two
float CSoundMemoryManager::faded_threshold(float threshold, u32 last_sound_time) const
{
	// t*f^0 is t, when f^0 can be worked out at all
	if ((Device.dwTimeGlobal == last_sound_time) && (m_decrease_factor > 0.f) && m_sound_decrease_quant)
		return (_max(m_self_sound_factor * threshold * 1.f, m_min_sound_threshold));
	return (_max(
		m_self_sound_factor *
		threshold *
		exp(
			float(Device.dwTimeGlobal - last_sound_time) /
			float(m_sound_decrease_quant) *
			log(m_decrease_factor)
		),
		m_min_sound_threshold
	));
}

float CSoundMemoryManager::loudness(int sound_type, float sound_power) const
{
	if (is_sound_type(sound_type, SOUND_TYPE_WEAPON))
		sound_power *= m_weapon_factor;

	if (is_sound_type(sound_type, SOUND_TYPE_ITEM))
		sound_power *= m_item_factor;

	if (is_sound_type(sound_type, SOUND_TYPE_MONSTER))
		sound_power *= m_npc_factor;

	if (is_sound_type(sound_type, SOUND_TYPE_ANOMALY))
		sound_power *= m_anomaly_factor;

	if (is_sound_type(sound_type, SOUND_TYPE_WORLD))
		sound_power *= m_world_factor;

	return (sound_power);
}

// The steps of heard_in_full, CHitMemoryManager::add_heard and add_heard in their order, up to what they write.
// In: facts.p, the relation, type, power, and what is kept of an earlier sound (heard_kept). False: only heard_in_full
// can do it
bool CSoundMemoryManager::decide(const CObject* object, CSound_UserData* voice, float threshold, u32 last_sound_time,
                                 Feel::sound_facts& F) const
{
#ifndef MASTER_GOLD
	if (object && smart_cast<const CActor*>(object) && psAI_Flags.test(aiIgnoreActor))
		return (heard_refuse(F, hearing_scripts::why_other));
#endif // MASTER_GOLD

	if (!m_sounds || !m_stalker || !m_object->g_Alive())
		return (heard_refuse(F, hearing_scripts::why_other));

	const int sound_type = F.type;
	const float faded = faded_threshold(threshold, last_sound_time);
	const float sound_power = loudness(sound_type, F.power);

	F.loud = sound_power;
	F.threshold = _max(faded, sound_power);
	F.state |= heard_measured;
	const bool told = voice && (voice_effect(*m_stalker, voice) != heard_voice_nothing);
	if (told)
		F.state |= heard_told;
	if (!(sound_power >= faded))
		return (true);

	const CGameObject* const game_object = static_cast<const CGameObject*>(F.p[0]);
	const CEntityAlive* const who = static_cast<const CEntityAlive*>(F.p[1]);
	const ALife::ERelationType relation = who ? heard_relation(F, who) : ALife::eRelationTypeDummy;

	unsigned result = 0;
	if (is_sound_type(sound_type, SOUND_TYPE_WEAPON_SHOOTING) && who && (m_object->ID() != who->ID()) &&
		(who->g_Team() != m_object->g_Team()))
	{
		if (!m_object->m_script_skip_zero_hits && m_object->callback(GameObject::eHit))
			return (heard_refuse(F, hearing_scripts::why_hit));
		if (relation != ALife::eRelationTypeFriend)
			result |= heard_hit;
	}

	const bool wanted = [&]() -> bool
	{
		if (!object)
			return (!m_object->memory().enemy().selected());
		if (m_object->ID() == object->ID())
			return (false);
		const CObject* const parent = object->H_Parent();
		if (parent && (parent->ID() == m_object->ID()))
			return (false);
		if (!who && !m_object->memory().enemy().selected())
			return (false);
		if (parent)
		{
			const CEntityAlive* const parent_entity_alive = smart_cast<const CEntityAlive*>(parent);
			if (parent_entity_alive)
			{
				const CEntityAlive* const self = m_object;
				const ALife::ERelationType to_parent = self->tfGetRelationType(parent_entity_alive);
				if (to_parent == ALife::eRelationTypeFriend || to_parent == ALife::eRelationTypeNeutral)
					return (false);
			}
		}
		return (!who || !(relation == ALife::eRelationTypeFriend || relation == ALife::eRelationTypeNeutral));
	}();

	if (wanted)
	{
		int useful = enemy_zones::yes;
		if (who)
		{
			if (F.state & heard_waits)
				return (heard_refuse(F, hearing_scripts::why_waits));
			heard_enemy answer;
			if (F.state & heard_remember)
			{
				answer.known = true;
				answer.cache.result = !!(F.state & heard_enemy_yes);
				answer.cache.asked = F.answer_asked;
				answer.cache.check_time = F.answer_until;
			}
			useful = m_stalker->agent_manager().enemy().useful_enemy(who, m_stalker)
				         ? m_object->memory().enemy().useful_judged(who, relation, answer)
				         : int(enemy_zones::no);
			if (useful == enemy_zones::ask)
				return (heard_refuse(F, hearing_scripts::why_enemy));

			// A loud sound of somebody alive and unseen: the danger state, and visibility, which asks a script.
			// A voice may push somebody out of the visual memory first
			const bool heavy_sound = is_sound_type(sound_type, SOUND_TYPE_WEAPON_SHOOTING) ||
				is_sound_type(sound_type, SOUND_TYPE_WEAPON_BULLET_HIT) ||
				is_sound_type(sound_type, SOUND_TYPE_WEAPON_EMPTY_CLICKING) || is_sound_type(sound_type, SOUND_TYPE_STEP);
			if ((useful == enemy_zones::yes) && heavy_sound && (sound_power >= 4.f) && who->g_Alive())
			{
				if (told || !m_object->memory().visual().visible_now(who))
					return (heard_refuse(F, hearing_scripts::why_unseen));
				result |= heard_seen;
			}

			if (answer.store)
			{
				F.state &= ~heard_enemy_yes;
				result |= heard_remember | (answer.cache.result ? heard_enemy_yes : 0);
				F.answer_asked = answer.cache.asked;
				F.answer_until = answer.cache.check_time;
			}
			if (answer.given)
				result |= heard_given | (answer.between ? heard_between : 0);
			if (answer.note)
				result |= heard_note | (answer.note_id ? heard_note_id : 0);
		}
		if ((useful == enemy_zones::yes) && (game_object || !object))
			result |= heard_store;
	}

	if ((result & (heard_hit | heard_store)) && game_object && !(F.state & heard_placed))
	{
		CObjectParams<CGameObject> source;
		source.fill(game_object);
		F.source_vertex = source.m_level_vertex_id;
		F.source_at = source.m_position;
		result |= heard_placed;
	}
	F.state |= result;
	return (true);
}

void CSoundMemoryManager::read_self(u32 turn)
{
	CObjectParams<CGameObject> self;
	self.fill(m_object);
	m_run.self = self;
	m_run.mask = m_stalker->agent_manager().member().mask(m_stalker);
	m_run.turn = turn;
}

void CSoundMemoryManager::judge(const Feel::sound_given* sounds, size_t count, u32 turn)
{
	m_run.next = 0;
	m_run.turn = 0;
	if (!m_stalker || !m_sounds || !m_object->g_Alive())
		return;
	read_self(turn);

	enum { memo_size = 64 };
	// The last sound + 1 of the sources that share a place; facts.before leads to the ones before. All of them have to be
	// found: what an earlier sound of the source will remember is not in the cache yet
	unsigned memo[memo_size] = {};

	float threshold = m_sound_threshold;
	u32 last_sound_time = m_last_sound_time;
	bool decides = true;
	u32 order = 0;
	for (size_t i = 0; i < count; ++i)
	{
		const Feel::sound_given& G = sounds[i];
		if (!G.plain)
			continue; // turn 0: if it comes all the same, it and what follows is judged then

		Feel::sound_facts& F = *G.facts;
		const Feel::sound_facts* same_pair = 0;
		if (G.who)
		{
			unsigned& seen = memo[(size_t(G.who) >> 4) % memo_size];
			for (unsigned at = seen; at && !same_pair; at = sounds[at - 1].facts->before)
				if (sounds[at - 1].who == G.who)
					same_pair = sounds[at - 1].facts;
			F.before = seen;
			seen = unsigned(i + 1);
		}
		if (same_pair)
		{
			F.who = same_pair->who;
			for (int n = 0; n < 3; ++n)
				F.p[n] = same_pair->p[n];
			for (int n = 0; n < 8; ++n)
				F.v[n] = same_pair->v[n];
			F.stamp = same_pair->stamp;
			F.state = (same_pair->state & heard_kept) | heard_repeated;
			F.answer_asked = same_pair->answer_asked;
			F.answer_until = same_pair->answer_until;
			F.source_vertex = same_pair->source_vertex;
			F.source_at = same_pair->source_at;
		}
		else
			facts(G.who, F, 0);
		F.order = order++;
		F.turn = turn;
		F.type = G.type;
		F.power = G.power;
		if (G.voice)
			F.state |= heard_spoken;
		if (!decides)
			continue;
		if (decide(G.who, G.voice, threshold, last_sound_time, F))
			F.state |= heard_decided;
		else
		{
			F.state |= heard_waits;
			decides = !!(F.state & heard_measured); // else the state the next one starts from is not known
			if (!decides)
				continue;
		}
		threshold = F.threshold;
		last_sound_time = Device.dwTimeGlobal;
	}
}

// False: nothing was done
bool CSoundMemoryManager::commit(const CObject* object, const CSound_UserDataPtr& user_data, const Fvector& position,
                                 const Feel::sound_facts& F)
{
	const unsigned state = F.state;
	const CEntityAlive* const who = static_cast<const CEntityAlive*>(F.p[1]);
	// The visual memory belongs to the group: others may have pushed somebody out since
	if ((state & heard_seen) && !m_object->memory().visual().visible_now(who))
		return (false);

	if (state & (heard_remember | heard_given | heard_note))
	{
		heard_enemy answer;
		answer.store = !!(state & heard_remember);
		answer.given = !!(state & heard_given);
		answer.between = !!(state & heard_between);
		answer.note = !!(state & heard_note);
		answer.note_id = !!(state & heard_note_id);
		answer.cache.result = !!(state & heard_enemy_yes);
		answer.cache.asked = F.answer_asked;
		answer.cache.check_time = F.answer_until;
		if (!m_object->memory().enemy().take_judged(who->ID(), answer, F.now))
			return (false);
	}

	if (state & heard_told)
	{
		user_data->accept(m_visitor);
		++hearing_scripts::count().voices;
	}

	m_object->sound_callback_known(!!F.p[0], object, F.type, position, F.power);
	if (!(state & (heard_hit | heard_store)))
	{
		if (F.loud < F.threshold)
			++hearing_scripts::count().quiet;
		m_sound_threshold = F.threshold;
		m_last_sound_time = Device.dwTimeGlobal;
		return (true);
	}

	if (m_run.turn != F.now)
		read_self(F.now);

	SObjectParams source;
	source.m_level_vertex_id = F.source_vertex;
	source.m_position = F.source_at;
	if (state & heard_hit)
		m_object->memory().hit().store_heard(who, source, m_run.self, m_run.mask);
	if (state & heard_store)
	{
		if (!object)
		{
			source.m_level_vertex_id = u32(-1);
			source.m_position = position;
		}
		store_heard(static_cast<const CGameObject*>(F.p[0]), source, F.type, F.loud);
	}

	m_sound_threshold = F.threshold;
	m_last_sound_time = Device.dwTimeGlobal;
	VERIFY(_valid(m_sound_threshold));
	return (true);
}

// The end of add_heard, with everything it reads for that already known
void CSoundMemoryManager::store_heard(const CGameObject* object, const SObjectParams& object_params, int sound_type,
                                      float sound_power)
{
	xr_vector<CSoundObject>::iterator J = find_remembered(m_sounds->begin(), m_sounds->end(), object, object_id(object));
	if (m_sounds->end() != J)
	{
		(*J).fill_known(object, object_params, m_run.self, (*J).m_squad_mask.get() | m_run.mask);
		(*J).m_sound_type = ESoundTypes(sound_type);
		(*J).m_power = sound_power;
		return;
	}

	CSoundObject sound_object;
	sound_object.fill_known(object, object_params, m_run.self, m_run.mask);
	sound_object.m_sound_type = ESoundTypes(sound_type);
	sound_object.m_power = sound_power;
	add(sound_object);
}

// The listener has had this sound: the next judgement counts when it was made from the state the listener is in now
void CSoundMemoryManager::step(const Feel::sound_facts& F)
{
	const bool foreseen = (F.turn == F.now) && (F.order == m_run.next) && (F.state & heard_measured) &&
		(m_sound_threshold == F.threshold) && (m_last_sound_time == Device.dwTimeGlobal);
	m_run.next = foreseen ? m_run.next + 1 : u32(-1);
}

bool CSoundMemoryManager::take(const CObject* object, int sound_type, const CSound_UserDataPtr& user_data,
                               const Fvector& position, float sound_power, const Feel::sound_facts& F)
{
	if ((F.turn != F.now) || (F.order != m_run.next) || !(F.state & heard_decided) || (F.who != object) ||
		(F.type != sound_type) || (F.power != sound_power) || (!!(F.state & heard_spoken) != !!user_data))
		return (false);

	if (!commit(object, user_data, position, F))
		return (false);

	++m_run.next;
	hearing_scripts::counts& count = hearing_scripts::count();
	++count.sounds;
	++count.ready;
	if (F.state & heard_repeated)
		++count.repeated;
	return (true);
}

// Nothing is written that lasts, when
//   * the sound stays below the lowest threshold there is, and
//   * the threshold is at its lowest before the next sound with or without this one: it falls by m_self_sound_factor with
//     every sound, and nothing in this frame can have raised it above "most", and
//   * the scripts would throw the stored sound away. Their filter is asked now, not when the callbacks run: a difference
bool CSoundMemoryManager::misses(const CObject* who, int sound_type, float sound_power, float loudest) const
{
	if (!m_stalker || !m_sounds)
		return (false);

	// First, because in a fight four of five sounds end here
	if (!(loudness(sound_type, sound_power) < m_min_sound_threshold))
		return (false);

	const float factors[] = {m_weapon_factor, m_item_factor, m_npc_factor, m_anomaly_factor, m_world_factor};
	float most = loudest;
	for (float factor : factors)
	{
		if (!(factor >= 0.f))
			return (false);
		most *= _max(factor, 1.f);
	}
	most = _max(most, m_sound_threshold);

	return (
		(m_self_sound_factor >= 0.f) && (m_self_sound_factor <= 1.f) &&
		(m_decrease_factor > 0.f) && (m_decrease_factor <= 1.f) && m_sound_decrease_quant &&
		(m_self_sound_factor * most <= m_min_sound_threshold) &&
		(!who || m_object->sound_unwanted(sound_type, !!m_object->memory().enemy().selected()))
	);
}

bool CSoundMemoryManager::heard(CObject* object, int sound_type, CSound_UserDataPtr user_data, const Fvector& position,
                                float sound_power, const Feel::sound_facts& F)
{
	if (!F.now) // mt_hearing 1
	{
		heard_in_full(object, sound_type, user_data, position, sound_power, F);
		return (true);
	}

	hearing_scripts::counts& count = hearing_scripts::count();
	++count.sounds;
	if (F.state & heard_repeated)
		++count.repeated;

	const bool in_step = (F.turn == F.now) && (F.order == m_run.next);
	const auto reason = [](unsigned state) { return (state >> heard_reason_shift) & 7; };
	unsigned why = hearing_scripts::why_no_facts;
	if (F.who == object)
	{
		if (in_step && (F.state & heard_refused) && (reason(F.state) != hearing_scripts::why_waits))
			why = reason(F.state);
		else
		{
			Feel::sound_facts live = F;
			live.state &= heard_has_relation;
			live.type = sound_type;
			live.power = sound_power;
			if (!decide(object, user_data ? &*user_data : 0, m_sound_threshold, m_last_sound_time, live))
				why = reason(live.state);
			else if (commit(object, user_data, position, live))
			{
				++count.live;
				if (F.turn == F.now)
					++count.late;
				step(F);
				return (false);
			}
			else
				why = (live.state & heard_seen) ? hearing_scripts::why_unseen : hearing_scripts::why_note;
		}
	}

	++count.in_full;
	++count.why[why];
	const u32 scripts = hearing_scripts::ran();
	const u32 relations = relation_cache::changes();
	const u32 answers = enemy_zones::serial().load(std::memory_order_relaxed);
	if (F.who != object)
		++hearing_scripts::ran();
	heard_in_full(object, sound_type, user_data, position, sound_power, F);
	step(F);
	if ((scripts == hearing_scripts::ran()) && (relations == relation_cache::changes()) &&
		(answers == enemy_zones::serial().load(std::memory_order_relaxed)))
		return (false);
	++count.doubted;
	if (scripts != hearing_scripts::ran())
		++count.by_script;
	else if (relations != relation_cache::changes())
		++count.by_relation;
	else
		++count.by_answers;
	return (true);
}
// mt_hearing: end

struct CRemoveOfflinePredicate
{
	bool operator()(const CSoundObject& object) const
	{
		if (!object.m_object)
			return (false);

		return (!!object.m_object->H_Parent());
	}
};

void CSoundMemoryManager::update()
{
	START_PROFILE("Memory Manager/sounds::update", PROF_CAT(AI))
		clear_delayed_objects();

		if (m_sounds)
		    m_sounds->erase(
			    std::remove_if(
				    m_sounds->begin(),
				    m_sounds->end(),
				    CRemoveOfflinePredicate()
			    ),
			    m_sounds->end()
		    );

#ifdef USE_SELECTED_SOUND
	xr_delete					(m_selected_sound);
	u32							priority = u32(-1);
	xr_vector<CSoundObject>::const_iterator	I = m_sounds->begin();
	xr_vector<CSoundObject>::const_iterator	E = m_sounds->end();
	for ( ; I != E; ++I) {
		u32						cur_priority = this->priority(*I);
		if (cur_priority < priority) {
			m_selected_sound	= xr_new<CSoundObject>(*I);
			priority			= cur_priority;
		}
	}
#endif

	STOP_PROFILE
}

struct CSoundObjectPredicate
{
	const CObject* m_object;

	CSoundObjectPredicate(const CObject* object) :
		m_object(object)
	{
	}

	bool operator()(const MemorySpace::CSoundObject& sound_object) const
	{
		if (!m_object)
			return (!sound_object.m_object);

		if (!sound_object.m_object)
			return (false);

		return (m_object->ID() == sound_object.m_object->ID());
	}
};

void CSoundMemoryManager::remove_links(CObject* object)
{
	if (m_sounds)
	{
		SOUNDS::iterator I = std::find_if(m_sounds->begin(), m_sounds->end(), CSoundObjectPredicate(object));
		if (I != m_sounds->end())
			m_sounds->erase(I);
	}

#ifdef USE_SELECTED_SOUND
	if (!m_selected_sound)
		return;
	
	if (!m_selected_sound->m_object)
		return;
	
	if (m_selected_sound->m_object->ID() != object->ID())
		return;

	xr_delete				(m_selected_sound);
#endif
}

void CSoundMemoryManager::save(NET_Packet& packet) const
{
	if (!m_object->g_Alive())
		return;

	packet.w_u8((u8)objects().size());

	SOUNDS::const_iterator I = objects().begin();
	SOUNDS::const_iterator E = objects().end();
	for (; I != E; ++I)
	{
		packet.w_id((*I).m_object ? (*I).m_object->ID() : ALife::_OBJECT_ID(-1));
		// object params
		packet.w_u32((*I).m_object_params.m_level_vertex_id);
		packet.w_vec3((*I).m_object_params.m_position);
#ifdef USE_ORIENTATION
		packet.w_float			((*I).m_object_params.m_orientation.yaw);
		packet.w_float			((*I).m_object_params.m_orientation.pitch);
		packet.w_float			((*I).m_object_params.m_orientation.roll);
#endif // USE_ORIENTATION
		// self params
		packet.w_u32((*I).m_self_params.m_level_vertex_id);
		packet.w_vec3((*I).m_self_params.m_position);
#ifdef USE_ORIENTATION
		packet.w_float			((*I).m_self_params.m_orientation.yaw);
		packet.w_float			((*I).m_self_params.m_orientation.pitch);
		packet.w_float			((*I).m_self_params.m_orientation.roll);
#endif // USE_ORIENTATION
#ifdef USE_LEVEL_TIME
		packet.w_u32((Device.dwTimeGlobal > (*I).m_level_time) ? (Device.dwTimeGlobal - (*I).m_level_time) : 0);
#endif // USE_LAST_LEVEL_TIME
#ifdef USE_LEVEL_TIME
		packet.w_u32((Device.dwTimeGlobal > (*I).m_level_time) ? (Device.dwTimeGlobal - (*I).m_last_level_time) : 0);
#endif // USE_LAST_LEVEL_TIME
#ifdef USE_FIRST_LEVEL_TIME
		packet.w_u32			((Device.dwTimeGlobal >= (*I).m_level_time) ? (Device.dwTimeGlobal - (*I).m_first_level_time) : 0);
#endif // USE_FIRST_LEVEL_TIME
		packet.w_u32((*I).m_sound_type);
		packet.w_float((*I).m_power);
	}
}

void CSoundMemoryManager::load(IReader& packet)
{
	if (!m_object->g_Alive())
		return;

	typedef CClientSpawnManager::CALLBACK_TYPE CALLBACK_TYPE;
	CALLBACK_TYPE callback;
	callback.bind(&m_object->memory(), &CMemoryManager::on_requested_spawn);

	int count = packet.r_u8();
	for (int i = 0; i < count; ++i)
	{
		CDelayedSoundObject delayed_object;
		delayed_object.m_object_id = packet.r_wide_id();

		CSoundObject& object = delayed_object.m_sound_object;
		if (delayed_object.m_object_id != ALife::_OBJECT_ID(-1))
			object.m_object = smart_cast<CGameObject*>(Level().Objects.net_Find(delayed_object.m_object_id));
		else
			object.m_object = 0;

		// object params
		object.m_object_params.m_level_vertex_id = packet.r_u32();
		packet.r_fvector3(object.m_object_params.m_position);
#ifdef USE_ORIENTATION
		packet.r_float				(object.m_object_params.m_orientation.yaw);
		packet.r_float				(object.m_object_params.m_orientation.pitch);
		packet.r_float				(object.m_object_params.m_orientation.roll);
#endif
		// self params
		object.m_self_params.m_level_vertex_id = packet.r_u32();
		packet.r_fvector3(object.m_self_params.m_position);
#ifdef USE_ORIENTATION
		packet.r_float				(object.m_self_params.m_orientation.yaw);
		packet.r_float				(object.m_self_params.m_orientation.pitch);
		packet.r_float				(object.m_self_params.m_orientation.roll);
#endif
#ifdef USE_LEVEL_TIME
		VERIFY(Device.dwTimeGlobal >= object.m_level_time);
		object.m_level_time = Device.dwTimeGlobal - packet.r_u32();
		if (object.m_level_time > Device.dwTimeGlobal)
			object.m_level_time = Device.dwTimeGlobal;
#endif // USE_LEVEL_TIME
#ifdef USE_LAST_LEVEL_TIME
		VERIFY(Device.dwTimeGlobal >= object.m_last_level_time);
		object.m_last_level_time = Device.dwTimeGlobal - packet.r_u32();
		if (object.m_last_level_time > Device.dwTimeGlobal)
			object.m_last_level_time = Device.dwTimeGlobal;
#endif // USE_LAST_LEVEL_TIME
#ifdef USE_FIRST_LEVEL_TIME
		VERIFY						(Device.dwTimeGlobal >= (*I).m_first_level_time);
		object.m_first_level_time	= packet.r_u32();
		object.m_first_level_time	+= Device.dwTimeGlobal;
#endif // USE_FIRST_LEVEL_TIME
		object.m_sound_type = (ESoundTypes)packet.r_u32();
		object.m_power = packet.r_float();

		if (object.m_object || (delayed_object.m_object_id == ALife::_OBJECT_ID(-1)))
		{
			add(object, true);
			continue;
		}

		m_delayed_objects.push_back(delayed_object);

		const CClientSpawnManager::CSpawnCallback* spawn_callback = Level().client_spawn_manager().callback(
			delayed_object.m_object_id,
			m_object->ID());
		if (!spawn_callback || !spawn_callback->m_object_callback)
			if (!g_dedicated_server)
				Level().client_spawn_manager().add(delayed_object.m_object_id, m_object->ID(), callback);
#ifdef DEBUG
		else {
			if (spawn_callback && spawn_callback->m_object_callback) {
				VERIFY				(spawn_callback->m_object_callback == callback);
			}
		}
#endif // DEBUG
	}
}

void CSoundMemoryManager::clear_delayed_objects()
{
	if (m_delayed_objects.empty())
		return;

	CClientSpawnManager& manager = Level().client_spawn_manager();
	DELAYED_SOUND_OBJECTS::const_iterator I = m_delayed_objects.begin();
	DELAYED_SOUND_OBJECTS::const_iterator E = m_delayed_objects.end();
	for (; I != E; ++I)
		if (manager.callback((*I).m_object_id, m_object->ID()))
			manager.remove((*I).m_object_id, m_object->ID());

	m_delayed_objects.clear();
}

void CSoundMemoryManager::on_requested_spawn(CObject* object)
{
	DELAYED_SOUND_OBJECTS::iterator I = m_delayed_objects.begin();
	DELAYED_SOUND_OBJECTS::iterator E = m_delayed_objects.end();
	for (; I != E; ++I)
	{
		if ((*I).m_object_id != object->ID())
			continue;

		if (m_object->g_Alive())
		{
			(*I).m_sound_object.m_object = smart_cast<CGameObject*>(object);
			VERIFY((*I).m_sound_object.m_object);
			add((*I).m_sound_object, true);
		}

		m_delayed_objects.erase(I);
		return;
	}
}
