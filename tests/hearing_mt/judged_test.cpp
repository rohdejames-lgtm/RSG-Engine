// mt_hearing 0 against 1 and 2 with the engine's own functions (cut out by run.sh): CSoundMemoryManager::feel_sound_new and add
// against facts on 1 to 8 threads, heard and add_heard; CHitMemoryManager::add against add_heard; CEnemyManager::useful
// with and without the relation of the facts. Two copies of one invented world hear the same sounds for many frames.
// Whatever stands for a script (enemy callback, hit callback, voice data, visibility) changes ranks, reputations,
// communities, relations, teams, owners and lives in the middle of a frame, by its own call count, so facts worked out
// before must be noticed as stale. After every frame all worlds and the lists of script calls must be equal.
// Voices go through the engine's own stalker_sound_data_visitor.cpp; the visual memory of a group is a short list, so one
// listener can push out what another one sees.
// Put together on purpose (stage_voice): a voice pushes the source of a loud sound out of the group's memory just before the
// listener that sees it is asked: with the same sound, with a sound before, or with the sound of another one of the group.
// mt_hearing 3: as 2, without the sounds a listener does not need (CSoundMemoryManager::misses). Compared by what lasts.
// mt_hearing 2: judge on 1 to 8 threads, then heard in the old order. In half of the games the enemy callback keeps the
// deal of enemy_answer_zones.h (zones, or enemy_answers_quiet): there most judgements must stand until they are used.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)

typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8; typedef int16_t s16; typedef uint64_t u64; typedef const char* LPCSTR;
#include "wide_id.h"
const u32 first_id = 65536; // no id of the test fits into 16 bits; the one at place i of the world has first_id + i
static int num(xr_object_id id) { return int(u32(id)); }
#define IC inline
#define PROF_EVENT(...)
#define PROF_CAT(x)
#define VERIFY(x)
#define VERIFY2(x, y)
#define MASTER_GOLD
#define SILENCE
#define USE_LEVEL_TIME
#define USE_LAST_LEVEL_TIME
template <typename T> using xr_vector = std::vector<T>;
template <typename K, typename V> using xr_unordered_flat_map = std::unordered_map<K, V>;
template <typename T> static T _max(T a, T b) { return a > b ? a : b; }
template <typename T> static T _sqr(T a) { return a * a; }
static bool _valid(float) { return true; }
static bool fis_zero(float v) { return std::fabs(v) < 0.0000001f; }
#define smart_cast dynamic_cast

struct Fvector
{
	float x, y, z;
	Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	float distance_to(const Fvector& o) const { return std::sqrt((x-o.x)*(x-o.x) + (y-o.y)*(y-o.y) + (z-o.z)*(z-o.z)); }
};
struct Fmatrix { void transform_dir(Fvector& to, const Fvector& from) const { to = from; } };

namespace ALife
{
	enum ERelationType { eRelationTypeFriend = 0, eRelationTypeNeutral, eRelationTypeEnemy, eRelationTypeWorstEnemy, eRelationTypeDummy = -1 };
	typedef xr_object_id _OBJECT_ID;
}
enum ESoundTypes
{
	SOUND_TYPE_WEAPON = 0x80000000, SOUND_TYPE_ITEM = 0x40000000, SOUND_TYPE_MONSTER = 0x20000000,
	SOUND_TYPE_ANOMALY = 0x10000000, SOUND_TYPE_WORLD = 0x08000000,
	SOUND_TYPE_SHOOTING = 0x00200000, SOUND_TYPE_BULLET_HIT = 0x00100000, SOUND_TYPE_EMPTY_CLICKING = 0x00400000,
	SOUND_TYPE_STEP_BIT = 0x00010000,
	SOUND_TYPE_WEAPON_SHOOTING = SOUND_TYPE_WEAPON | SOUND_TYPE_SHOOTING,
	SOUND_TYPE_WEAPON_BULLET_HIT = SOUND_TYPE_WEAPON | SOUND_TYPE_BULLET_HIT,
	SOUND_TYPE_WEAPON_EMPTY_CLICKING = SOUND_TYPE_WEAPON | SOUND_TYPE_EMPTY_CLICKING,
	SOUND_TYPE_STEP = SOUND_TYPE_MONSTER | SOUND_TYPE_STEP_BIT,
};
enum { eMentalStateDanger = 2 };
enum { STYPE_VISIBLEFORAI = 4 };
namespace GameObject { enum ECallbackType { eHit, eSound }; }

#include "relation_cache.h"
#include "find_remembered.h"
#include "heard_answer.h"
#include "hearing_judge.h"
#include "hearing_scripts.h"
template <typename T, typename... A> static T* xr_new(A&&... a) { return new T(static_cast<A&&>(a)...); }
template <typename T> static void xr_delete(T*& p) { delete p; p = nullptr; }
#include "enemy_answer_zones.h"
#include "lua_stub.h"
template <typename... A> static void Msg(const char*, A...) {}
namespace luabind { template <typename T> struct functor { void (*f)(); void operator()() const { f(); } }; }

class CObject; class CGameObject; class CEntityAlive; class CCustomMonster; class CAI_Stalker; class CInventoryOwner;
struct CSound_UserData;
namespace Feel
{
	struct sound_facts
	{
		const CObject* who; const void* p[3]; int v[8]; unsigned state; unsigned stamp;
		unsigned order = 0, before = 0, turn = 0, now = 0; int type = 0; float power = 0, loud = 0, threshold = 0;
		unsigned answer_asked = 0, answer_until = 0, source_vertex = 0; Fvector source_at{0, 0, 0};
		sound_facts() : who(0), state(0), stamp(0) { p[0] = p[1] = p[2] = 0; for (int& i : v) i = 0; }
	};
	struct sound_given { const CObject* who; int type; float power; bool plain; struct ::CSound_UserData* voice; sound_facts* facts; };
}

// ----------------------------------------------------------------------------------------------------------------------
// The world. Everything a "script" may change is in here, twice.
struct world;
static world* W; // the one in use
struct { u32 dwTimeGlobal; float fTimeDelta; u32 dwFrame; } Device;

struct trace_line { int kind, a, b, c; bool operator==(const trace_line& o) const { return kind == o.kind && a == o.a && b == o.b && c == o.c; } };

struct CStalkerSoundData;
struct CSound_UserDataVisitor { virtual ~CSound_UserDataVisitor() {} virtual void visit(CStalkerSoundData*) {} };
struct CSound_UserData { virtual ~CSound_UserData() {} virtual void accept(CSound_UserDataVisitor*) = 0; };
typedef CSound_UserData* CSound_UserDataPtr;
struct CStalkerSoundData : CSound_UserData
{
	CAI_Stalker* m_object = nullptr;
	CAI_Stalker& object() const { return *m_object; }
	void accept(CSound_UserDataVisitor* visitor) override;
};
struct CStalkerSoundDataVisitor : CSound_UserDataVisitor
{
	CAI_Stalker* m_object = nullptr;
	CAI_Stalker& object() const { return *m_object; }
	void visit(CStalkerSoundData* data) override;
};
#include "voice_types.h"

struct script_object { int id; bool CheckObjectVisibility(script_object*) { return true; } };
typedef script_object CScriptGameObject;
struct callback_stub
{
	bool set; int owner;
	explicit operator bool() const { return set; }
	void operator()(script_object*, float amount, const Fvector& dir, script_object* who, s16 element) const;
};

class CObject
{
public:
	xr_object_id id; CObject* parent = nullptr; bool destroy = false;
	Fvector position{0, 0, 0};
	virtual ~CObject() {}
	xr_object_id ID() const { return id; }
	CObject* H_Parent() const { return parent; }
	bool getDestroy() const { return destroy; }
	const Fvector& Position() const { return position; }
};
struct ai_location_stub { u32 vertex; u32 level_vertex_id() const { return vertex; } };
class CGameObject : public CObject
{
public:
	mutable script_object lua{0};
	ai_location_stub location{0};
	bool has_hit_callback = false, has_sound_callback = false;
	script_object* lua_game_object() const { lua.id = id; return &lua; }
	const ai_location_stub& ai_location() const { return location; }
	void Center(Fvector& C) const { C = position; C.y += 1.f; }
	callback_stub callback(GameObject::ECallbackType type) const { return callback_stub{type == GameObject::eHit ? has_hit_callback : has_sound_callback, id}; }
	Fmatrix XFORM() const { return Fmatrix(); }
};
class CBaseMonster;
struct spatial_stub { struct { u32 type; } spatial; };
class CEntityAlive : public CGameObject
{
public:
	bool alive = true; int team = 0; bool base_monster = false; bool human = false; u32 m_enemy_answers = 0;
	spatial_stub spatial_data{{STYPE_VISIBLEFORAI}}; spatial_stub* SpatialComponent = &spatial_data;
	bool g_Alive() const { return alive; }
	int g_Team() const { return team; }
	bool human_being() const { return human; }
	CBaseMonster* cast_base_monster() { return base_monster ? reinterpret_cast<CBaseMonster*>(this) : nullptr; }
	virtual ALife::ERelationType tfGetRelationType(const CEntityAlive* other) const;
	virtual bool is_relation_enemy(const CEntityAlive* other) const
	{
		const ALife::ERelationType relation = tfGetRelationType(other);
		return ((relation == ALife::eRelationTypeEnemy) || (relation == ALife::eRelationTypeWorstEnemy));
	}
};
class CInventoryOwner
{
public:
	int rank = 0, reputation = 0, community = 0;
	virtual ~CInventoryOwner() {}
	int Rank() const { return rank; }
	int Reputation() const { return reputation; }
	int Community() const { return community; }
};
struct CHARACTER_COMMUNITY { static int relation(int from, int to); };
class CActor : public CEntityAlive, public CInventoryOwner {};

namespace MemorySpace
{
	typedef u64 squad_mask_type;
	template <typename T> struct flags_stub { T v; T get() const { return v; } void assign(T n) { v = n; } void one() { v = T(-1); } };
	struct SObjectParams { u32 m_level_vertex_id; Fvector m_position; };
	template <typename T> struct CObjectParams : SObjectParams
	{
		void fill(const T* o)
		{
			m_level_vertex_id = o ? o->ai_location().level_vertex_id() : u32(-1);
			if (o) { o->Center(m_position); m_position.set(o->Position().x, m_position.y, o->Position().z); }
			else m_position.set(0, 0, 0);
		}
	};
	template <typename T> struct CMemoryObject
	{
		u32 m_level_time = 0, m_last_level_time = 0; bool m_enabled = true;
		const T* m_object = nullptr; CObjectParams<T> m_object_params{}, m_self_params{}; flags_stub<squad_mask_type> m_squad_mask{squad_mask_type(-1)};
		bool operator==(xr_object_id id) const { return (m_object ? m_object->ID() : xr_object_id::invalid()) == id; }
		void fill(const T* game_object, const T* self, const squad_mask_type& mask)
		{
			m_last_level_time = m_level_time; m_level_time = Device.dwTimeGlobal;
			m_object = game_object; m_object_params.fill(game_object); m_self_params.fill(self); m_squad_mask.assign(mask); m_enabled = true;
		}
		#include "fill_known_part.h"
	};
	struct CHitObject : CMemoryObject<CEntityAlive> { Fvector m_direction{0, 0, 0}; u16 m_bone_index = 0; float m_amount = 0; };
	struct CSoundObject : CMemoryObject<CGameObject>
	{
		ESoundTypes m_sound_type = ESoundTypes(0); float m_power = 0;
		void fill(const CGameObject* game_object, const CGameObject* self, const ESoundTypes sound_type, const float sound_power, const squad_mask_type& mask)
		{
			CMemoryObject<CGameObject>::fill(game_object, self, mask); m_sound_type = sound_type; m_power = sound_power;
		}
	};
	struct CNotYetVisibleObject { const CGameObject* m_object; float m_value; u32 m_update_time; u32 m_prev_time; u32 m_ask_time = 0; };
	template <typename T> struct SLevelTimePredicate
	{
		bool operator()(const CMemoryObject<T>& a, const CMemoryObject<T>& b) const { return a.m_level_time < b.m_level_time; }
	};
}
using namespace MemorySpace;
template <typename T> static xr_object_id object_id(const T* object) { return object ? object->ID() : xr_object_id::invalid(); }

struct cached_useful { u32 check_time = 0; u32 asked = 0; bool result = false; };
struct heard_enemy { bool known = false, store = false, given = false, between = false, note = false, note_id = false; cached_useful cache; };
namespace ai_counters { enum { relation, enemy_script }; struct scope { scope(int) {} }; }
namespace npc_snapshot { static bool use_relation = false; }
namespace ai_compare { static bool enabled = false; }
struct level_graph_stub { bool valid_vertex_id(u32 v) const { return v != 13; } };
struct script_engine_stub { lua_State* state; lua_State* lua() { return state; } };
struct ai_stub { script_engine_stub engine; script_engine_stub& script_engine() { return engine; } level_graph_stub graph; const level_graph_stub* get_level_graph() const { return &graph; } const level_graph_stub& level_graph() const { return graph; } };
static ai_stub& ai() { static ai_stub s; return s; }

class CEnemyManager;
struct enemy_callback_stub { CEnemyManager* owner; bool set; explicit operator bool() const { return set; } bool operator()(script_object* npc, script_object* enemy) const; };
namespace script_workers
{
	static bool enemy_answer(const CCustomMonster*, const CEntityAlive*, bool&) { return false; }
	static void compare_enemy(const CCustomMonster*, const CEntityAlive*, bool) {}
}
class CEnemyManager
{
public:
	mutable xr_unordered_flat_map<xr_object_id, enemy_zones::claim> m_answer_zones;
	u32 m_answer_generation = 0; int m_answer_note = -1;
	mutable const CEntityAlive* m_asking = nullptr; mutable bool m_asking_claimed = false;
	enemy_callback_stub m_useful_callback; bool m_worker_route = false;
	mutable u32 m_note_turn = 0; mutable bool m_note_set = false; mutable xr_object_id m_note_id;
	int zone_answer(const CEntityAlive* object) const;
	// ai_enemy_between: no rules are told in this test
	int between_answer(const enemy_zones::claim& claim, const CEntityAlive* object, bool may_see) const;
	mutable int m_between_expected = enemy_zones::ask;
	bool answer_between(const CEntityAlive* enemy, double memory, double height, double range, double least, int weather);
	int zone_judged(const CEntityAlive* object, ALife::ERelationType relation, heard_enemy& answer) const;
	bool write_note(bool set, xr_object_id id) const;
	void answer_note(lua_State* state_with_table_on_top);
	bool answer_holds(const CEntityAlive* enemy, double true_upto, double false_beyond);
	void answers_reset();
	int useful_judged(const CEntityAlive* object, ALife::ERelationType relation, heard_enemy& answer) const;
	bool take_judged(xr_object_id id, const heard_enemy& answer, u32 turn) const;
	u32 useful_until(const CEntityAlive* object, bool answer) const;
	CCustomMonster* m_object;
	mutable xr_unordered_flat_map<xr_object_id, cached_useful> m_useful_cache;
	float m_ignore_monster_threshold = 1.f, m_max_ignore_distance = 0.f;
	mutable bool m_heard = false;
	mutable const Feel::sound_facts* m_heard_facts = nullptr;
	const CEntityAlive* m_selected = nullptr;
	const CEntityAlive* selected() const { return m_selected; }
	bool useful(const CEntityAlive* object) const;
	bool is_useful(const CEntityAlive* object) const;
	bool is_useful_heard(const CEntityAlive* object, const Feel::sound_facts* facts = 0) const;
	bool ask_script(const CEntityAlive* object) const;
	bool relation_enemy(const CEntityAlive* object) const;
	bool expedient(const CEntityAlive*) const { return false; }
	float evaluate(const CEntityAlive* object) const { return float(object->ID() % 3); }
	void forget_useful(xr_object_id id) { m_useful_cache.erase(id); }
};

class CHitMemoryManager
{
public:
	typedef xr_vector<CHitObject> HITS;
	CCustomMonster* m_object; CAI_Stalker* m_stalker; HITS* m_hits; u32 m_max_hit_count = 3;
	ALife::_OBJECT_ID m_last_hit_object_id = ALife::_OBJECT_ID(-1); u32 m_last_hit_time = 0;
	void store_heard(const CEntityAlive* who, const SObjectParams& who_params, const SObjectParams& self_params, squad_mask_type mask);
	CCustomMonster& object() const { return *m_object; }
	void add(const CEntityAlive* who);
	void add_heard(const CEntityAlive* who, const Feel::sound_facts& facts);
	void add(float amount, const Fvector& local_direction, const CObject* who, s16 element);
};

class CSoundMemoryManager
{
public:
	typedef xr_vector<CSoundObject> SOUNDS;
	CCustomMonster* m_object; CAI_Stalker* m_stalker; CSound_UserDataVisitor* m_visitor = nullptr;
	SOUNDS* m_sounds; u32 m_max_sound_count = 4;
	u32 m_last_sound_time = 0, m_sound_decrease_quant = 225;
	float m_decrease_factor = 0.5f, m_min_sound_threshold = 0.5f, m_sound_threshold = 0.5f, m_self_sound_factor = 0.25f;
	float m_weapon_factor = 1.f, m_item_factor = 0.5f, m_npc_factor = 1.f, m_anomaly_factor = 0.15f, m_world_factor = 0.15f;
	IC void update_sound_threshold();
	void add(const CSoundObject& sound_object, bool check_for_existance = false);
	void add(const CObject* object, int sound_type, const Fvector& position, float sound_power);
	void add_heard(const CObject* object, int sound_type, const Fvector& position, float sound_power, const Feel::sound_facts& facts);
	void feel_sound_new(CObject* who, int eType, CSound_UserDataPtr user_data, const Fvector& Position, float power);
	void facts(const CObject* who, Feel::sound_facts& facts, const Feel::sound_facts* same_pair) const;
	struct heard_run { u32 next = 0, turn = 0; SObjectParams self{}; squad_mask_type mask = 0; } m_run;
	float faded_threshold(float threshold, u32 last_sound_time) const;
	float loudness(int sound_type, float sound_power) const;
	bool decide(const CObject* object, CSound_UserData* voice, float threshold, u32 last_sound_time, Feel::sound_facts& facts) const;
	bool commit(const CObject* object, const CSound_UserDataPtr& user_data, const Fvector& position, const Feel::sound_facts& facts);
	void step(const Feel::sound_facts& facts);
	bool take(const CObject* who, int eType, const CSound_UserDataPtr& user_data, const Fvector& Position, float power, const Feel::sound_facts& facts);
	bool misses(const CObject* who, int eType, float power, float loudest) const;
	void read_self(u32 turn);
	void heard_in_full(CObject* who, int eType, CSound_UserDataPtr user_data, const Fvector& Position, float power, const Feel::sound_facts& facts);
	void store_heard(const CGameObject* object, const SObjectParams& object_params, int sound_type, float sound_power);
	bool heard(CObject* who, int eType, CSound_UserDataPtr user_data, const Fvector& Position, float power, const Feel::sound_facts& facts);
	void judge(const Feel::sound_given* sounds, size_t count, u32 turn);
	ALife::ERelationType heard_relation(const Feel::sound_facts& facts, const CEntityAlive* who) const;
};

struct visual_stub
{
	struct seen_by { xr_object_id id; u64 mask; };
	enum { most = 3 };
	CCustomMonster* owner; std::vector<seen_by>* seen; std::vector<trace_line> log;
	u64 own() const;
	seen_by* find(const CGameObject* o) const { for (seen_by& s : *seen) if (s.id == o->ID()) return &s; return nullptr; }
	seen_by& place(const CGameObject* o)
	{
		if (seen_by* s = find(o)) return *s;
		if (seen->size() >= most) seen->erase(seen->begin());
		seen->push_back({o->ID(), 0});
		return seen->back();
	}
	bool visible_now(const CGameObject* o) const { const seen_by* s = find(o); return s && (s->mask & own()); }
	void add_not_yet_visible_object(const CNotYetVisibleObject& o) { log.push_back({100, o.m_object ? num(o.m_object->ID()) : -1, int(o.m_update_time), int(o.m_prev_time)}); }
	void add_visible_object(const CObject* object, float delta);
	xr_object_id owner_id() const;
};
// The list of dangers; "selected" is chosen in the listener's own update, not when one is added
struct danger_stub
{
	int chosen = 0; std::vector<int> all;
	const int* selected() const { return chosen ? &chosen : nullptr; }
	void add(int danger) { all.push_back(danger); }
};
struct memory_stub
{
	danger_stub m_danger;
	danger_stub& danger() { return m_danger; }
	void make_object_visible_somewhen(const CEntityAlive* enemy, const memory_stub& source)
	{
		m_visual.log.push_back({102, num(enemy->ID()), num(source.m_visual.owner_id()), 0});
		m_visual.place(enemy);
	}
	CSoundMemoryManager m_sound; CHitMemoryManager m_hit; CEnemyManager m_enemy; visual_stub m_visual;
	CSoundMemoryManager& sound() { return m_sound; } CHitMemoryManager& hit() { return m_hit; }
	CEnemyManager& enemy() { return m_enemy; } visual_stub& visual() { return m_visual; }
};
struct saved_sound { xr_object_id id; int type; Fvector position; float power; };
class CCustomMonster : public CEntityAlive
{
public:
	mutable memory_stub mem;
	std::vector<saved_sound> m_saved_sounds;
	bool m_script_skip_zero_hits = false, m_filter = false, m_skip_fights = false;
	bool m_fought = false; // had an enemy when the sounds of the frame were collected
	// CScriptEntity::sound_unwanted with a filter for bullet hits
	bool sound_unwanted(int type, bool fights) const
	{
		if (!callback(GameObject::eSound)) return true;
		return m_filter && ((type & int(SOUND_TYPE_WEAPON_BULLET_HIT)) != int(SOUND_TYPE_WEAPON_BULLET_HIT) || (m_skip_fights && fights));
	}
	memory_stub& memory() const { return mem; }
	virtual bool useful(const CEnemyManager* manager, const CEntityAlive* object) const { return memory().enemy().useful(object); }
	void sound_callback(const CObject* object, int sound_type, const Fvector& position, float sound_power)
	{
		if (!smart_cast<const CGameObject*>(object)) return;
		if (!callback(GameObject::eSound)) return;
		m_saved_sounds.push_back({object->ID(), sound_type, position, sound_power});
	}
	void sound_callback_known(bool game_object, const CObject* object, int sound_type, const Fvector& position, float sound_power)
	{
		if (!game_object) return;
		if (!callback(GameObject::eSound)) return;
		m_saved_sounds.push_back({object->ID(), sound_type, position, sound_power});
	}
	// CCustomMonster::feel_sound_new
	void feel_sound_new(CObject* who, int type, CSound_UserDataPtr user_data, const Fvector& position, float power)
	{
		if (!g_Alive()) return;
		if (getDestroy()) return;
		memory().sound().feel_sound_new(who, type, user_data, position, power);
	}
};
struct member_stub { squad_mask_type mask(const CAI_Stalker* s) const; };
struct agent_enemy_stub { bool useful_enemy(const CEntityAlive* e, const CAI_Stalker*) const { return e->ID() % 11 != 5; } };
struct agent_stub { member_stub m; agent_enemy_stub e; const member_stub& member() const { return m; } const agent_enemy_stub& enemy() const { return e; } };
struct movement_stub { int mental = 0; void set_mental_state(int s) { mental = s; } };
class CAI_Stalker : public CCustomMonster, public CInventoryOwner
{
public:
	mutable movement_stub move; agent_stub agent;
	movement_stub& movement() const { return move; }
	const agent_stub& agent_manager() const { return agent; }
	virtual ALife::ERelationType tfGetRelationType(const CEntityAlive* other) const;
	virtual bool useful(const CEnemyManager* manager, const CEntityAlive* object) const
	{
		if (!agent_manager().enemy().useful_enemy(object, this)) return false;
		return memory().enemy().useful(object);
	}
	// CAI_Stalker::feel_sound_facts, feel_sound_judged
	void feel_sound_facts(const CObject* who, Feel::sound_facts& facts, const Feel::sound_facts* same_pair) const { memory().sound().facts(who, facts, same_pair); }
	bool feel_sound_judged(CObject* who, int type, CSound_UserDataPtr user_data, const Fvector& position, float power, const Feel::sound_facts& facts)
	{
		if (!g_Alive()) return false;
		if (getDestroy()) return false;
		return memory().sound().heard(who, type, user_data, position, power, facts);
	}
	bool feel_sound_take(CObject* who, int type, const CSound_UserDataPtr& user_data, const Fvector& position, float power, const Feel::sound_facts& facts)
	{
		return g_Alive() && !getDestroy() && memory().sound().take(who, type, user_data, position, power, facts);
	}
	CStalkerSoundDataVisitor visitor;
	int kind = 0, kind_seen = 0; lua_table storage; // db.storage[id]
};
void CStalkerSoundData::accept(CSound_UserDataVisitor* visitor) { if (m_object && !m_object->getDestroy()) visitor->visit(this); }
u64 visual_stub::own() const { return u64(1) << (u32(owner->ID()) % 60); }
xr_object_id visual_stub::owner_id() const { return owner->ID(); }
squad_mask_type member_stub::mask(const CAI_Stalker* s) const { return squad_mask_type(1) << (s->ID() % 60); }

enum { communities = 4, ranks = 5 };
struct world
{
	std::vector<CObject*> objects;
	std::vector<CAI_Stalker*> stalkers;
	std::map<std::pair<u32, u32>, int> registry; // personal goodwill
	int community_table[communities][communities];
	std::vector<trace_line> trace;
	xr_vector<CSoundObject> sounds[8]; xr_vector<CHitObject> hits[8]; std::vector<visual_stub::seen_by> seen[8]; // of the groups
	CStalkerSoundData voices[8];
	bool deal = false; // the enemy callback keeps it
	bool quiet = false;
	bool calm = false; // like a fight in the game: nothing but the enemy callback runs
	bool lanes = false; // calm, but with loud sounds; a lane always knows how visible somebody is, so no script runs for that
	lua_State lua;
	u32 zone_world = 0;
	u32 script_calls = 0;
	u32 seed = 0;
	~world() { for (CObject* o : objects) delete o; }
	u32 roll(u32 a, u32 b, u32 c) // a script's own dice: its call count and what it was called with
	{
		u32 h = seed ^ (script_calls * 2654435761u) ^ (a * 40503u) ^ (b * 2246822519u) ^ (c * 3266489917u);
		h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
		return h;
	}
	void script(int kind, int a, int b, int c);
};

int CHARACTER_COMMUNITY::relation(int from, int to) { return W->community_table[from][to]; }
// As RELATION_REGISTRY::GetRelationType: stored goodwill (registry, known by relation_cache::changes), rank and
// reputation through fixed tables, the table between communities
static ALife::ERelationType registry_relation(const CInventoryOwner* from, xr_object_id from_id, const CInventoryOwner* to, xr_object_id to_id)
{
	const auto it = W->registry.find({from_id, to_id});
	const int stored = it == W->registry.end() ? 0 : it->second;
	const int attitude = stored + (from->Reputation() - to->Reputation()) * 3 + ((from->Rank() / 2 == to->Rank() / 2) ? 40 : -20)
		+ CHARACTER_COMMUNITY::relation(from->Community(), to->Community());
	return attitude < -50 ? ALife::eRelationTypeEnemy : (attitude < 60 ? ALife::eRelationTypeNeutral : ALife::eRelationTypeFriend);
}
ALife::ERelationType CEntityAlive::tfGetRelationType(const CEntityAlive* other) const
{
	switch ((u32(id) * 7 + u32(other->id) * 3) % 5)
	{
	case 0: return ALife::eRelationTypeFriend;
	case 1: return ALife::eRelationTypeNeutral;
	case 2: return ALife::eRelationTypeEnemy;
	case 3: return ALife::eRelationTypeWorstEnemy;
	}
	return ALife::eRelationTypeDummy;
}
ALife::ERelationType CAI_Stalker::tfGetRelationType(const CEntityAlive* other) const
{
	const CInventoryOwner* pOtherIO = smart_cast<const CInventoryOwner*>(other);
	ALife::ERelationType relation = ALife::eRelationTypeDummy;
	if (pOtherIO && !(const_cast<CEntityAlive*>(other)->cast_base_monster()))
		relation = registry_relation(static_cast<const CInventoryOwner*>(this), id, pOtherIO, other->id);
	if (ALife::eRelationTypeDummy != relation)
		return relation;
	return CEntityAlive::tfGetRelationType(other);
}

// A script: writes down that it was called, then now and then changes the world
void world::script(int kind, int a, int b, int c)
{
	trace.push_back({kind, a, b, c});
	++script_calls;
	const u32 r = roll(u32(kind), u32(a), u32(b));
	if (r % 3) return;
	CObject* o = objects[(r >> 4) % objects.size()];
	CAI_Stalker* s = stalkers[(r >> 12) % stalkers.size()];
	CEntityAlive* e = smart_cast<CEntityAlive*>(o);
	CInventoryOwner* io = smart_cast<CInventoryOwner*>(o);
	switch ((r >> 20) % 16)
	{
	case 0: s->rank = int((r >> 24) % ranks); break;
	case 1: if (io) io->rank = int((r >> 24) % ranks); break;
	case 2: s->reputation = int((r >> 24) % 40) - 20; break;
	case 3: if (io) io->reputation = int((r >> 24) % 40) - 20; break;
	case 4: s->community = int((r >> 24) % communities); break;
	case 5: if (io) io->community = int((r >> 24) % communities); break;
	case 6: registry[{s->id, o->id}] = int((r >> 24) % 300) - 150; relation_cache::changed(); break;
	case 7: community_table[(r >> 24) % communities][(r >> 26) % communities] = int((r >> 28) % 16) * 20 - 150; break;
	case 8: if (e) e->team = int((r >> 24) % 3); break;
	case 9: if (e && (r >> 24) % 4 == 0) e->alive = !e->alive; break;
	case 10: if (!smart_cast<CEntityAlive*>(o)) o->parent = (r >> 24) % 2 ? s : nullptr; break;
	case 15: s->mem.m_danger.chosen = (r >> 24) % 2 ? int(r >> 25) + 1 : 0; break;
	case 11: s->mem.m_enemy.m_selected = (r >> 24) % 2 ? e : nullptr; if (e && e != s) s->mem.m_enemy.m_useful_cache.erase(e->id); break;
	case 12: o->position = {float(r % 97), 1, float((r >> 8) % 89)}; if (CGameObject* g = smart_cast<CGameObject*>(o)) g->location.vertex = (r >> 9) % 30; break;
	case 13: s->kind = int(r >> 24) % 4; break; // noticed by the look of the next frame
	case 14: if ((r >> 24) % 4 == 0) s->storage.meta = !s->storage.meta; else { s->storage.has = true; s->storage.enemy_id = 7777; } break;
	}
}

#include "voice_part.h"
void callback_stub::operator()(script_object* self, float amount, const Fvector& dir, script_object* who, s16 element) const
{
	if (!set) return;
	CHECK(self->id == owner);
	W->script(2, self->id, who->id, int(amount * 1000) + int(dir.z * 10) + element * 100000);
}
void visual_stub::add_visible_object(const CObject* object, float delta)
{
	log.push_back({101, object->ID(), int(delta * 1000), 0});
	if (object->ID() % 2) place(smart_cast<const CGameObject*>(object)).mask |= own();
	if (object->ID() % 3 == 0 || W->lanes) return; // a lane knew the answer
	++hearing_scripts::ran();
	W->script(3, owner->ID(), object->ID(), 0); // get_visible_value
}
bool CEnemyManager::relation_enemy(const CEntityAlive* object) const { return m_object->is_relation_enemy(object); }
// The look of the frame: what the callback below goes by
static void look()
{
	for (CAI_Stalker* s : W->stalkers)
		if (s->kind_seen != s->kind) { s->kind_seen = s->kind; s->m_enemy_answers = enemy_zones::next_serial(); }
}
bool enemy_callback_stub::operator()(script_object* self, script_object* enemy) const
{
	CAI_Stalker* a = smart_cast<CAI_Stalker*>(W->objects[u32(self->id) - first_id]); CEntityAlive* b = smart_cast<CEntityAlive*>(W->objects[u32(enemy->id) - first_id]);
	CHECK(a && b);
	if (!W->deal)
	{
		const bool answer = W->roll(77, a->id, b->id) % 4 != 0;
		W->script(4, a->id, b->id, answer);
		return answer;
	}
	const float dist = b->Position().distance_to(a->Position());
	const CAI_Stalker* other = smart_cast<CAI_Stalker*>(b);
	const double near_ = 25. + a->kind_seen * 9, far_ = near_ + 30.;
	const bool answer = dist <= near_ || (dist <= far_ && (int(dist * 64) + b->id) % 3 != 0);
	W->trace.push_back({5, num(a->id), num(b->id), answer});
	if (answer) { if (a->tfGetRelationType(b) >= ALife::eRelationTypeEnemy) { a->storage.has = true; a->storage.enemy_id = b->id; } }
	else a->storage.has = false;
	if (other) owner->answer_holds(b, near_, far_);
	return answer;
}
// MSVC takes the float versions for float arguments
using std::exp; using std::log;

#include "sound_part.h"
#include "hit_part.h"
#include "zones_part.h"
#include "enemy_part.h"

// ----------------------------------------------------------------------------------------------------------------------
static world* make_world(u32 seed)
{
	std::mt19937 random(seed);
	world* w = new world;
	w->seed = seed * 977u + 5;
	for (int a = 0; a < communities; ++a)
		for (int b = 0; b < communities; ++b)
			w->community_table[a][b] = a == b ? 100 : int(random() % 16) * 20 - 200;
	w->deal = seed % 2; w->quiet = seed % 4 == 1; w->calm = seed % 8 == 1 || seed % 8 == 3; w->lanes = seed % 16 == 1 || seed % 16 == 3;
	const int groups = 1 + int(random() % 8);
	const int count = 12 + int(random() % 50);
	for (int i = 0; i < count; ++i)
	{
		CObject* o;
		const u32 kind = random() % 20;
		if (kind < 12)
		{
			CAI_Stalker* s = new CAI_Stalker; o = s;
			s->rank = int(random() % ranks); s->reputation = int(random() % 40) - 20; s->community = int(random() % communities);
			s->team = int(random() % 3); s->human = true;
			s->has_hit_callback = random() % 4 != 0; s->has_sound_callback = random() % 5 != 0;
			s->m_script_skip_zero_hits = random() % 2;
			s->alive = random() % 15 != 0;
			memory_stub& m = s->mem;
			m.m_sound.m_object = m.m_hit.m_object = m.m_enemy.m_object = m.m_visual.owner = s;
			m.m_sound.m_stalker = m.m_hit.m_stalker = s;
			const int group = int(random()) & 0xffff;
			m.m_sound.m_sounds = random() % 25 || w->calm ? &w->sounds[group % groups] : nullptr;
			m.m_hit.m_hits = &w->hits[group % groups];
			m.m_visual.seen = &w->seen[group % groups];
			s->visitor.m_object = s; m.m_sound.m_visitor = &s->visitor;
			m.m_danger.chosen = random() % 3 ? 0 : int(random() % 100) + 1;
			s->m_filter = random() % 3 != 0; s->m_skip_fights = random() % 2;
			s->kind = s->kind_seen = int(random() % 4);
			m.m_enemy.m_useful_callback = {&m.m_enemy, random() % 12 != 0};
			m.m_sound.m_max_sound_count = 1 + random() % 5; m.m_hit.m_max_hit_count = 1 + random() % 4;
			if (random() % 6 == 0) { m.m_sound.m_min_sound_threshold = 0.05f; m.m_sound.m_sound_threshold = 0.05f; m.m_sound.m_weapon_factor = 10.f; }
			if (random() % 12 == 0) m.m_sound.m_decrease_factor = random() % 2 ? 0.f : -1.f;
			if (random() % 12 == 0) m.m_sound.m_self_sound_factor = 1.5f;
			if (w->calm) { s->m_script_skip_zero_hits = true; m.m_sound.m_weapon_factor = w->lanes ? 10.f : 1.f; }
			w->stalkers.push_back(s);
		}
		else if (kind < 14) { CEntityAlive* e = new CEntityAlive; o = e; e->base_monster = !w->calm; e->human = w->calm; e->team = int(random() % 3); }
		else if (kind < 15) { CActor* a = new CActor; o = a; a->human = true; a->community = int(random() % communities); a->team = 0; }
		else if (kind < 18 || w->calm) { o = new CGameObject; }
		else o = new CObject;
		o->id = xr_object_id(first_id + u32(i));
		if (CEntityAlive* e = smart_cast<CEntityAlive*>(o)) e->m_enemy_answers = enemy_zones::next_serial();
		o->position = {float(random() % 100), float(random() % 10), float(random() % 100)};
		if (CGameObject* g = smart_cast<CGameObject*>(o)) g->location.vertex = random() % 30;
		if (CEntityAlive* e = smart_cast<CEntityAlive*>(o)) if (random() % 20 == 0) e->spatial_data.spatial.type = 0;
		w->objects.push_back(o);
	}
	if (w->stalkers.empty()) { delete w; return make_world(seed + 100000); }
	for (CObject* o : w->objects)
		if (!smart_cast<CEntityAlive*>(o) && random() % 2) o->parent = w->stalkers[random() % w->stalkers.size()];
	for (CAI_Stalker* s : w->stalkers)
		if (random() % 3 == 0) s->mem.m_enemy.m_selected = smart_cast<CEntityAlive*>(w->objects[random() % w->objects.size()]);
	for (CAI_Stalker* s : w->stalkers)
		if (random() % 2) s->mem.m_visual.place(w->stalkers[random() % w->stalkers.size()]).mask |= s->mem.m_visual.own();
	for (CStalkerSoundData& voice : w->voices)
		if (random() % 6) voice.m_object = w->stalkers[random() % w->stalkers.size()];
	for (int i = 0; i < count * 3; ++i)
		w->registry[{w->stalkers[random() % w->stalkers.size()]->id, first_id + u32(random() % count)}] = int(random() % 300) - 150;
	return w;
}

struct event { u16 dest, who; bool nobody; int type; float power; int user; Fvector position; bool over; };

struct judge_world
{
	typedef ::event event;
	typedef Feel::sound_facts known;
	world* w;
	const void* dest(const event& E) const { return w->objects[E.dest]; }
	const void* who(const event& E) const { return E.nobody ? nullptr : w->objects[E.who]; }
	void facts(const event& E, Feel::sound_facts& F, const Feel::sound_facts* same_pair) const
	{
		F = Feel::sound_facts();
		static_cast<const CAI_Stalker*>(w->objects[E.dest])->feel_sound_facts(E.nobody ? nullptr : w->objects[E.who], F, same_pair);
	}
};
// listen_world of IGame_Level.cpp
struct listen_world
{
	typedef ::event event;
	typedef Feel::sound_facts known;
	typedef Feel::sound_given given;
	typedef CAI_Stalker* listener;
	world* w;
	unsigned turn;
	CAI_Stalker* dest(const event& E) const { return static_cast<CAI_Stalker*>(w->objects[E.dest]); }
	void give(const event& E, Feel::sound_facts& F, Feel::sound_given& G) const
	{
		F = Feel::sound_facts();
		G = {E.nobody ? nullptr : w->objects[E.who], E.type, E.power, !E.over, E.user < 0 ? nullptr : &w->voices[E.user], &F};
	}
	void judge(CAI_Stalker* dest, const Feel::sound_given* sounds, size_t count) const { dest->memory().sound().judge(sounds, count, turn); }
};
struct threads_parallel
{
	template <typename Body> void operator()(size_t jobs, const Body& body) const
	{
		std::vector<std::thread> others;
		for (size_t i = 1; i < jobs; ++i) others.emplace_back([&body, i] { body(i); });
		body(0);
		for (auto& t : others) t.join();
	}
};

// A listener sees its enemy; the memory of its group is full and that enemy is the oldest entry. A voice tells of another enemy,
// which takes the place, then the first enemy is heard, loud: it is unseen now. way 0: the voice comes with the loud
// sound itself, 1: with a sound of the listener before, 2: with a sound of another one of the group before,
// 3: as 0, but the voice tells of somebody the group knows, so nobody goes. In: the worlds before the sounds, all alike.
struct staged { int way = -1; u16 listener = 0, source = 0; };
static staged stage_voice(world* const (&worlds)[4], std::mt19937& random, u32 time, std::vector<event>& events)
{
	staged out;
	W = worlds[0];
	const std::vector<CAI_Stalker*>& all = W->stalkers;
	const auto any = [&](const auto& fits) -> CAI_Stalker*
	{
		const size_t from = random() % all.size();
		for (size_t i = 0; i < all.size(); ++i)
			if (fits(all[(from + i) % all.size()])) return all[(from + i) % all.size()];
		return nullptr;
	};
	const auto fit = [](const CAI_Stalker* s) { return s->alive && s->mem.m_sound.m_sounds; };
	CAI_Stalker* const listener = any(fit);
	if (!listener) return out;
	const auto hostile = [&](const CAI_Stalker* s) { return s != listener && s->alive && listener->is_relation_enemy(s); };
	CAI_Stalker* const source = any([&](CAI_Stalker* s)
		{ return hostile(s) && s->id % 11 != 5 && s->spatial_data.spatial.type && s->location.vertex != 13; });
	CAI_Stalker* const other = any([&](CAI_Stalker* s) { return hostile(s) && s != source; });
	const int way = int(random() % 4);
	CAI_Stalker* const hears = way != 2 ? listener : any([&](CAI_Stalker* s)
		{ return fit(s) && s != listener && s != source && s != other && s->mem.m_visual.seen == listener->mem.m_visual.seen && other && s->is_relation_enemy(other); });
	if (!source || !other || !hears) return out;
	CAI_Stalker* const speaker = any([&](CAI_Stalker* s)
		{ return s->alive && s != listener && s != hears && s != source && s != other && !hears->is_relation_enemy(s); });
	CAI_Stalker* const filler = any([&](CAI_Stalker* s) { return s != source && s != other; });
	CAI_Stalker* const filler2 = way == 3 ? other : any([&](CAI_Stalker* s) { return s != source && s != other && s != filler; });
	if (!speaker || !filler || !filler2) return out;
	const auto place = [](const CObject* o) { return u32(o->id) - first_id; };
	const u32 l = place(listener), s = place(source), o = place(other), h = place(hears), v = place(speaker), f = place(filler), f2 = place(filler2);
	const int voice = int(random() % 8);
	for (world* w : worlds)
	{
		const auto in = [w](u32 i) { return static_cast<CAI_Stalker*>(w->objects[i]); };
		in(l)->mem.m_enemy.m_selected = in(h)->mem.m_enemy.m_selected = nullptr;
		in(v)->mem.m_enemy.m_selected = in(o);
		w->voices[voice].m_object = in(v);
		in(l)->mem.m_sound.m_sound_threshold = in(l)->mem.m_sound.m_min_sound_threshold;
		cached_useful& answer = in(l)->mem.m_enemy.m_useful_cache[in(s)->id];
		answer.check_time = time + 1000; answer.asked = time; answer.result = true;
		visual_stub& visual = in(l)->mem.m_visual;
		*visual.seen = {{in(s)->id, visual.own()}, {in(f)->id, 0}, {in(f2)->id, 0}};
	}
	event loud{};
	loud.dest = u16(l); loud.who = u16(s); loud.type = int(SOUND_TYPE_STEP); loud.power = 8.f; loud.user = way == 0 || way == 3 ? voice : -1;
	events.push_back(loud); // the last one comes first
	if (loud.user < 0)
	{
		event told{};
		told.dest = u16(h); told.nobody = true; told.type = int(SOUND_TYPE_STEP); told.power = 0.f; told.user = voice;
		events.push_back(told);
	}
	out.way = way; out.listener = u16(l); out.source = u16(s);
	return out;
}

// "lasting": what is left of the frame for the next one, and for the scripts, whichever sounds that changed nothing were left out
static std::string dump(const world& w, bool lasting = false)
{
	std::string out;
	char line[256];
	for (CObject* o : w.objects)
	{
		CEntityAlive* e = smart_cast<CEntityAlive*>(o);
		CInventoryOwner* io = smart_cast<CInventoryOwner*>(o);
		snprintf(line, sizeof line, "o%d %a p%d a%d t%d r%d %d %d\n", num(o->id), o->position.x, o->parent ? num(o->parent->id) : -1, e ? e->alive : -1, e ? e->team : -1,
			io ? io->rank : -1, io ? io->reputation : -1, io ? io->community : -1);
		out += line;
	}
	for (CAI_Stalker* s : w.stalkers)
	{
		const memory_stub& m = s->mem;
		const float threshold = lasting ? m.m_sound.faded_threshold(m.m_sound.m_sound_threshold, m.m_sound.m_last_sound_time) : m.m_sound.m_sound_threshold;
		u32 bits[2]; memcpy(&bits[0], &threshold, 4);
		snprintf(line, sizeof line, "s%d thr %08x last %u mental %d sel %d hit %d %u\n", num(s->id), bits[0], lasting ? 0 : m.m_sound.m_last_sound_time, s->move.mental,
			m.m_enemy.m_selected ? num(m.m_enemy.m_selected->id) : -1, num(m.m_hit.m_last_hit_object_id), m.m_hit.m_last_hit_time);
		out += line;
		snprintf(line, sizeof line, " note %d %a meta %d\n", s->storage.has, s->storage.has ? s->storage.enemy_id : 0., s->storage.meta); out += line;
		if (m.m_sound.m_sounds) for (const CSoundObject& so : *m.m_sound.m_sounds)
		{
			memcpy(&bits[0], &so.m_power, 4);
			snprintf(line, sizeof line, " snd %d t%u %u ty%x p%08x v%u %a %a %a s%u %a m%llx e%d\n", so.m_object ? num(so.m_object->id) : -1, so.m_level_time, so.m_last_level_time,
				unsigned(so.m_sound_type), bits[0], so.m_object_params.m_level_vertex_id, so.m_object_params.m_position.x, so.m_object_params.m_position.y,
				so.m_object_params.m_position.z, so.m_self_params.m_level_vertex_id, so.m_self_params.m_position.y, (unsigned long long)so.m_squad_mask.get(), so.m_enabled);
			out += line;
		}
		for (const CHitObject& h : *m.m_hit.m_hits)
		{
			snprintf(line, sizeof line, " hit %d t%u %u a%a v%u m%llx\n", h.m_object ? num(h.m_object->id) : -1, h.m_level_time, h.m_last_level_time, h.m_amount,
				h.m_object_params.m_level_vertex_id, (unsigned long long)h.m_squad_mask.get());
			out += line;
		}
		for (const saved_sound& ss : s->m_saved_sounds)
		{
			if (lasting && s->sound_unwanted(ss.type, s->m_fought)) continue;
			memcpy(&bits[0], &ss.power, 4);
			snprintf(line, sizeof line, " saved %d %x %a %08x\n", num(ss.id), unsigned(ss.type), ss.position.x, bits[0]);
			out += line;
		}
		std::vector<std::pair<xr_object_id, cached_useful>> cache(m.m_enemy.m_useful_cache.begin(), m.m_enemy.m_useful_cache.end());
		std::sort(cache.begin(), cache.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		for (const auto& c : cache) { snprintf(line, sizeof line, " cache %d %u %u %d\n", num(c.first), c.second.check_time, c.second.asked, c.second.result); out += line; }
		for (const trace_line& t : m.m_visual.log) { snprintf(line, sizeof line, " vis %d %d %d %d\n", t.kind, t.a, t.b, t.c); out += line; }
		for (const auto& v : *m.m_visual.seen) { snprintf(line, sizeof line, " seen %d %llx\n", num(v.id), (unsigned long long)v.mask); out += line; }
		snprintf(line, sizeof line, " danger %d", m.m_danger.chosen); out += line;
		for (int d : m.m_danger.all) { snprintf(line, sizeof line, " %d", d); out += line; }
		out += "\n";
	}
	for (const auto& r : w.registry) { snprintf(line, sizeof line, "reg %d %d %d\n", r.first.first, r.first.second, r.second); out += line; }
	for (int a = 0; a < communities; ++a) for (int b = 0; b < communities; ++b) { snprintf(line, sizeof line, "c %d\n", w.community_table[a][b]); out += line; }
	return out;
}

int main(int argc, char** argv)
{
	const bool quick = argc > 1; // thread sanitizer
	static const unsigned counts[] = {1, 2, 3, 4, 6, 8};
	size_t total_events = 0, total_scripts = 0, stale = 0, with_relation = 0, loud = 0, zoned = 0, calm_ready = 0, calm_sounds = 0, calm_full = 0, calm_doubted = 0, left_out = 0;
	size_t pushed_out[4] = {0, 0, 0, 0}, kept_seen = 0;
	for (u32 seed = 1; seed <= (quick ? 40u : 400u); ++seed)
	{
		world* worlds[4] = {make_world(seed), make_world(seed), make_world(seed), make_world(seed)};
		for (world* w : worlds)
		{
			w->zone_world = enemy_zones::next_serial();
			ai().engine.state = &w->lua;
			if (w->deal)
				for (CAI_Stalker* s : w->stalkers)
					if (w->calm || s->id % 7) { w->lua.stack.push_back({1, &s->storage, 0}); s->mem.m_enemy.answer_note(&w->lua); w->lua.stack.pop_back(); }
		}
		std::mt19937 random(seed * 31 + 7);
		u32 time = 1000;
		enemy_manager_useful_cache_time = seed % 9 == 0 ? -1 : (seed % 7 == 0 ? 50 : 200);
		g_heard_enemy_answer_ms = seed % 5 == 0 ? 1000 : 0;
		for (int frame = 0; frame < 30; ++frame)
		{
			time += random() % 4 == 0 ? 0 : random() % 120;
			const size_t count = worlds[0]->objects.size();
			std::vector<event> events(random() % 4 == 0 ? random() % 20 : random() % 700);
			if (worlds[0]->calm) events.resize(events.size() % (worlds[0]->stalkers.size() * 8 + 1)); // up to 8 for a listener
			static const int types[] = {int(SOUND_TYPE_WEAPON_SHOOTING), int(SOUND_TYPE_WEAPON_SHOOTING), int(SOUND_TYPE_WEAPON_BULLET_HIT), int(SOUND_TYPE_STEP),
				int(SOUND_TYPE_ITEM), int(SOUND_TYPE_WORLD), int(SOUND_TYPE_ANOMALY), int(SOUND_TYPE_WEAPON_EMPTY_CLICKING), int(SOUND_TYPE_MONSTER)};
			const u16 loud_one = u16(random() % count); // automatic fire: many sounds of one source
			for (event& E : events)
			{
				E.dest = u16(worlds[0]->stalkers[random() % worlds[0]->stalkers.size()]->id - first_id);
				E.who = random() % 3 == 0 ? loud_one : u16(random() % count);
				E.nobody = random() % 40 == 0;
				E.type = types[random() % 9];
				E.power = random() % 3 == 0 ? float(random() % 1000) / 100.f : float(random() % 1000) / 1000.f;
				E.user = random() % (worlds[0]->lanes ? 4 : 30) == 0 ? int(random() % 8) : -1;
				E.position = {float(random() % 50), 1, 2};
				E.over = random() % 200 == 0;
				if (worlds[0]->calm) { E.over = false; E.power = float(random() % 1000) / 1000.f; }
			}
			if (seed % 4 == 2)
			{
				// No louder than sounds are in the game, or less: only then mt_hearing 3 may leave out many. Some just at the threshold
				std::mt19937 random_quiet(seed * 977 + u32(frame));
				static const float loudest_ones[] = {1.f, 1.f, 0.2f, 0.02f};
				const float loudest = loudest_ones[random_quiet() % 4];
				for (event& E : events)
				{
					const float least = static_cast<CAI_Stalker*>(worlds[0]->objects[E.dest])->mem.m_sound.m_min_sound_threshold;
					E.power = float(random_quiet() % 1001) / 1000.f * loudest;
					if (random_quiet() % 10 == 0 && least <= loudest) E.power = least;
				}
			}
			std::mt19937 random_stage(seed * 131 + u32(frame)); // the other sounds stay as they are without this
			staged put;
			if (seed % 4 == 1 && enemy_manager_useful_cache_time > 0 && frame % 3 == 1)
				put = stage_voice(worlds, random_stage, time, events);
			std::string result[4], lasting[2];
			u32 given[4];
			const std::vector<event> all_events = events;
			for (int on = 0; on < 4; ++on)
			{
				world& w = *worlds[on];
				W = &w;
				Device.dwTimeGlobal = time; Device.fTimeDelta = 0.016f;
				Device.dwFrame = u32(frame);
				ai().engine.state = &w.lua;
				enemy_zones::world().store(w.zone_world);
				static const luabind::functor<void> script_look{&look};
				enemy_zones::frame(&script_look);
				enemy_zones::before_judging(); // for all three at the same moment
				enemy_zones::quiet = w.quiet; // which the add-on says in that function
				const u32 given_before = enemy_zones::given;
				static unsigned turn = 0;
				const hearing_scripts::counts counts_before = hearing_scripts::count();
				++turn;
				for (CAI_Stalker* s : w.stalkers) s->m_fought = !!s->mem.m_enemy.m_selected;
				if (on == 3)
				{
					float loudest = 0;
					for (const event& E : events) loudest = _max(loudest, E.power);
					events.erase(std::remove_if(events.begin(), events.end(), [&](const event& E)
					{
						const CAI_Stalker* dest = static_cast<CAI_Stalker*>(w.objects[E.dest]);
						return E.user < 0 && dest->g_Alive() && dest->memory().sound().misses(E.nobody ? nullptr : w.objects[E.who], E.type, E.power, loudest);
					}), events.end());
					left_out += all_events.size() - events.size();
				}
				std::vector<Feel::sound_facts> facts(events.size());
				if (on >= 2)
				{
					static hearing_listeners<listen_world> listeners;
					const std::string before = dump(w);
					listeners.run(listen_world{&w, turn}, events.data(), facts.data(), events.size(), counts[(seed + frame) % 6], threads_parallel());
					CHECK(before == dump(w)); // judging changes nothing
				}
				if (on == 1)
				{
					const unsigned threads = counts[(seed + frame) % 6];
					hearing_judge<judge_world>::run(judge_world{&w}, events.data(), facts.data(), events.size(), threads, threads_parallel());
					// the same facts on one thread, to the last bit
					std::vector<Feel::sound_facts> alone(events.size());
					hearing_judge<judge_world>::run(judge_world{&w}, events.data(), alone.data(), events.size(), 1, threads_parallel());
					for (size_t i = 0; i < events.size(); ++i)
					{
						CHECK(facts[i].who == alone[i].who && facts[i].state == alone[i].state && facts[i].stamp == alone[i].stamp);
						CHECK(!memcmp(facts[i].p, alone[i].p, sizeof facts[i].p) && !memcmp(facts[i].v, alone[i].v, sizeof facts[i].v));
						with_relation += facts[i].state & 1;
					}
				}
				for (size_t i = events.size(); i--;)
				{
					const event& E = events[i];
					CAI_Stalker* dest = static_cast<CAI_Stalker*>(w.objects[E.dest]);
					CObject* who = E.nobody ? nullptr : w.objects[E.who];
					CSound_UserDataPtr user = E.user < 0 ? nullptr : &w.voices[E.user];
					if (E.over) continue; // D.source->feedback is gone
					if (!on)
						dest->feel_sound_new(who, E.type, user, E.position, E.power);
					else
					{
						if (on >= 2 && facts[i].who == who)
						{
							facts[i].now = turn;
							const size_t scripts = w.trace.size();
							if (dest->feel_sound_take(who, E.type, user, E.position, E.power, facts[i])) { CHECK(scripts == w.trace.size()); continue; }
						}
						Feel::sound_facts known = facts[i];
						if (known.who != who) known = Feel::sound_facts();
						known.now = on >= 2 ? turn : 0;
						if (on == 1 && (known.state & 1) && dest->mem.m_sound.heard_relation(known, static_cast<const CEntityAlive*>(known.p[1])) != ALife::ERelationType(known.v[0]))
							++stale;
						if (dest->feel_sound_judged(who, E.type, user, E.position, E.power, known))
							++turn;
					}
				}
				if (on == 2 && w.quiet && w.calm) {
					const hearing_scripts::counts& now = hearing_scripts::count();
					calm_ready += now.ready - counts_before.ready; calm_sounds += now.sounds - counts_before.sounds;
					calm_full += now.in_full - counts_before.in_full; calm_doubted += now.doubted - counts_before.doubted;
				}
				if (on == 0 && put.way >= 0)
				{
					// Asked how visible the source is: it was seen when the frame began, so the voice has pushed it out
					bool asked = false;
					for (const trace_line& t : static_cast<CAI_Stalker*>(w.objects[put.listener])->mem.m_visual.log)
						asked |= t.kind == 101 && t.a == num(w.objects[put.source]->id);
					if (asked) ++pushed_out[put.way]; else if (put.way == 3) ++kept_seen;
				}
				result[on] = dump(w);
				if (on == 0 || on == 3) lasting[on / 3] = dump(w, true);
				given[on] = enemy_zones::given - given_before;
				CHECK(w.lua.stack.empty());
			}
			events = all_events;
			for (int other = 1; other < 4; ++other)
			{
			if (other == 3) { result[0] = lasting[0]; result[3] = lasting[1]; }
			if (result[0] != result[other] || !(worlds[0]->trace == worlds[other]->trace) || given[0] != given[other])
			{
				result[1] = result[other]; worlds[1] = worlds[other];
				printf("mt_hearing %d, zones answered %u and %u\n", other, given[0], given[other]);
				printf("FAILED: seed %u frame %d: worlds differ (%zu and %zu script calls)\n", seed, frame, worlds[0]->trace.size(), worlds[1]->trace.size());
				size_t a = 0; while (a < result[0].size() && a < result[1].size() && result[0][a] == result[1][a]) ++a;
				size_t line = result[0].rfind('\n', a); line = line == std::string::npos ? 0 : line + 1;
				printf("old: %.200s\nnew: %.200s\n", result[0].c_str() + line, result[1].c_str() + line);
				fflush(stdout); _Exit(1); // a plain return ends in the leak report, and what was printed is lost
			}
			}
			total_events += events.size();
			for (auto& s : worlds[0]->sounds) loud += s.size();
			zoned += given[0];
			// the scripts of the scheduler take the stored sounds
			for (int on = 0; on < 4; ++on)
				for (CAI_Stalker* s : worlds[on]->stalkers) { s->mem.m_danger.all.clear(); s->m_saved_sounds.clear(); s->mem.m_visual.log.clear(); }
		}
		total_scripts += worlds[0]->trace.size();
		for (world* w : worlds) delete w;
	}
	const hearing_scripts::counts& c = hearing_scripts::count();
	printf("mt_hearing 2: %u sounds, %u of a source heard before in the frame, %u as judged beforehand, %u judged again, %u in full, out of date %u times, %zu answers of zones\n",
		c.sounds, c.repeated, c.ready, c.live, c.in_full, c.doubted, zoned);
	printf("  where only a callback that keeps the deal runs: %zu of %zu as judged beforehand, %zu in full, out of date %zu times\n", calm_ready, calm_sounds, calm_full, calm_doubted);
	printf("  too quiet %u, voices that told something %u, late %u | in full:", c.quiet, c.voices, c.late);
	u32 reasons = 0;
	for (u32 why : c.why) { printf(" %u", why); reasons += why; }
	printf(" | out of date by a script %u, relations %u, answers %u | mt_hearing 3 left out %zu\n", c.by_script, c.by_relation, c.by_answers, left_out);
	CHECK(reasons == c.in_full && c.by_script + c.by_relation + c.by_answers == c.doubted && !c.why[hearing_scripts::why_waits]);
	CHECK(c.quiet > 1000 && c.voices > (quick ? 100u : 1000u) && c.why[hearing_scripts::why_unseen] > 100 && left_out > (quick ? 10000u : 100000u));
	CHECK(c.ready + c.live + c.in_full == c.sounds && c.ready > c.sounds / 20 && c.live > c.sounds / 20 && c.doubted > 1000 && zoned > (quick ? 300u : 3000u));
	CHECK(calm_ready > calm_sounds / 2);
	printf("a voice pushed the source of a loud sound out of sight: with the sound %zu, the listener's sound before %zu, another one's %zu; still seen %zu\n",
		pushed_out[0], pushed_out[1], pushed_out[2], kept_seen);
	CHECK(pushed_out[0] > (quick ? 5u : 50u) && pushed_out[1] > (quick ? 5u : 50u) && pushed_out[2] > (quick ? 1u : 20u) && kept_seen > (quick ? 2u : 20u));
	CHECK(total_events > 10000 && total_scripts > 1000 && stale > 100 && with_relation > 1000 && loud > 100);
	printf("judged: %zu sounds, %zu script calls, %zu facts with a relation, %zu of them stale when used: worlds equal\n", total_events, total_scripts, with_relation, stale);
}
