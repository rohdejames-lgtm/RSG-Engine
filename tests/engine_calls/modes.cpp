// The switch while scripts run, the comparison, several states, and what a state keeps
#include "engine.h"

static int failed = 0;
#define CHECK(x) do { if (!(x)) printf("%s:%d: %s\n", __FILE__, __LINE__, #x), ++failed; } while (0)

static void run(lua_State* L, const char* code)
{
	if (luaL_dostring(L, code)) printf("%s\n", lua_tostring(L, -1)), ++failed;
}
static unsigned stat(lua_State* L, int i) { unsigned c = 0; luaJIT_tracestat(L, i, &c); return c; }
static std::string result(lua_State* L)
{
	lua_getglobal(L, "work"); lua_call(L, 0, 1);
	std::string s = lua_tostring(L, -1);
	lua_pop(L, 1);
	return s;
}
static const char* script = R"lua(
	local a, b = object_by_id(5), object_by_id(7)
	function work()
		local s = 0
		for i = 1, 5000 do
			if a:alive() and a:see(b) then s = s + a:memory_time(b) end
			s = s + b:light() + #a:section() + a.health
		end
		return tostring(s)
	end
)lua";

int main()
{
	using namespace script_trace_calls;
	for (int i = 0; i < 40; ++i) things.push_back(new thing(i));
	lua_State* L = new_engine(off);
	run(L, script);

	// Off: as before, and the function is given up for good
	const std::string expected = result(L);
	for (int i = 0; i < 30; ++i) CHECK(result(L) == expected);
	CHECK(helper_calls == 0 && stat(L, -2) == 0 && stat(L, -1) > 0);

	// On: the same function gets another chance
	CHECK(trace_calls.apply(compiled));
	for (int i = 0; i < 30; ++i) CHECK(result(L) == expected);
	CHECK(helper_calls > 100000 && stat(L, -2) > 0 && stat(L, -5) > 0);
	const int traces = luaJIT_param(L, "maxtrace", 8000);
	CHECK(traces == 8000);

	// Off again: no helper runs any more, the limits are the old ones
	CHECK(trace_calls.apply(off));
	helper_calls = 0;
	for (int i = 0; i < 5; ++i) CHECK(result(L) == expected);
	CHECK(helper_calls == 0);
	CHECK(luaJIT_param(L, "maxtrace", 1000) == 1000 && luaJIT_param(L, "maxmcode", 512) == 512 &&
	      luaJIT_param(L, "maxirconst", 500) == 500 && luaJIT_param(L, "maxside", 100) == 100 && luaJIT_param(L, "nonsense", 1) == -1);

	// Comparison: the interpreter's results, and a helper that is wrong is found
	CHECK(trace_calls.apply(compare));
	CHECK(result(L) == expected);
	const int id = 0, faulty = 11;
	CHECK(!strcmp(trace_calls.name(id), "id") && !strcmp(trace_calls.name(faulty), "faulty"));
	run(L, "for i = 1, 30 do object_by_id(i):faulty() object_by_id(i):id() object_by_id(i):moody() object_by_id(i):wounded(false) object_by_id(i):see('x') end");
	CHECK(trace_calls.count(faulty).different == 10 && trace_calls.count(faulty).same == 20 && table_messages == 3);
	CHECK(trace_calls.count(id).same == 30 && trace_calls.count(id).different == 0);
	CHECK(trace_calls.count(10).unknown == 15 && trace_calls.count(10).same == 15);
	CHECK(trace_calls.count(6).same == 0); // wounded(bool) is another function

	// In a finalizer the traces cannot be thrown away, compiled code may lie beneath
	run(L, "u = newproxy(true)");
	lua_getglobal(L, "u"); lua_getmetatable(L, -1);
	static bool in_finalizer = true;
	lua_pushcfunction(L, [](lua_State*) { in_finalizer = trace_calls.apply(compiled); return 0; });
	lua_setfield(L, -2, "__gc"); lua_pop(L, 2);
	run(L, "u = nil collectgarbage() collectgarbage()");
	CHECK(!in_finalizer && trace_calls.mode() == compare);
	CHECK(trace_calls.apply(compiled) && trace_calls.mode() == compiled);

	// Another state has no table, whatever the game's does
	helper_calls = 0;
	lua_State* other = luaL_newstate();
	luaL_openlibs(other);
	lua_register(other, "engine_call", [](lua_State* L) { lua_pushnumber(L, 1); return 1; });
	run(other, "local s = 0 for i = 1, 5000 do s = s + engine_call() end");
	CHECK(helper_calls == 0 && stat(other, -5) == 0 && stat(other, -2) == 0);
	lua_close(other);
	CHECK(result(L) == expected && helper_calls > 0);

	// A thread of the game's state is the game's state
	helper_calls = 0;
	run(L, "co = coroutine.wrap(function() for i = 1, 3 do coroutine.yield(work()) end end) r = co() assert(r == co())");
	CHECK(helper_calls > 0);

	// Compared in a coroutine as well, not in another state, also when the game's is closed already
	CHECK(trace_calls.apply(compare));
	unsigned before = trace_calls.count(id).same;
	run(L, "coroutine.wrap(function() for i = 1, 10 do object_by_id(i):id() end end)()");
	CHECK(trace_calls.count(id).same == before + 10);
	before = trace_calls.count(id).same;
	lua_close(L);
	for (thing* t : things) t->luabind_userdata = luabind::userdata_slot();
	CHECK(luabind::detail::after_call != nullptr);
	{
		using namespace luabind;
		lua_State* late = luaL_newstate();
		luaL_openlibs(late);
		open(late);
		module(late)[class_<thing>("game_object").def("id", &thing::id), def("object_by_id", &object_by_id)];
		run(late, "for i = 1, 10 do object_by_id(i):id() end");
		CHECK(trace_calls.count(id).same == before);
		lua_close(late);
	}

	// The scripts start again
	for (thing* t : things) t->luabind_userdata = luabind::userdata_slot();
	L = new_engine(compiled);
	run(L, script);
	for (int i = 0; i < 5; ++i) CHECK(result(L) == expected);
	CHECK(stat(L, -2) > 0);

	// device() the way GAMMA has it: one userdata for good. Its method and members are read by compiled code
	run(L, "local device_ = device() function device() return device_ end "
	       "function work() local s = 0 for i = 1, 5000 do local d = device() s = s + d:time_global() + d.frame * 2 + d.f_time_delta + time_global() end return tostring(s) end");
	helper_calls = 0;
	const std::string sum = std::to_string(static_cast<long long>(5000 * (500 + 77 * 2 + 16.5 + now)));
	for (int i = 0; i < 5; ++i) CHECK(result(L) == sum);
	CHECK(helper_calls > 5 * 4 * 4500);
	lua_CFunction dispatcher; const void* key; const char* field; unsigned count;
	for (int i = 0; luaJIT_hoststop(L, i, &dispatcher, &key, &field, &count); ++i)
		CHECK(!key || strcmp(static_cast<const luabind::detail::method_rep*>(key)->name, "time_global"));
	// Off and compared
	CHECK(trace_calls.apply(off));
	helper_calls = 0;
	CHECK(result(L) == sum && helper_calls == 0);
	CHECK(trace_calls.apply(compare));
	const int first = trace_calls.size() - 3;
	CHECK(!strcmp(trace_calls.name(first), "time_global"));
	CHECK(result(L) == sum);
	for (int i = 0; i < 3; ++i) CHECK(trace_calls.count(first + i).same == 5000 && !trace_calls.count(first + i).different);
	lua_close(L);
	printf(failed ? "modes: %d checks failed\n" : "modes: ok\n", failed);
	return failed != 0;
}
