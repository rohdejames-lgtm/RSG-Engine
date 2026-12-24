// mt_hearing 0 against 1 with the engine's own functions (cut out by run.sh): CSoundMemoryManager::feel_sound_new and add
// against facts on 1 to 8 threads, heard and add_heard; CHitMemoryManager::add against add_heard; CEnemyManager::useful
// with and without the relation of the facts. Two copies of one invented world hear the same sounds for many frames.
// Whatever stands for a script (enemy callback, hit callback, voice data, visibility) changes ranks, reputations,
// communities, relations, teams, owners and lives in the middle of a frame, by its own call count, so facts worked out
// before must be noticed as stale. After every frame both worlds and the lists of script calls must be equal.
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

typedef uint32_t u32; typedef uint16_t u16; typedef int16_t s16; typedef uint64_t u64; typedef const char* LPCSTR;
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
	typedef u16 _OBJECT_ID;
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

class CObject; class CGameObject; class CEntityAlive; class CCustomMonster; class CAI_Stalker; class CInventoryOwner;
namespace Feel
{
	struct sound_facts
	{
		const CObject* who; const void* p[3]; int v[8]; unsigned state; unsigned stamp;
		sound_facts() : who(0), state(0), stamp(0) { p[0] = p[1] = p[2] = 0; for (int& i : v) i = 0; }
	};
}

// ----------------------------------------------------------------------------------------------------------------------
// The world. Everything a "script" may change is in here, twice.
struct world;
static world* W; // the one in use
struct { u32 dwTimeGlobal; float fTimeDelta; } Device;

struct trace_line { int kind, a, b, c; bool operator==(const trace_line& o) const { return kind == o.kind && a == o.a && b == o.b && c == o.c; } };

struct CSound_UserDataVisitor {};
struct CSound_UserData { int id; void accept(CSound_UserDataVisitor*); };
typedef CSound_UserData* CSound_UserDataPtr;

struct script_object { int id; };
struct callback_stub
{
	bool set; int owner;
	explicit operator bool() const { return set; }
	void operator()(script_object*, float amount, const Fvector& dir, script_object* who, s16 element) const;
};

class CObject
{
public:
	u16 id; CObject* parent = nullptr; bool destroy = false;
	Fvector position{0, 0, 0};
	virtual ~CObject() {}
	u16 ID() const { return id; }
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
	bool alive = true; int team = 0; bool base_monster = false; bool human = false;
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
	template <typename T> struct CObjectParams
	{
		u32 m_level_vertex_id; Fvector m_position;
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
		bool operator==(u16 id) const { return (m_object ? u16(m_object->ID()) : u16(0xffff)) == id; }
		void fill(const T* game_object, const T* self, const squad_mask_type& mask)
		{
			m_last_level_time = m_level_time; m_level_time = Device.dwTimeGlobal;
			m_object = game_object; m_object_params.fill(game_object); m_self_params.fill(self); m_squad_mask.assign(mask); m_enabled = true;
		}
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
template <typename T> static u16 object_id(const T* object) { return object ? u16(object->ID()) : u16(0xffff); }

struct cached_useful { u32 check_time = 0; u32 asked = 0; bool result = false; };
namespace ai_counters { enum { relation }; struct scope { scope(int) {} }; }
namespace npc_snapshot { static bool use_relation = false; }
namespace ai_compare { static bool enabled = false; }
struct level_graph_stub { bool valid_vertex_id(u32 v) const { return v != 13; } };
struct ai_stub { level_graph_stub graph; const level_graph_stub* get_level_graph() const { return &graph; } const level_graph_stub& level_graph() const { return graph; } };
static ai_stub& ai() { static ai_stub s; return s; }

class CEnemyManager
{
public:
	CCustomMonster* m_object;
	mutable xr_unordered_flat_map<u16, cached_useful> m_useful_cache;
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
	void forget_useful(u16 id) { m_useful_cache.erase(id); }
};

class CHitMemoryManager
{
public:
	typedef xr_vector<CHitObject> HITS;
	CCustomMonster* m_object; CAI_Stalker* m_stalker; HITS* m_hits; u32 m_max_hit_count = 3;
	ALife::_OBJECT_ID m_last_hit_object_id = ALife::_OBJECT_ID(-1); u32 m_last_hit_time = 0;
	HITS hits;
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
	SOUNDS* m_sounds; SOUNDS sounds; u32 m_max_sound_count = 4;
	u32 m_last_sound_time = 0, m_sound_decrease_quant = 225;
	float m_decrease_factor = 0.5f, m_min_sound_threshold = 0.5f, m_sound_threshold = 0.5f, m_self_sound_factor = 0.25f;
	float m_weapon_factor = 1.f, m_item_factor = 0.5f, m_npc_factor = 1.f, m_anomaly_factor = 0.15f, m_world_factor = 0.15f;
	IC void update_sound_threshold();
	void add(const CSoundObject& sound_object, bool check_for_existance = false);
	void add(const CObject* object, int sound_type, const Fvector& position, float sound_power);
	void add_heard(const CObject* object, int sound_type, const Fvector& position, float sound_power, const Feel::sound_facts& facts);
	void feel_sound_new(CObject* who, int eType, CSound_UserDataPtr user_data, const Fvector& Position, float power);
	void facts(const CObject* who, Feel::sound_facts& facts, const Feel::sound_facts* same_pair) const;
	void heard(CObject* who, int eType, CSound_UserDataPtr user_data, const Fvector& Position, float power, const Feel::sound_facts& facts);
	ALife::ERelationType heard_relation(const Feel::sound_facts& facts, const CEntityAlive* who) const;
};

struct visual_stub
{
	CCustomMonster* owner; std::vector<u16> seen; std::vector<trace_line> log;
	bool visible_now(const CGameObject* o) const { return std::find(seen.begin(), seen.end(), o->ID()) != seen.end(); }
	void add_not_yet_visible_object(const CNotYetVisibleObject& o) { log.push_back({100, o.m_object ? o.m_object->ID() : -1, int(o.m_update_time), int(o.m_prev_time)}); }
	void add_visible_object(const CObject* object, float delta);
};
struct memory_stub
{
	CSoundMemoryManager m_sound; CHitMemoryManager m_hit; CEnemyManager m_enemy; visual_stub m_visual;
	CSoundMemoryManager& sound() { return m_sound; } CHitMemoryManager& hit() { return m_hit; }
	CEnemyManager& enemy() { return m_enemy; } visual_stub& visual() { return m_visual; }
};
struct saved_sound { u16 id; int type; Fvector position; float power; };
class CCustomMonster : public CEntityAlive
{
public:
	mutable memory_stub mem;
	std::vector<saved_sound> m_saved_sounds;
	bool m_script_skip_zero_hits = false;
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
struct agent_stub { member_stub m; const member_stub& member() const { return m; } };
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
		if (object->ID() % 11 == 5) return false; // CAgentEnemyManager::useful_enemy
		return memory().enemy().useful(object);
	}
	// CAI_Stalker::feel_sound_facts, feel_sound_judged
	void feel_sound_facts(const CObject* who, Feel::sound_facts& facts, const Feel::sound_facts* same_pair) const { memory().sound().facts(who, facts, same_pair); }
	void feel_sound_judged(CObject* who, int type, CSound_UserDataPtr user_data, const Fvector& position, float power, const Feel::sound_facts& facts)
	{
		if (!g_Alive()) return;
		if (getDestroy()) return;
		memory().sound().heard(who, type, user_data, position, power, facts);
	}
};
squad_mask_type member_stub::mask(const CAI_Stalker* s) const { return squad_mask_type(1) << (s->ID() % 60); }

enum { communities = 4, ranks = 5 };
struct world
{
	std::vector<CObject*> objects;
	std::vector<CAI_Stalker*> stalkers;
	std::map<std::pair<u16, u16>, int> registry; // personal goodwill
	int community_table[communities][communities];
	std::vector<trace_line> trace;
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
static ALife::ERelationType registry_relation(const CInventoryOwner* from, u16 from_id, const CInventoryOwner* to, u16 to_id)
{
	const auto it = W->registry.find({from_id, to_id});
	const int stored = it == W->registry.end() ? 0 : it->second;
	const int attitude = stored + (from->Reputation() - to->Reputation()) * 3 + ((from->Rank() / 2 == to->Rank() / 2) ? 40 : -20)
		+ CHARACTER_COMMUNITY::relation(from->Community(), to->Community());
	return attitude < -50 ? ALife::eRelationTypeEnemy : (attitude < 60 ? ALife::eRelationTypeNeutral : ALife::eRelationTypeFriend);
}
ALife::ERelationType CEntityAlive::tfGetRelationType(const CEntityAlive* other) const
{
	switch ((id * 7 + other->id * 3) % 5)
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
	switch ((r >> 20) % 12)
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
	case 11: s->mem.m_enemy.m_selected = (r >> 24) % 2 ? e : nullptr; if (e && e != s) s->mem.m_enemy.m_useful_cache.erase(e->id); break;
	}
}

void CSound_UserData::accept(CSound_UserDataVisitor*) { W->script(1, id, 0, 0); }
void callback_stub::operator()(script_object* self, float amount, const Fvector& dir, script_object* who, s16 element) const
{
	if (!set) return;
	CHECK(self->id == owner);
	W->script(2, self->id, who->id, int(amount * 1000) + int(dir.z * 10) + element * 100000);
}
void visual_stub::add_visible_object(const CObject* object, float delta)
{
	log.push_back({101, object->ID(), int(delta * 1000), 0});
	if (std::find(seen.begin(), seen.end(), object->ID()) == seen.end() && object->ID() % 2) seen.push_back(object->ID());
	W->script(3, owner->ID(), object->ID(), 0); // get_visible_value
}
bool CEnemyManager::relation_enemy(const CEntityAlive* object) const { return m_object->is_relation_enemy(object); }
bool CEnemyManager::ask_script(const CEntityAlive* object) const
{
	const bool answer = W->roll(77, m_object->ID(), object->ID()) % 4 != 0;
	W->script(4, m_object->ID(), object->ID(), answer);
	return answer;
}
// MSVC takes the float versions for float arguments
using std::exp; using std::log;

#include "sound_part.h"
#include "hit_part.h"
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
			m.m_sound.m_sounds = random() % 25 ? &m.m_sound.sounds : nullptr;
			m.m_hit.m_hits = &m.m_hit.hits;
			m.m_sound.m_max_sound_count = 1 + random() % 5; m.m_hit.m_max_hit_count = 1 + random() % 4;
			if (random() % 6 == 0) { m.m_sound.m_min_sound_threshold = 0.05f; m.m_sound.m_sound_threshold = 0.05f; m.m_sound.m_weapon_factor = 10.f; }
			if (random() % 12 == 0) m.m_sound.m_decrease_factor = random() % 2 ? 0.f : -1.f;
			if (random() % 12 == 0) m.m_sound.m_self_sound_factor = 1.5f;
			w->stalkers.push_back(s);
		}
		else if (kind < 14) { CEntityAlive* e = new CEntityAlive; o = e; e->base_monster = true; e->team = int(random() % 3); }
		else if (kind < 15) { CActor* a = new CActor; o = a; a->human = true; a->community = int(random() % communities); a->team = 0; }
		else if (kind < 18) { o = new CGameObject; }
		else o = new CObject;
		o->id = u16(i);
		o->position = {float(random() % 100), float(random() % 10), float(random() % 100)};
		if (CGameObject* g = smart_cast<CGameObject*>(o)) g->location.vertex = random() % 30;
		if (CEntityAlive* e = smart_cast<CEntityAlive*>(o)) if (random() % 20 == 0) e->spatial_data.spatial.type = 0;
		w->objects.push_back(o);
	}
	if (w->stalkers.empty()) { delete w; return make_world(seed + 100000); }
	for (CObject* o : w->objects)
		if (!smart_cast<CEntityAlive*>(o) && random() % 2) o->parent = w->stalkers[random() % w->stalkers.size()];
	for (int i = 0; i < count * 3; ++i)
		w->registry[{w->stalkers[random() % w->stalkers.size()]->id, u16(random() % count)}] = int(random() % 300) - 150;
	return w;
}

struct event { u16 dest, who; bool nobody; int type; float power; int user; Fvector position; };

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

static std::string dump(const world& w)
{
	std::string out;
	char line[256];
	for (CObject* o : w.objects)
	{
		CEntityAlive* e = smart_cast<CEntityAlive*>(o);
		CInventoryOwner* io = smart_cast<CInventoryOwner*>(o);
		snprintf(line, sizeof line, "o%d p%d a%d t%d r%d %d %d\n", o->id, o->parent ? o->parent->id : -1, e ? e->alive : -1, e ? e->team : -1,
			io ? io->rank : -1, io ? io->reputation : -1, io ? io->community : -1);
		out += line;
	}
	for (CAI_Stalker* s : w.stalkers)
	{
		const memory_stub& m = s->mem;
		u32 bits[2]; memcpy(&bits[0], &m.m_sound.m_sound_threshold, 4);
		snprintf(line, sizeof line, "s%d thr %08x last %u mental %d sel %d hit %d %u\n", s->id, bits[0], m.m_sound.m_last_sound_time, s->move.mental,
			m.m_enemy.m_selected ? m.m_enemy.m_selected->id : -1, m.m_hit.m_last_hit_object_id, m.m_hit.m_last_hit_time);
		out += line;
		for (const CSoundObject& so : m.m_sound.sounds)
		{
			memcpy(&bits[0], &so.m_power, 4);
			snprintf(line, sizeof line, " snd %d t%u %u ty%x p%08x v%u %a %a %a s%u %a m%llx e%d\n", so.m_object ? so.m_object->id : -1, so.m_level_time, so.m_last_level_time,
				unsigned(so.m_sound_type), bits[0], so.m_object_params.m_level_vertex_id, so.m_object_params.m_position.x, so.m_object_params.m_position.y,
				so.m_object_params.m_position.z, so.m_self_params.m_level_vertex_id, so.m_self_params.m_position.y, (unsigned long long)so.m_squad_mask.get(), so.m_enabled);
			out += line;
		}
		for (const CHitObject& h : m.m_hit.hits)
		{
			snprintf(line, sizeof line, " hit %d t%u %u a%a v%u m%llx\n", h.m_object ? h.m_object->id : -1, h.m_level_time, h.m_last_level_time, h.m_amount,
				h.m_object_params.m_level_vertex_id, (unsigned long long)h.m_squad_mask.get());
			out += line;
		}
		for (const saved_sound& ss : s->m_saved_sounds)
		{
			memcpy(&bits[0], &ss.power, 4);
			snprintf(line, sizeof line, " saved %d %x %a %08x\n", ss.id, unsigned(ss.type), ss.position.x, bits[0]);
			out += line;
		}
		std::vector<std::pair<u16, cached_useful>> cache(m.m_enemy.m_useful_cache.begin(), m.m_enemy.m_useful_cache.end());
		std::sort(cache.begin(), cache.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		for (const auto& c : cache) { snprintf(line, sizeof line, " cache %d %u %u %d\n", c.first, c.second.check_time, c.second.asked, c.second.result); out += line; }
		for (const trace_line& t : m.m_visual.log) { snprintf(line, sizeof line, " vis %d %d %d %d\n", t.kind, t.a, t.b, t.c); out += line; }
		for (u16 id : m.m_visual.seen) { snprintf(line, sizeof line, " seen %d\n", id); out += line; }
	}
	for (const auto& r : w.registry) { snprintf(line, sizeof line, "reg %d %d %d\n", r.first.first, r.first.second, r.second); out += line; }
	for (int a = 0; a < communities; ++a) for (int b = 0; b < communities; ++b) { snprintf(line, sizeof line, "c %d\n", w.community_table[a][b]); out += line; }
	return out;
}

int main(int argc, char** argv)
{
	const bool quick = argc > 1; // thread sanitizer
	static const unsigned counts[] = {1, 2, 3, 4, 6, 8};
	size_t total_events = 0, total_scripts = 0, stale = 0, with_relation = 0, loud = 0;
	for (u32 seed = 1; seed <= (quick ? 40u : 400u); ++seed)
	{
		world* worlds[2] = {make_world(seed), make_world(seed)};
		std::mt19937 random(seed * 31 + 7);
		u32 time = 1000;
		enemy_manager_useful_cache_time = seed % 9 == 0 ? -1 : (seed % 7 == 0 ? 50 : 200);
		g_heard_enemy_answer_ms = seed % 5 == 0 ? 1000 : 0;
		for (int frame = 0; frame < 30; ++frame)
		{
			time += random() % 4 == 0 ? 0 : random() % 120;
			const size_t count = worlds[0]->objects.size();
			std::vector<event> events(random() % 4 == 0 ? random() % 20 : random() % 700);
			std::vector<CSound_UserData> voices(8);
			for (size_t i = 0; i < voices.size(); ++i) voices[i].id = int(i);
			static const int types[] = {int(SOUND_TYPE_WEAPON_SHOOTING), int(SOUND_TYPE_WEAPON_SHOOTING), int(SOUND_TYPE_WEAPON_BULLET_HIT), int(SOUND_TYPE_STEP),
				int(SOUND_TYPE_ITEM), int(SOUND_TYPE_WORLD), int(SOUND_TYPE_ANOMALY), int(SOUND_TYPE_WEAPON_EMPTY_CLICKING), int(SOUND_TYPE_MONSTER)};
			const u16 loud_one = u16(random() % count); // automatic fire: many sounds of one source
			for (event& E : events)
			{
				E.dest = worlds[0]->stalkers[random() % worlds[0]->stalkers.size()]->id;
				E.who = random() % 3 == 0 ? loud_one : u16(random() % count);
				E.nobody = random() % 40 == 0;
				E.type = types[random() % 9];
				E.power = random() % 3 == 0 ? float(random() % 1000) / 100.f : float(random() % 1000) / 1000.f;
				E.user = random() % 30 == 0 ? int(random() % 8) : -1;
				E.position = {float(random() % 50), 1, 2};
			}
			std::string result[2];
			for (int on = 0; on < 2; ++on)
			{
				world& w = *worlds[on];
				W = &w;
				Device.dwTimeGlobal = time; Device.fTimeDelta = 0.016f;
				std::vector<Feel::sound_facts> facts(events.size());
				if (on)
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
					CSound_UserDataPtr user = E.user < 0 ? nullptr : &voices[E.user];
					if (!on)
						dest->feel_sound_new(who, E.type, user, E.position, E.power);
					else
					{
						Feel::sound_facts known = facts[i];
						if (known.who != who) known = Feel::sound_facts();
						if ((known.state & 1) && dest->mem.m_sound.heard_relation(known, static_cast<const CEntityAlive*>(known.p[1])) != ALife::ERelationType(known.v[0]))
							++stale;
						dest->feel_sound_judged(who, E.type, user, E.position, E.power, known);
					}
				}
				result[on] = dump(w);
			}
			if (result[0] != result[1] || !(worlds[0]->trace == worlds[1]->trace))
			{
				printf("FAILED: seed %u frame %d: worlds differ (%zu and %zu script calls)\n", seed, frame, worlds[0]->trace.size(), worlds[1]->trace.size());
				size_t a = 0; while (a < result[0].size() && a < result[1].size() && result[0][a] == result[1][a]) ++a;
				size_t line = result[0].rfind('\n', a); line = line == std::string::npos ? 0 : line + 1;
				printf("old: %.200s\nnew: %.200s\n", result[0].c_str() + line, result[1].c_str() + line);
				return 1;
			}
			total_events += events.size();
			for (CAI_Stalker* s : worlds[0]->stalkers) loud += s->mem.m_sound.sounds.size();
			// the scripts of the scheduler take the stored sounds
			for (int on = 0; on < 2; ++on)
				for (CAI_Stalker* s : worlds[on]->stalkers) { s->m_saved_sounds.clear(); s->mem.m_visual.log.clear(); }
		}
		total_scripts += worlds[0]->trace.size();
		delete worlds[0]; delete worlds[1];
	}
	CHECK(total_events > 10000 && total_scripts > 1000 && stale > 100 && with_relation > 1000 && loud > 100);
	printf("judged: %zu sounds, %zu script calls, %zu facts with a relation, %zu of them stale when used: worlds equal\n", total_events, total_scripts, with_relation, stale);
}
