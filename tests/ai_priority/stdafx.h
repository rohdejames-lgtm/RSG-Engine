// Stand-ins for the engine, just enough to compile the real ai_priority.cpp anywhere
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t; using BOOL = int;
#define TRUE 1
#define FALSE 0
template <class T> using xr_vector = std::vector<T>;
template <class T> T _max(T a, T b) { return a > b ? a : b; }
template <class T> T _min(T a, T b) { return a < b ? a : b; }
template <class T, class U> T smart_cast(U* p) { return dynamic_cast<T>(p); }
struct shared_str { std::string s; shared_str(const char* c) : s(c) {} };
struct Fvector { float x = 0, y = 0, z = 0; float distance_to(const Fvector& o) const { return std::sqrt((x-o.x)*(x-o.x)+(y-o.y)*(y-o.y)+(z-o.z)*(z-o.z)); } };
namespace ALife { using _STORY_ID = u32; }
#include "../xrEngine/xrShedulerPriority.h"
#include "ai_priority.h"
namespace ai_counters { inline int enabled = 0; }

class CObject { public: virtual ~CObject() {} };
struct CEntityAlive : CObject {};
struct CActor : CEntityAlive {};
inline CActor the_actor;
inline CActor* Actor() { return &the_actor; }

struct CDangerObject
{
	enum EDangerType { eDangerTypeBulletRicochet, eDangerTypeAttackSound, eDangerTypeAttacked, eDangerTypeGrenade };
	EDangerType kind = eDangerTypeAttackSound; u32 when = 0;
	EDangerType type() const { return kind; }
	u32 time() const { return when; }
};
struct CMemoryManager
{
	const CEntityAlive* enemy_object = nullptr; const CDangerObject* danger_object = nullptr; bool sees = false; int objects = 0;
	struct Enemy { CMemoryManager* m; const CEntityAlive* selected() { return m->enemy_object; } };
	struct Danger { CMemoryManager* m; const CDangerObject* selected() { return m->danger_object; } };
	struct Visual { CMemoryManager* m; bool enabled() { return true; } int* objectsPtr() { return &m->objects; } bool visible_now(const CEntityAlive*) { return m->sees; } };
	Enemy enemy() { return {this}; } Danger danger() { return {this}; } Visual visual() { return {this}; }
};
class CCustomMonster : public CEntityAlive
{
public:
	u8 shedule_tier = 0; bool shedule_kept = false; ai_priority::state m_priority; mutable CMemoryManager mem; Fvector pos; bool alive = true; u16 id = 0; u32 story = u32(-1);
	bool g_Alive() const { return alive; } bool getDestroy() const { return false; }
	CMemoryManager& memory() const { return mem; }
	const Fvector& Position() const { return pos; } void Center(Fvector& c) const { c = pos; } float Radius() const { return 1.f; }
	u32 story_id() const { return story; } u16 ID() const { return id; }
	int g_Team() { return 0; } int g_Squad() { return 0; } int g_Group() { return 0; }
};
struct CAI_Stalker : CCustomMonster { bool down = false, friendly = false; bool wounded() const { return down; } bool HasInfo(shared_str) const { return friendly; } };
struct CBaseMonster : CCustomMonster { struct { const CEntityAlive* enemy = nullptr; const CEntityAlive* get_enemy() { return enemy; } } EnemyMan; };

struct CAgentManager { bool known = true; CAgentManager& member() { return *this; } void* get_member(u16) { return known ? this : nullptr; } };
struct Hierarchy { CAgentManager manager; Hierarchy& team(int) { return *this; } Hierarchy& squad(int) { return *this; } Hierarchy& group(int) { return *this; } CAgentManager* get_agent_manager() { return &manager; } };
struct IGame_Level { bool bReady = true, schedulerFlush = false; Hierarchy h; Hierarchy& seniority_holder() { return h; } };
inline IGame_Level level_object; inline IGame_Level* g_pGameLevel = &level_object;
inline IGame_Level& Level() { return level_object; }

struct CRenderDevice { u32 dwTimeGlobal = 10000, dwTimeContinual = 0, dwTimeDelta = 16; Fvector vCameraPosition; bool Paused() { return false; } };
inline CRenderDevice Device;
struct IRender { struct { bool testSphere_dirty(const Fvector& p, float) { return p.z > 0.f; } } ViewBase; };
inline IRender render_object; inline IRender* Render = &render_object;
struct CSheduler { sheduler_priority::overload priority; sheduler_priority::counters priority_counters, priority_period; };
struct CEngine { CSheduler Sheduler; };
inline CEngine Engine;
inline std::string last_log;
#ifdef __GNUC__
__attribute__((format(printf, 1, 2)))
#endif
inline void Msg(const char* f, ...) { char b[2048]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); last_log = b; }
