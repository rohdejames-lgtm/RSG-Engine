// The counters of ai_counters 1 (src/xrGame/lua_counters_core.h) against numbers that are known.
#include "game.h"
#include "lua_counters_core.h"
#include <chrono>
#include <luabind/functor.hpp>

static unsigned long long ticks()
{
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

#define CHECK(x) do { if (!(x)) { printf("count.cpp:%d: %s\n", __LINE__, #x); exit(1); } } while (0)

static int next_ref(lua_State* L)
{
	lua_pushboolean(L, 1);
	const int ref = luabind::detail::ref(L);
	luabind::detail::unref(L, ref);
	return ref;
}

int main()
{
	for (int i = 0; i < 3; ++i)
		objects().push_back(new game_object(i));
	lua_State* L = new_game();
	run(L, "function outer(o) local p = o:position() local q = vector():set(p) return o:see(o, q) end\n"
	       "class 'looks' (property_evaluator) function looks:__init() super() end\n"
	       "function looks:evaluate() local t = {1, 2, 3} for i = 1, 10 do t[i] = object_by_id(1) end return true end\n"
	       "plan = planner() for i = 1, 4 do plan:add_evaluator(i, looks()) end\n"
	       "function nested(p) return 1 end");
	planner* p = luabind::object_cast<planner*>(luabind::get_globals(L)["plan"]);

	lua_counters_core::start(L, &ticks);
	const luaJIT_GCCount& gc = lua_counters_core::current().gc;
	for (int i = 0; i < 100; ++i)
		luabind::call_function<float>(L, "outer", objects()[1]);
	for (int i = 0; i < 50; ++i)
		for (evaluator* e : p->list)
			CHECK(e->evaluate());

	// 100 times: the object, its position, a vector. 200 times: ten objects and a table
	CHECK(gc.udata == 100 * 3 + 200 * 10);
	CHECK(gc.tab == 200);
	CHECK(gc.bytes >= gc.udata_bytes + gc.tab_bytes + gc.func_bytes + gc.str_bytes);
	CHECK(gc.steps[0] > 0 && gc.steps[1] == 0);
	lua_gc(L, LUA_GCSTEP, 10);
	CHECK(gc.steps[1] > 0 && !gc.asked);
	lua_gc(L, LUA_GCCOLLECT, 0);
	CHECK(gc.atomics[1] > 0 && gc.walked > 0 && gc.cycles > 0);

	const auto& callees = lua_counters_core::current().callees;
	CHECK(callees.size() == 2);
	unsigned long long sum = 0;
	for (const auto& i : callees)
	{
		CHECK(i.second.calls == (i.second.name.find(":1") != std::string::npos ? 100u : 200u));
		sum += i.second.bytes;
	}
	CHECK(sum <= gc.bytes && sum > gc.bytes * 9 / 10);
	luabind::detail::class_registry* r = luabind::detail::class_registry::get_registry(L);
	r->for_each_class([](luabind::detail::class_rep& c)
	{
		if (!strcmp(c.name(), "game_object"))
			CHECK(c.made[0] == 100 + 2000 && !c.made[1] && !c.made[2]);
		if (!strcmp(c.name(), "vector"))
			CHECK(c.made[0] == 0 && c.made[1] == 100 && c.made[2] == 100);
	});
	lua_counters_core::report([](const char* line) { puts(line); }, 50, 1e9);
	CHECK(gc.udata == 0);

	lua_counters_core::stop();
	run(L, "for i = 1, 100 do vector() end");
	luabind::call_function<float>(L, "outer", objects()[1]);
	CHECK(gc.udata == 0 && gc.bytes == 0 && lua_counters_core::current().callees.empty());
	r->for_each_class([](luabind::detail::class_rep& c) { CHECK(c.made[0] + c.made[1] + c.made[2] == 0); });

	// Own fields and dependencies of objects without finalizer: every registry place comes back,
	// also when the coroutine that made the field is long gone
	run(L, "collectgarbage() collectgarbage()");
	const int before = next_ref(L);
	run(L, "local v = vector() for i = 1, 20000 do local o = object_by_id(1) o.field = i o:look_at(v) vector().field = o\n"
	       "if i % 100 == 0 then coroutine.wrap(function() for k = 1, 10 do vector().field = {k} object_by_id(k % 3):look_at(v) end end)() end end\n"
	       "collectgarbage() collectgarbage() collectgarbage()");
	lua_settop(L, 0);
	int used = 0;
	lua_pushnil(L);
	while (lua_next(L, LUA_REGISTRYINDEX))
	{
		used += lua_type(L, -1) == LUA_TTABLE;
		lua_pop(L, 1);
	}
	printf("registry: next place %d before, %d tables in use after\n", before, used);
	CHECK(used < 200);
	lua_close(L);
	puts("counters: ok");
}
