#pragma once
// A small game for the tests: the kinds of classes the engine exports, with the tree's luabind.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <luabind/luabind.hpp>
#include <luabind/adopt_policy.hpp>
#include <luabind/operator.hpp>
#include <luabind/return_reference_to_policy.hpp>
#include <luabind/dependency_policy.hpp>

// Like Fvector: plain data
struct vec
{
	float x, y, z;
	vec& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	vec& set(const vec& v) { return *this = v; }
	vec& add(const vec& v) { x += v.x; y += v.y; z += v.z; return *this; }
	float distance_to(const vec& v) const { return (x - v.x) + (y - v.y) + (z - v.z); }
};

// Like xrTime: plain data with constructors and operators
struct game_time
{
	uint64_t t;
	game_time() : t(7) {}
	explicit game_time(int v) : t(v) {}
	bool operator==(const game_time& o) const { return t == o.t; }
	bool operator<(const game_time& o) const { return t < o.t; }
	int value() const { return int(t); }
};

// Has a destructor, belongs to Lua when made there
struct task
{
	static int alive;
	std::string name;
	task(const char* n) : name(n) { ++alive; }
	task(const task& o) : name(o.name) { ++alive; }
	~task() { --alive; name = "gone"; }
	const char* get() const { return name.c_str(); }
};
inline int task::alive = 0;

inline lua_State* game_state = nullptr;

// Like CScriptGameObject: belongs to the engine
struct game_object
{
	int id;
	vec pos;
	std::string section;
#ifdef USERDATA_SLOT
	luabind::userdata_slot luabind_userdata;
	~game_object()
	{
		if (!luabind_userdata.empty())
			luabind_userdata.release<game_object>(game_state);
	}
#endif
	game_object(int i) : id(i), pos{float(i), 1, 2}, section("sim_default_" + std::to_string(i)) {}
	int ID() const { return id; }
	vec Position() const { return pos; }
	const vec& PositionRef() const { return pos; }
	const char* Section() const { return section.c_str(); }
	const game_object* Self() const { return this; }
	game_object* Same() { return this; }
	void look_at(const vec*) {}
	float see(game_object* o, const vec& at) { return at.x + o->id; }
};

// Like CScriptPropertyEvaluatorWrapper: Lua derives from it, the engine calls it, and it can be handed over
struct evaluator
{
	static int alive;
	game_object* object = nullptr;
	evaluator() { ++alive; }
	virtual ~evaluator() { --alive; }
	void setup(game_object* o) { object = o; }
	virtual bool evaluate() { return false; }
};
inline int evaluator::alive = 0;

struct evaluator_wrapper : evaluator, luabind::wrap_base
{
	bool evaluate() override { return luabind::call_member<bool>(this, "evaluate"); }
	static bool evaluate_static(evaluator* e) { return e->evaluator::evaluate(); }
};

struct planner
{
	std::vector<evaluator*> list;
	void add(int, evaluator* e) { list.push_back(e); }
	~planner() { for (evaluator* e : list) luabind::luabind_delete(e); }
};

inline void* test_allocator(void*, const void* p, size_t size)
{
	if (size)
		return realloc(const_cast<void*>(p), size);
	free(const_cast<void*>(p));
	return nullptr;
}

inline std::vector<game_object*>& objects()
{
	static std::vector<game_object*> o;
	return o;
}
inline game_object* object_by_id(int id) { return size_t(id) < objects().size() ? objects()[id] : nullptr; }
inline game_time now() { return game_time(42); }
inline float use_vec(const vec& v) { return v.x + v.y * 2 + v.z * 4; }

inline int failed_calls = 0;
inline int on_error(lua_State* L)
{
	++failed_calls;
	printf("error: %s\n", lua_tostring(L, -1));
	return 1;
}

inline lua_State* new_game()
{
	using namespace luabind;
	luabind::allocator = &test_allocator;
	lua_State* L = luaL_newstate();
	game_state = L;
	luaJIT_gc_udhint(L);
	luaL_openlibs(L);
	open(L);
	set_pcall_callback(&on_error);
	module(L)[
		class_<vec>("vector")
			.def_readwrite("x", &vec::x).def_readwrite("y", &vec::y).def_readwrite("z", &vec::z)
			.def(constructor<>())
			.def("set", (vec & (vec::*)(float, float, float)) &vec::set, return_reference_to<1>())
			.def("set", (vec & (vec::*)(const vec&)) &vec::set, return_reference_to<1>())
			.def("add", &vec::add, return_reference_to<1>())
			.def("distance_to", &vec::distance_to),
		class_<game_time>("CTime")
			.def(constructor<>()).def(constructor<int>())
			.def(const_self == game_time()).def(const_self < game_time())
			.def("value", &game_time::value),
		class_<task>("task").def(constructor<const char*>()).def(constructor<const task&>()).def("get", &task::get),
		class_<game_object>("game_object")
			.def("id", &game_object::ID).def("position", &game_object::Position)
			.def("position_ref", &game_object::PositionRef).def("section", &game_object::Section)
			.def("const_self", &game_object::Self).def("same", &game_object::Same).def("see", &game_object::see)
			.def("look_at", &game_object::look_at, luabind::dependency<1, 2>()),
		class_<evaluator, evaluator_wrapper>("property_evaluator")
			.def(constructor<>())
			.def_readonly("object", &evaluator::object)
			.def("setup", &evaluator::setup)
			.def("evaluate", &evaluator::evaluate, &evaluator_wrapper::evaluate_static),
		class_<planner>("planner").def(constructor<>()).def("add_evaluator", &planner::add, adopt<3>()),
		def("object_by_id", &object_by_id), def("now", &now), def("use_vec", &use_vec)
	];
	return L;
}

inline void run(lua_State* L, const char* code)
{
	if (luaL_loadstring(L, code) || lua_pcall(L, 0, 0, 0))
	{
		printf("script failed: %s\n", lua_tostring(L, -1));
		exit(1);
	}
}
