// The least of the engine around the memory of an NPC and the squad's enemy manager. The structures and functions are
// cut out of the engine files by run.sh; where only the test's own version is here, it is marked as such.
#pragma once
#include <algorithm>
#include <alloca.h>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
typedef unsigned long long u64; typedef unsigned u32; typedef unsigned short u16; typedef unsigned char u8; typedef int BOOL;
#define IC inline
#define TRUE 1
#define FALSE 0
#define VERIFY(x) do { if (!(x)) { std::printf("VERIFY failed: %s, line %d\n", #x, __LINE__); std::exit(1); } } while (0)
#define _alloca alloca
#define smart_cast dynamic_cast
#define USE_LEVEL_TIME
#define USE_LAST_LEVEL_TIME
template <typename T> using xr_vector = std::vector<T>;
template <typename... A> void Msg(const char*, A...) {}
struct Fvector { float x = 0, y = 0, z = 0; Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	bool operator==(const Fvector& o) const { return x == o.x && y == o.y && z == o.z; } };
struct device { u32 dwTimeGlobal = 100000; } Device;
long searches = 0; // compared entries of all lists

#include "wide_id.h"
#include "flags_part.h"
#include "squad_mask.h"
namespace ALife { typedef xr_object_id _OBJECT_ID; }
enum ESoundTypes { some_sound };

struct CLevelLocation { u32 vertex = 7; u32 level_vertex_id() const { return vertex; } };
struct CGameObject;
struct CObject
{
	xr_object_id id; bool destroyed = false, seeable = true;
	virtual ~CObject() = default;
	xr_object_id ID() const { ++searches; return id; }
	bool getDestroy() const { return destroyed; }
	virtual CGameObject* cast_game_object() { return nullptr; }
};
struct CGameObject : CObject
{
	Fvector position; CLevelLocation location;
	CGameObject* cast_game_object() override { return this; }
	const CLevelLocation& ai_location() const { return location; }
	void Center(Fvector& p) const { p = position; p.y += 1; }
	const Fvector& Position() const { return position; }
};
struct CEntityAlive : CGameObject { bool alive = true; bool g_Alive() const { return alive; } };
struct CAI_Stalker;

namespace MemorySpace
{
	typedef squad_mask squad_mask_type;
#include "memory_space_part.h"
}
using namespace MemorySpace;
#include "memory_impl_part.h"

struct CAgentManager;
struct CVisualMemoryManager
{
	typedef xr_vector<CVisibleObject> VISIBLES;
	CAI_Stalker* m_object; CAI_Stalker* m_stalker; void* m_client = nullptr;
	VISIBLES* m_objects = nullptr; u32 m_max_object_count = 128;
	const VISIBLES& objects() const { return *m_objects; }
	const VISIBLES* objectsPtr() const { return m_objects; }
	bool should_ignore_object(const CObject* o) const { return !o || !o->seeable; } // the test's
	bool visible(const CGameObject*, float) { return true; }                        // the test's
	squad_mask_type mask() const;
	bool visible_now(const CGameObject* game_object) const;
	bool visible_now(const CGameObject* game_object, const CVisibleObject* known) const;
	CVisibleObject* visible_object(const CGameObject* game_object);
	void add_visible_object(const CObject* object, float time_delta, bool fictitious = false);
};
template <typename T> struct others_memory { xr_vector<T>* m_objects = nullptr; xr_object_id hit_by = xr_object_id::invalid();
	const xr_vector<T>& objects() const { return *m_objects; } const xr_object_id& last_hit_object_id() const { return hit_by; } };
typedef others_memory<CHitObject> CHitMemoryManager;
struct CMemoryManager
{
	CAI_Stalker* m_object; CAI_Stalker* m_stalker;
	mutable CVisualMemoryManager v; mutable others_memory<CSoundObject> s; mutable others_memory<CHitObject> h;
	CVisualMemoryManager& visual() const { return v; }
	others_memory<CSoundObject>& sound() const { return s; }
	others_memory<CHitObject>& hit() const { return h; }
	CAI_Stalker& object() const { return *m_object; }
	CAI_Stalker& stalker() const { return *m_stalker; }
	CMemoryInfo memory(const CObject* object) const;
	void make_object_visible_somewhen(const CEntityAlive* enemy);
	void make_object_visible_somewhen(const CEntityAlive* enemy, const CMemoryManager& source);
};
struct CAI_Stalker : CEntityAlive
{
	CMemoryManager m; CAgentManager* manager = nullptr; u32 place = 0;
	CAI_Stalker() { m.m_object = m.m_stalker = m.v.m_object = m.v.m_stalker = this; }
	CMemoryManager& memory() { return m; }
	CAgentManager& agent_manager() const { return *manager; }
};
struct CMemberOrder { CAI_Stalker* o; CAI_Stalker& object() const { return *o; } };
struct CAgentMemberManager
{
	typedef xr_vector<CMemberOrder*> MEMBER_STORAGE;
	typedef MEMBER_STORAGE::iterator iterator; typedef MEMBER_STORAGE::const_iterator const_iterator;
	MEMBER_STORAGE all;
	MEMBER_STORAGE& combat_members() { return all; }
	squad_mask_type mask(const CAI_Stalker* o) const { return squad_mask::of(o->place); }
	squad_mask_type non_combat_members_mask() const { return 0; }
};
struct CAgentMemoryManager { xr_vector<CVisibleObject>* seen; xr_vector<CVisibleObject>& visibles() const { return *seen; } };
struct CMemberEnemy { const CEntityAlive* m_object; _flags<squad_mask_type> m_mask, m_distribute_mask; };
struct CAgentEnemyManager;
struct CAgentManager { CAgentMemberManager members; CAgentMemoryManager memories; CAgentMemberManager& member() { return members; } CAgentMemoryManager& memory() { return memories; } };
struct CAgentEnemyManager
{
	typedef xr_vector<CMemberEnemy> ENEMIES;
	CAgentManager* m; ENEMIES m_enemies; bool m_only_wounded_left = false;
	CAgentManager& object() const { return *m; }
	void setup_mask(CMemberEnemy&, const squad_mask_type&) {} // one call per enemy, not changed
	void assign_enemy_masks();
	void who_sees_whom();
};
#include "memory_part.h"
#include "manager_part.h"
