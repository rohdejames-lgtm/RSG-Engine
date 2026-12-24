////////////////////////////////////////////////////////////////////////////
//	Module 		: sound_memory_manager.h
//	Created 	: 02.10.2001
//  Modified 	: 19.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Sound memory manager
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "memory_space.h"

#ifdef DEBUG
#	define USE_SELECTED_SOUND
#endif

namespace MemorySpace
{
	struct CSoundObject;
};

enum ESoundTypes;

class CCustomMonster;
class CAI_Stalker;

namespace Feel
{
	struct sound_facts;
	struct sound_given;
}

class CSoundMemoryManager
{
public:
	typedef MemorySpace::CSoundObject CSoundObject;
	typedef xr_vector<CSoundObject> SOUNDS;
	typedef xr_map<ESoundTypes, u32> PRIORITIES;

private:
	struct CDelayedSoundObject
	{
		ALife::_OBJECT_ID m_object_id;
		CSoundObject m_sound_object;
	};

private:
	typedef xr_vector<CDelayedSoundObject> DELAYED_SOUND_OBJECTS;

private:
	CCustomMonster* m_object;
	CAI_Stalker* m_stalker;
	CSound_UserDataVisitor* m_visitor;
	DELAYED_SOUND_OBJECTS m_delayed_objects;

private:
	SOUNDS* m_sounds;
	PRIORITIES m_priorities;
	u32 m_max_sound_count;

private:
	u32 m_last_sound_time;
	u32 m_sound_decrease_quant;
	float m_decrease_factor;
	float m_min_sound_threshold;
	float m_sound_threshold;
	float m_self_sound_factor;

private:
	float m_weapon_factor;
	float m_item_factor;
	float m_npc_factor;
	float m_anomaly_factor;
	float m_world_factor;

private:
#ifdef USE_SELECTED_SOUND
	CSoundObject				*m_selected_sound;
#endif

private:
	// mt_hearing 2, about this frame
	struct heard_run
	{
		u32 next = 0; // the sound whose judgement is made from the state the listener is in now
		u32 turn = 0; // the two below are read again in another turn
		MemorySpace::SObjectParams self;
		MemorySpace::squad_mask_type mask = 0;
	};
	heard_run m_run;

	float faded_threshold(float threshold, u32 last_sound_time) const;
	float loudness(int sound_type, float sound_power) const;
	bool decide(const CObject* object, CSound_UserData* voice, float threshold, u32 last_sound_time,
	            Feel::sound_facts& facts) const;
	bool commit(const CObject* object, const CSound_UserDataPtr& user_data, const Fvector& position,
	            const Feel::sound_facts& facts);
	void step(const Feel::sound_facts& facts);
	void read_self(u32 turn);
	void heard_in_full(CObject* who, int eType, CSound_UserDataPtr user_data, const Fvector& Position, float power,
	                   const Feel::sound_facts& facts);
	void store_heard(const CGameObject* object, const MemorySpace::SObjectParams& object_params, int sound_type,
	                 float sound_power);

private:
	IC void update_sound_threshold();
	IC u32 priority(const CSoundObject& sound) const;
	void add(const CSoundObject& sound_object, bool check_for_existance = false);
	void add(const CObject* object, int sound_type, const Fvector& position, float sound_power);
	void add_heard(const CObject* object, int sound_type, const Fvector& position, float sound_power,
	               const Feel::sound_facts& facts);

protected:
	IC void priority(const ESoundTypes& sound_type, u32 priority);

public:
	IC CSoundMemoryManager(CCustomMonster* object, CAI_Stalker* stalker, CSound_UserDataVisitor* visitor);
	virtual ~CSoundMemoryManager();
	virtual void Load(LPCSTR section);
	virtual void reinit();
	virtual void reload(LPCSTR section);
	virtual void feel_sound_new(CObject* who, int eType, CSound_UserDataPtr user_data, const Fvector& Position,
	                            float power);
	// mt_hearing. facts: what can be said about a sound of "who" without changing anything, any thread.
	// heard: feel_sound_new with these facts. heard_relation: tfGetRelationType(who), taken from the facts while
	// everything it was worked out from is as it was
	void facts(const CObject* who, Feel::sound_facts& facts, const Feel::sound_facts* same_pair) const;
	// heard, false: nothing changed that others judge by (Feel::Sound::feel_sound_judged)
	// judge: mt_hearing 2, Feel::Sound::feel_sound_judge
	bool heard(CObject* who, int eType, CSound_UserDataPtr user_data, const Fvector& Position, float power,
	           const Feel::sound_facts& facts);
	void judge(const Feel::sound_given* sounds, size_t count, u32 turn);
	// Feel::Sound::feel_sound_take, feel_sound_misses
	bool take(const CObject* who, int eType, const CSound_UserDataPtr& user_data, const Fvector& Position, float power,
	          const Feel::sound_facts& facts);
	bool misses(const CObject* who, int eType, float power, float loudest) const;
	ALife::ERelationType heard_relation(const Feel::sound_facts& facts, const CEntityAlive* who) const;
	virtual void update();
	void remove_links(CObject* object);

public:
	void enable(const CObject* object, bool enable);

public:
	IC const SOUNDS& objects() const;
#ifdef USE_SELECTED_SOUND
	IC		const CSoundObject	*sound					() const;
#endif
	IC void set_squad_objects(SOUNDS* squad_objects);

public:
	IC void set_threshold(float threshold);
	IC void restore_threshold();
	IC void set_min_threshold(float threshold);
	IC void set_factor(int sound_type, float factor);
	IC float threshold() const;

public:
	void save(NET_Packet& packet) const;
	void load(IReader& packet);
	void on_requested_spawn(CObject* object);

private:
	void clear_delayed_objects();
};

#include "sound_memory_manager_inline.h"
