#pragma once
// As much of the engine as evaluator_answers.cpp and script_property_evaluator_wrapper.cpp need, so that the files
// themselves are tested. run.sh puts an empty header or this one in place of every engine header they include.
#include "../luabind_calls/game.h"
#include <luabind/raw_policy.hpp>
#include <cstdarg>
#include <algorithm>

typedef uint32_t u32;
typedef uint16_t u16;
typedef const char* LPCSTR;
typedef int BOOL;
#define IC inline
#define VERIFY(x)
template <typename T> using xr_vector = std::vector<T>;
template <typename T> T* xr_new() { return new T(); }
template <typename T> void xr_delete(T*& p) { delete p; p = nullptr; }
template <typename T, typename F> T smart_cast(F* p) { return dynamic_cast<T>(p); }

inline std::vector<std::string> messages;
inline void Msg(const char* format, ...)
{
	char line[1024];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	messages.push_back(line);
}

struct shared_str
{
	std::string s;
	shared_str(const char* v = "") : s(v) {}
	size_t size() const { return s.size(); }
	const char* operator*() const { return s.c_str(); }
};
struct Fvector
{
	float x = 0, y = 0, z = 0;
	float distance_to_sqr(const Fvector& o) const { return (x - o.x) * (x - o.x) + (y - o.y) * (y - o.y) + (z - o.z) * (z - o.z); }
};

class CScriptGameObject;
struct CObject
{
	shared_str visual;
	virtual ~CObject() {}
	const shared_str& cNameVisual() const { return visual; }
};
struct CEntityAlive : CObject
{
	u16 id = 0;
	bool alive = true;
	Fvector position;
	CScriptGameObject* script = nullptr;
	u16 ID() const { return id; }
	BOOL g_Alive() const { return alive; }
	const Fvector& Position() const { return position; }
	CScriptGameObject* lua_game_object() const { return script; }
};
struct CInventoryOwner
{
	bool companion = false;
	virtual ~CInventoryOwner() {}
	virtual bool HasInfo(shared_str info) const { return companion && info.s == "npcx_is_companion"; }
};
struct selection { const CEntityAlive* object = nullptr; const CEntityAlive* selected() const { return object; } };
struct CMemoryManager
{
	selection enemies, dangers;
	selection& enemy() { return enemies; }
	selection& danger() { return dangers; }
};
struct movement_manager { bool cover = false; bool in_smart_cover() const { return cover; } };
class CAI_Stalker : public CEntityAlive, public CInventoryOwner
{
public:
	CMemoryManager m_memory;
	movement_manager m_movement;
	bool is_wounded = false, critical = false;
	std::vector<CObject*> feel_touch;
	CMemoryManager& memory() { return m_memory; }
	movement_manager& movement() { return m_movement; }
	bool wounded() const { return is_wounded; }
	bool critically_wounded() { return critical; }
};
struct CGameObject
{
	CAI_Stalker* stalker = nullptr;
	CAI_Stalker* cast_stalker() { return stalker; }
};
struct CScriptActionPlanner
{
	bool ready = false;
	u32 action = 0;
	bool initialized() const { return ready; }
	u32 current_action_id() const { return action; }
};
class CScriptGameObject
{
public:
	CGameObject game;
	u16 id = 0;
	u32 item_state = 0;
	int cls = 0;
	bool sees = false, going = false, strapped = false, unstrapped = false, turning = false;
	CScriptGameObject *active = nullptr, *best = nullptr;
	CScriptActionPlanner planner;
	std::string community = "stalker";
	CGameObject& object() { return game; }
	u16 ID() const { return id; }
	LPCSTR Name() { return "npc"; }
	bool CheckObjectVisibility(const CScriptGameObject*) { return sees; }
	bool is_body_turning() const { return turning; }
	LPCSTR CharacterCommunity() { return community.c_str(); }
	CScriptGameObject* GetActiveItem() { return active; }
	CScriptGameObject* best_weapon() { return best; }
	u32 GetState() { return item_state; }
	int clsid() const { return cls; }
	bool is_weapon_going_to_be_strapped(const CScriptGameObject*) const { return going; }
	bool weapon_strapped() const { return strapped; }
	bool weapon_unstrapped() const { return unstrapped; }
};
inline struct { u32 dwTimeGlobal = 1000; } Device;

namespace ScriptStorage { enum { eLuaMessageTypeError }; }
struct CScriptEngine
{
	lua_State* lua() { return game_state; }
	template <typename... T> void script_log(int, const char* format, T... args) { Msg(format, args...); }
};
struct CAI_Space { CScriptEngine engine; CScriptEngine& script_engine() { return engine; } };
inline CAI_Space& ai() { static CAI_Space space; return space; }
namespace ai_counters
{
	enum { evaluator_script };
	inline int calls = 0;
	struct scope { scope(int) { ++calls; } };
}

struct CPropertyStorage {};
template <typename T>
class CPropertyEvaluator
{
public:
	T* m_object;
	LPCSTR m_evaluator_name = "";
	CPropertyEvaluator(T* object = nullptr, LPCSTR = "") : m_object(object) {}
	virtual ~CPropertyEvaluator() {}
	virtual void setup(T* object, CPropertyStorage*) { m_object = object; }
	virtual bool evaluate() { return false; }
};
