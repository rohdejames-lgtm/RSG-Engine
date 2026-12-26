// Nanoseconds per call between Lua and C++, for a comparison of two states of the tree (bench.sh).
// hot: one operation in a loop, everything in the cache. cold: 16 different members, one use each, after 8 MB of other
// memory was read, which is closer to the game, where the profile shows most of the time in cache misses.
#include "game.h"
#include <luabind/functor.hpp>
#include <algorithm>
#include <chrono>

struct wide
{
	int v[32] = {1};
	template<int N> int method() const { return v[N & 31] + N; }
	template<int N> int method1(int a) { return v[N & 31] + a; }
	int three(int a, float b, const char* c) { return a + int(b) + c[0]; }
	int over(int a) { return a; }
	int over(const char* a) { return a[0]; }
	int over(const wide* w, int a) const { return w->v[0] + a; }
	int over(const vec& a) { return int(a.x); }
	int with(const wide* w) const { return w->v[0]; }
	wide* self() { return this; }
};
struct wide_child : vec, wide {};

static std::string names[4][64];

template<int... N>
static void define(luabind::class_<wide>& c, std::integer_sequence<int, N...>)
{
	(void(std::move(c).def(names[0][N].c_str(), &wide::method<N>)), ...);
	(void(std::move(c).def(names[1][N].c_str(), &wide::method1<N>)), ...);
	(void(std::move(c).property(names[2][N].c_str(), &wide::method<N>)), ...);
}

struct kinds {};
static luabind::value_vector constants()
{
	luabind::value_vector v;
	for (int i = 0; i < 64; ++i)
		v.push_back(luabind::value(names[3][i].c_str(), i));
	return v;
}

using clock_type = std::chrono::steady_clock;
static double ns_since(clock_type::time_point t) { return std::chrono::duration<double, std::nano>(clock_type::now() - t).count(); }

static std::vector<char> other(8 << 20, 1);
static volatile int sink;
static void evict()
{
	int s = 0;
	for (size_t i = 0; i < other.size(); i += 64)
		s += other[i]++;
	sink = s;
}

static double best(std::vector<double>& t) { std::sort(t.begin(), t.end()); return t[t.size() / 4]; }

int main(int argc, char** argv)
{
	using namespace luabind;
#ifdef NEAR_TABLES
	luabind::detail::near_tables = !(argc > 1 && !strcmp(argv[1], "off")); // lua_near_tables
#endif
	for (int i = 0; i < 100; ++i)
		objects().push_back(new game_object(i));
	lua_State* L = new_game();
	for (int i = 0; i < 64; ++i)
	{
		const char* prefix[4] = {"m", "n", "p", "action_"};
		for (int k = 0; k < 4; ++k)
			names[k][i] = prefix[k] + std::to_string(i);
	}
	class_<wide> c("wide");
	std::move(c).def(constructor<>()).def("three", &wide::three).def("with", &wide::with).def("self", &wide::self)
		.def("over", (int (wide::*)(int)) &wide::over).def("over", (int (wide::*)(const char*)) &wide::over)
		.def("over", (int (wide::*)(const vec&)) &wide::over).def("over", (int (wide::*)(const wide*, int) const) &wide::over);
	define(c, std::make_integer_sequence<int, 64>());
	module(L)[std::move(c)];
	module(L)[class_<kinds>("kinds").enum_("e")[constants()]];
	module(L)[
		class_<wide_child, bases<vec, wide>>("wide_child").def(constructor<>())
	];
	run(L, R"lua(
		class "script_class" (property_evaluator)
		function script_class:__init() super() self.field = 1 end
		function script_class:method() return true end
		function script_class:evaluate() return true end
		function callback(a, b) return true end
		script_object = script_class()
		-- A script file: its globals are in a table of its own that falls back to _G
		script = setmetatable({}, {__index = _G})
		function hot(body, n)
			local f = setfenv(assert(loadstring("local w, c, o, v, s = wide(), wide_child(), object_by_id(5), vector():set(1, 2, 3), script_object "
				.. "return function(n) for i = 1, n do " .. body .. " end end")), script)()
			jit.off(f)
			return f
		end
		function cold(pattern)
			local t = {}
			for i = 0, 15 do t[#t + 1] = (pattern:gsub("#", tostring(i * 7 % 64))) end
			local f = setfenv(assert(loadstring("local w, c, o, v, s, x = wide(), wide_child(), object_by_id(5), vector():set(1, 2, 3), script_object "
				.. "return function() " .. table.concat(t, " ") .. " end")), script)()
			jit.off(f)
			return f
		end
	)lua");
	lua_gc(L, LUA_GCCOLLECT, 0);

	const auto time_hot = [&](const char* body)
	{
		const int n = 20000;
		functor<void> f = call_function<functor<void>>(L, "hot", body);
		std::vector<double> t;
		for (int r = 0; r < 60; ++r)
		{
			const auto at = clock_type::now();
			f(n);
			t.push_back(ns_since(at) / n);
			lua_gc(L, LUA_GCCOLLECT, 0);
		}
		return best(t);
	};
	const auto time_cold = [&](const char* body)
	{
		functor<void> f = call_function<functor<void>>(L, "cold", body);
		f();
		lua_gc(L, LUA_GCSTOP, 0);
		std::vector<double> t;
		for (int r = 0; r < 400; ++r)
		{
			evict();
			const auto at = clock_type::now();
			f();
			t.push_back(ns_since(at) / 16);
		}
		lua_gc(L, LUA_GCRESTART, 0);
		return best(t);
	};
	const double loop = time_hot("");
	struct { const char* name; const char* hot; const char* cold; } const tests[] = {
		{"property read", "local x = w.p40", "x = w.p#"},
		{"vector component read", "local x = v.y", nullptr},
		{"inherited property read", "local x = c.p40", "x = c.p#"},
		{"method lookup only", "local x = w.m40", "x = w.m#"},
		{"method, 0 arguments", "w:m40()", "w:m#()"},
		{"inherited method, 0 arguments", "c:m40()", "c:m#()"},
		{"method, 1 argument", "w:n40(i)", "w:n#(5)"},
		{"method, 3 arguments", "w:three(i, 2, 'c')", nullptr},
		{"method, object argument", "w:with(w)", nullptr},
		{"overloaded, 1 of 3 by number", "w:over(i)", nullptr},
		{"overloaded, 1 of 3 by vector", "w:over(v)", nullptr},
		{"returning an object", "local x = w:self()", nullptr},
		{"returning a vector", "local x = o:position()", nullptr},
		{"enum value (stalker_ids.action_..)", "local x = kinds.action_40", "x = kinds.action_#"},
		{"missing enum value", "local x = kinds.nothing", nullptr},
		{"field of a Lua class object", "local x = s.field", nullptr},
		{"missing field of a Lua class object", "local x = s.missing", "x = s.missing#"},
		{"field write of a Lua class object", "s.field = i", nullptr},
		{"method of a Lua class object", "s:method()", nullptr},
		{"property write", "v.y = 1", nullptr},
	};
	printf("%-38s %8s %8s\n", "ns per operation", "hot", "cold");
	for (const auto& t : tests)
	{
		printf("%-38s %8.1f", t.name, time_hot(t.hot) - loop);
		if (t.cold)
			printf(" %8.1f", time_cold(t.cold));
		printf("\n");
	}

	const auto time_engine = [&](const char* name, auto&& call)
	{
		std::vector<double> t;
		for (int r = 0; r < 60; ++r)
		{
			const auto at = clock_type::now();
			for (int i = 0; i < 5000; ++i)
				call();
			t.push_back(ns_since(at) / 5000);
			lua_gc(L, LUA_GCCOLLECT, 0);
		}
		printf("%-38s %8.1f\n", name, best(t));
	};
	run(L, "jit.off()");
	functor<bool> callback = object_cast<functor<bool>>(get_globals(L)["callback"]);
	evaluator* e = object_cast<evaluator*>(get_globals(L)["script_object"]);
	time_engine("engine calls evaluator:evaluate()", [&] { e->evaluate(); });
	time_engine("engine calls callback(object, object)", [&] { bool b = callback(objects()[1], objects()[2]); (void)b; });

	// Many functions that cannot be compiled: the recorder starts, meets a C function and gives up
	run(L, R"lua(
		jit.on()
		functions = {}
		for i = 1, 2000 do functions[i] = loadstring("return function(o) local a = " .. i .. " return o:id() end")() end
		function many() local o, f = object_by_id(1), functions for i = 1, #f do f[i](o) end end
	)lua");
	for (int part = 0; part < 4; ++part)
	{
		const auto at = clock_type::now();
		for (int i = 0; i < 1000; ++i)
			call_function<void>(L, "many");
		printf("2000 functions with a C call, round %d   %7.1f\n", part + 1, ns_since(at) / 2e6);
	}
}
