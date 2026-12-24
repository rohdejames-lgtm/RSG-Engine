// npc_evaluator_rules.h against the evaluators of the game's state_mgr_movement, _mental and _bodystate scripts: the same
// planner holds both, the script's made as state_mgr_goap makes them and the engine's as script_help_export.cpp does.
// Also the lifetime of evaluators made by the engine and handed to a planner or not, and the ways to register.
#include "world.h"
#include "npc_evaluator_rules.h"
#include <luabind/raw_policy.hpp>
#include <chrono>
#include <map>

using namespace luabind;

enum movement_type { walk = 0, running, stand };
enum mental_state { danger = unsigned(0), free_, panic };
enum body_state { crouch = unsigned(0), standing, no_body = unsigned(-1) };

struct stalker
{
	int number = 0;
	movement_type movement = stand;
	mental_state mental = free_;
	body_state body = standing;
	bool turning = false;
	npc_evaluator::state_goal goal;
	movement_type target_movement_type() const { return movement; }
	mental_state target_mental_state() const { return mental; }
	body_state target_body_state() const { return body; }
	bool is_body_turning() const { return turning; }
	int id() const { return number; }
};

// Like CPropertyEvaluator and its wrapper
struct property_evaluator
{
	static int alive;
	stalker* m_object;
	const char* name;
	property_evaluator(stalker* o = nullptr, const char* n = "") : m_object(o), name(n) { ++alive; }
	virtual ~property_evaluator() { --alive; }
	virtual void setup(stalker* o, int) { m_object = o; }
	virtual bool evaluate() { return false; }
};
int property_evaluator::alive = 0;

struct property_evaluator_wrapper : property_evaluator, wrap_base
{
	property_evaluator_wrapper(stalker* o = nullptr, const char* n = "") : property_evaluator(o, n) {}
	void setup(stalker* o, int s) override { call_member<void>(this, "setup", o, s); }
	static void setup_static(property_evaluator* e, stalker* o, int s) { e->property_evaluator::setup(o, s); }
	bool evaluate() override { return call_member<bool>(this, "evaluate"); }
	static bool evaluate_static(property_evaluator* e) { return e->property_evaluator::evaluate(); }
};

struct npc_values
{
	const stalker* object;
	double movement() const { return double(int(object->target_movement_type())); }
	double mental() const { return double(int(object->target_mental_state())); }
	double body() const { return double(int(object->target_body_state())); }
	bool turning() const { return object->is_body_turning(); }
	const npc_evaluator::state_goal& goal() const { return object->goal; }
};

// Like CScriptPropertyEvaluatorNpc
struct evaluator_npc : property_evaluator
{
	npc_evaluator::kind kind;
	double value;
	bool negate;
	evaluator_npc(npc_evaluator::kind k, double v, bool n) : property_evaluator(nullptr, npc_evaluator::names()[k]), kind(k), value(v), negate(n) {}
	bool evaluate() override
	{
		if (!m_object || (npc_evaluator::needs_goal(kind) && !m_object->goal.known))
			return false;
		return npc_evaluator::holds(kind, value, npc_values{m_object}) != negate;
	}
};

static property_evaluator* make(const char* name, double value, bool negate)
{
	const npc_evaluator::kind kind = npc_evaluator::find(name);
	if (kind == npc_evaluator::unknown)
		return nullptr;
	void* memory = luabind::call_allocator(nullptr, sizeof(evaluator_npc)); // xr_new and luabind use the same heap
	return new (memory) evaluator_npc(kind, value, negate);
}
static property_evaluator* make(const char* name, double value) { return make(name, value, false); }

// Like CActionPlanner, evaluators only
struct action_planner
{
	stalker* m_object = nullptr;
	std::map<int, property_evaluator*> evaluators;
	void setup(stalker* o) { m_object = o; }
	void add_evaluator(int id, property_evaluator* e)
	{
		CHECK(e && !evaluators.count(id));
		evaluators[id] = e;
		e->setup(m_object, 0);
	}
	void remove_evaluator(int id)
	{
		CHECK(evaluators.count(id));
		luabind::luabind_delete(evaluators[id]);
		evaluators.erase(id);
	}
	property_evaluator& evaluator(int id) { return *evaluators[id]; }
	~action_planner() { while (!evaluators.empty()) remove_evaluator(evaluators.begin()->first); }
};

static void set_part(npc_evaluator::state_goal::part& part, const object& wanted)
{
	part = {};
	if (wanted.type() == LUA_TNUMBER)
	{
		part.demanded = true;
		part.value = object_cast<double>(wanted);
	}
}
static void set_state_goal(stalker* npc, const object& movement, const object& mental, const object& body)
{
	set_part(npc->goal.movement, movement);
	set_part(npc->goal.mental, mental);
	set_part(npc->goal.body, body);
	npc->goal.known = true;
}

// The forms of npc_script_flags, distance_to_sqr and the filter with and without arguments
static unsigned flags(lua_State* L, stalker* npc)
{
	if (!npc)
		return luaL_error(L, "npc_script_flags: npc is nil");
	return 1 + npc->number;
}
static float distance(stalker* npc, lua_State* L, stalker* other)
{
	if (!npc || !other)
	{
		luaL_error(L, "distance_to_sqr: object is nil");
		return 0;
	}
	return float(npc->number * 100 + other->number);
}
static int filter_calls[2];
static void filter_on(stalker*, unsigned kinds, double distance) { filter_calls[0] += kinds == 7 && distance == 30; }
static void filter_off(stalker*) { ++filter_calls[1]; }
static unsigned frame() { return 4000000000u; }
static int level_other() { return 5; }

static void register_all(lua_State* L)
{
	module(L)[
		class_<stalker>("stalker").def(constructor<>()).def_readwrite("number", &stalker::number)
			.def("id", &stalker::id).def("target_movement_type", &stalker::target_movement_type)
			.def("target_mental_state", &stalker::target_mental_state).def("target_body_state", &stalker::target_body_state)
			.def("is_body_turning", &stalker::is_body_turning).def("set_state_goal", &set_state_goal)
			.def("distance_to_sqr", &distance, raw<2>())
			.def("set_script_sound_filter", &filter_on).def("set_script_sound_filter", &filter_off),
		class_<property_evaluator, property_evaluator_wrapper>("property_evaluator")
			.def_readonly("object", &property_evaluator::m_object)
			.def(constructor<>()).def(constructor<stalker*>()).def(constructor<stalker*, const char*>())
			.def("setup", &property_evaluator::setup, &property_evaluator_wrapper::setup_static)
			.def("evaluate", &property_evaluator::evaluate, &property_evaluator_wrapper::evaluate_static),
		class_<action_planner>("action_planner").def(constructor<>()).def("setup", &action_planner::setup)
			.def("add_evaluator", &action_planner::add_evaluator, adopt<3>())
			.def("remove_evaluator", &action_planner::remove_evaluator)
			.def("evaluator", &action_planner::evaluator),
		def("npc_script_flags", &flags, raw<1>()),
		def("property_evaluator_npc", (property_evaluator* (*)(const char*, double)) &make, adopt<0>()),
		def("property_evaluator_npc", (property_evaluator* (*)(const char*, double, bool)) &make, adopt<0>())
	];
	module(L, "level")[def("other", &level_other)];
	module(L, "level")[def("frame", &frame)];
}

static bool in_script(lua_State* L, const char* code)
{
	const bool ok = !luaL_loadstring(L, code) && !lua_pcall(L, 0, 1, 0);
	const bool answer = ok && lua_toboolean(L, -1);
	lua_pop(L, 1);
	return answer;
}

// bench.sh: nanoseconds per evaluate() from the engine. hot: again and again. cold: each evaluator once after 32 MB of
// other memory was read, which is closer to the game
static std::vector<char> other_memory(32 << 20, 1);
static volatile int sink;

template <typename Call>
static double cold_ns(int count, Call&& call)
{
	std::vector<double> t;
	for (int r = 0; r < 300; ++r)
	{
		int s = 0;
		for (size_t i = 0; i < other_memory.size(); i += 64)
			s += other_memory[i]++;
		sink = s;
		const auto at = std::chrono::steady_clock::now();
		for (int i = 1; i <= count; ++i)
			call(i);
		t.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - at).count() / count);
	}
	std::sort(t.begin(), t.end());
	return t[t.size() / 2];
}

template <typename Call>
static double hot_ns(lua_State* L, int count, Call&& call)
{
	std::vector<double> t;
	for (int r = 0; r < 200; ++r)
	{
		const auto at = std::chrono::steady_clock::now();
		for (int n = 0; n < 200; ++n)
			for (int i = 1; i <= count; ++i)
				call(i);
		t.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - at).count() / 200 / count);
		lua_gc(L, LUA_GCCOLLECT, 0);
	}
	std::sort(t.begin(), t.end());
	return t[t.size() / 2];
}

static void bench(lua_State* L, action_planner* planner, stalker*, int count)
{
	// Script evaluators that do nothing: what is left is the way from the engine into the script and back
	run(L, R"lua(
		jit.off()
		class "empty" (property_evaluator)
		function empty:__init(name) super(nil, name) end
		function empty:evaluate() return true end
		for i = 1, 17 do
			local e = empty("empty")
			registry_self, registry_function = e, e.evaluate
			planner:add_evaluator(300 + i, e)
		end
		collectgarbage() collectgarbage()
	)lua");
	// The least a call needs: function and self at hand, one pcall
	lua_getglobal(L, "registry_function");
	const int function = luaL_ref(L, LUA_REGISTRYINDEX);
	lua_getglobal(L, "registry_self");
	const int self = luaL_ref(L, LUA_REGISTRYINDEX);
	const auto least = [&](int)
	{
		lua_rawgeti(L, LUA_REGISTRYINDEX, function);
		lua_rawgeti(L, LUA_REGISTRYINDEX, self);
		lua_pcall(L, 1, 1, 0);
		sink = lua_toboolean(L, -1);
		lua_settop(L, 0);
	};
	const auto evaluate = [&](int first) { return [=](int i) { sink = planner->evaluators[first + i]->evaluate(); }; };
	lua_gc(L, LUA_GCSTOP, 0);
	const double cold[] = {cold_ns(count, evaluate(0)), cold_ns(count, evaluate(300)), cold_ns(count, least), cold_ns(count, evaluate(100))};
	lua_gc(L, LUA_GCRESTART, 0);
	const double hot[] = {hot_ns(L, count, evaluate(0)), hot_ns(L, count, evaluate(300)), hot_ns(L, count, least), hot_ns(L, count, evaluate(100))};
	const char* const what[] = {"the game's 17 script evaluators", "script evaluator that returns true", "bare lua_pcall of the same", "evaluators made by the engine"};
	printf("%-38s %8s %8s\n", "ns per evaluate()", "hot", "cold");
	for (int i = 0; i < 4; ++i)
		printf("%-38s %8.1f %8.1f\n", what[i], hot[i], cold[i]);
}

int main(int argc, char** argv)
{
	CHECK(argc >= 3);
	scripts_folders[0] = argv[1];
	scripts_folders[1] = argv[2];
	lua_State* L = luaL_newstate();
	luabind::allocator = &test_allocator;
	luaJIT_gc_udhint(L);
	luaL_openlibs(L);
	open(L);
	set_pcall_callback(&on_error);
	register_all(L);
	lua_register(L, "script_text", &script_text);
	run(L, loader);
	run(L, R"lua(
		move = { walk = 0, run = 1, stand = 2, crouch = 0, standing = 1 }
		anim = { danger = 0, free = 1, panic = 2 }
		function copy_table(dest, src) -- _g.script
			for k, v in pairs(src) do
				if type(v) == "table" then
					dest[k] = {}
					copy_table(dest[k], v)
				else
					dest[k] = v
				end
			end
		end
		-- What state_lib and the actions of these files name while they load
		action_base = property_evaluator
		CSightParams, look, object = {}, {}, {}
		setmetatable(CSightParams, { __index = function() return 0 end })
	)lua");
	for (const char* name : {"state_lib", "state_mgr_movement", "state_mgr_mental", "state_mgr_bodystate"})
		load_script(L, name);
	run(L, R"lua(
		-- { script, class, the call that replaces it }
		list = {
			{ "movement", "movement_stand_now", "movement", move.stand },
			{ "mental", "mental_free_now", "mental", anim.free },
			{ "mental", "mental_danger_now", "mental", anim.danger },
			{ "mental", "mental_panic_now", "mental", anim.panic },
			{ "bodystate", "bodystate_crouch_now", "body", move.crouch },
			{ "bodystate", "bodystate_standing_now", "body", move.standing },
			{ "movement", "movement", "movement_reached", 0 },
			{ "movement", "movement_walk", "want_movement", move.walk },
			{ "movement", "movement_run", "want_movement", move.run },
			{ "movement", "movement_stand", "want_movement", move.stand },
			{ "mental", "mental", "mental_reached", 0 },
			{ "mental", "mental_free", "want_mental", anim.free },
			{ "mental", "mental_danger", "want_mental", anim.danger },
			{ "mental", "mental_panic", "want_mental", anim.panic },
			{ "bodystate", "bodystate", "body_reached", 0 },
			{ "bodystate", "bodystate_crouch", "want_body", move.crouch },
			{ "bodystate", "bodystate_standing", "want_body", move.standing },
		}
		-- Every evaluator of the three files is in the list
		local listed, there = {}, 0
		for _, e in ipairs(list) do listed["eva_state_mgr_" .. e[2]] = true end
		for _, s in ipairs({ "movement", "mental", "bodystate" }) do
			for k in pairs(_G["state_mgr_" .. s]) do
				if type(k) == "string" and k:find("^eva_") then assert(listed[k], k) there = there + 1 end
			end
		end
		for k in pairs(_G) do
			if type(k) == "string" and k:find("^eva_") and not listed[k] then error(k) end
		end
		names = {}
		for name in pairs(state_lib.states) do names[#names + 1] = name end
		table.sort(names)
		function class_of(script, name) return _G["state_mgr_" .. script]["eva_state_mgr_" .. name] end
		npc, st, planner = stalker(), {}, action_planner()
		planner:setup(npc)
		for i, e in ipairs(list) do
			planner:add_evaluator(i, class_of(e[1], e[2])("state_mgr_" .. e[2], st))
			planner:add_evaluator(100 + i, property_evaluator_npc(e[3], e[4]))
			planner:add_evaluator(200 + i, property_evaluator_npc(e[3], e[4], true))
		end
		collectgarbage() collectgarbage()
		-- What the add-on does after state_manager:set_state
		function set_state(i)
			st.target_state = names[i]
			local s = state_lib.states[names[i]]
			npc:set_state_goal(s.movement, s.mental, s.bodystate)
		end
	)lua");
	lua_getglobal(L, "list");
	const int count = int(lua_objlen(L, -1));
	lua_getglobal(L, "names");
	const int states = int(lua_objlen(L, -1));
	lua_pop(L, 2);
	CHECK(count == 17 && states > 100);
	stalker* npc = object_cast<stalker*>(get_globals(L)["npc"]);
	action_planner* planner = object_cast<action_planner*>(get_globals(L)["planner"]);
	const int in_planner = property_evaluator::alive;
	CHECK(in_planner == 3 * count);

	// Every state with every condition of the NPC
	int compared = 0, yes[100] = {}, no[100] = {};
	for (int s = 1; s <= states; ++s)
	{
		lua_getglobal(L, "set_state");
		lua_pushnumber(L, s);
		CHECK(!lua_pcall(L, 1, 0, 0));
		for (int n = 0; n < 3 * 3 * 3 * 2; ++n)
		{
			npc->movement = movement_type(n % 3);
			npc->mental = mental_state(n / 3 % 3);
			npc->body = n / 9 % 3 == 2 ? no_body : body_state(n / 9 % 3);
			npc->turning = n / 27;
			for (int i = 1; i <= count; ++i)
			{
				const bool script = planner->evaluators[i]->evaluate();
				const bool engine = planner->evaluators[100 + i]->evaluate();
				if (script != engine)
				{
					printf("evaluator %d, state %d, npc %d: script %d, engine %d\n", i, s, n, script, engine);
					return 1;
				}
				CHECK(planner->evaluators[200 + i]->evaluate() != script);
				++(script ? yes : no)[i];
				++compared;
			}
		}
	}
	CHECK(!failed_calls);
	for (int i = 1; i <= count; ++i)
		CHECK(yes[i] && no[i]);

	// Without an object or a goal: false, negated or not
	{
		evaluator_npc a(npc_evaluator::movement, 2, false), b(npc_evaluator::movement, 2, true), c(npc_evaluator::movement_reached, 0, true);
		CHECK(!a.evaluate() && !b.evaluate());
		stalker fresh;
		c.setup(&fresh, 0);
		CHECK(!c.evaluate());
	}

	// Lifetime. The planner deletes what it was given; what nobody took is Lua's
	run(L, "planner:remove_evaluator(101) planner:add_evaluator(101, property_evaluator_npc('movement', 2)) collectgarbage() collectgarbage()");
	CHECK(property_evaluator::alive == in_planner);
	run(L, "for i = 1, 1000 do property_evaluator_npc('mental', 1) end collectgarbage() collectgarbage()");
	CHECK(property_evaluator::alive == in_planner);
	run(L, "do local e = property_evaluator_npc('body', 1) local p = action_planner() p:setup(npc) p:add_evaluator(1, e) kept = e end collectgarbage() collectgarbage()");
	CHECK(property_evaluator::alive == in_planner); // the planner is gone and took its evaluator; "kept" is empty, as with a script's
	run(L, "kept = nil collectgarbage()");
	CHECK(in_script(L, "return property_evaluator_npc('nothing', 1) == nil and property_evaluator_npc('movement', 1) ~= nil"));
	CHECK(in_script(L, "return rawget(_G, 'property_evaluator_npc') ~= nil and rawget(_G, 'npc_script_flags') ~= nil"));
	npc->movement = stand;
	CHECK(in_script(L, "return planner:evaluator(101):evaluate() == true"));

	// The registered forms
	CHECK(in_script(L, "npc.number = 3 return npc_script_flags(npc) == 4 and not pcall(npc_script_flags, nil)"));
	CHECK(in_script(L, "local o = stalker() o.number = 9 return npc:distance_to_sqr(o) == 309 and not pcall(npc.distance_to_sqr, npc, nil)"));
	CHECK(in_script(L, "return coroutine.wrap(function() return not pcall(npc_script_flags, nil) and npc_script_flags(npc) == 4 end)()"));
	CHECK(in_script(L, "npc:set_script_sound_filter(7, 30) npc:set_script_sound_filter() return true"));
	CHECK(filter_calls[0] == 1 && filter_calls[1] == 1);
	CHECK(in_script(L, "return level.frame() == 4000000000 and level.other() == 5"));

	if (argc == 4)
		bench(L, planner, npc, count);
	run(L, "planner = nil collectgarbage() collectgarbage()");
	CHECK(property_evaluator::alive == 0);
	lua_close(L);
	printf("evaluators: ok, %d script evaluators, %d states, %d comparisons\n", count, states, compared);
	return 0;
}
