// lua_object_cache: one userdata per engine object (luabind/userdata_slot.hpp).
#define USERDATA_SLOT
#include "game.h"

#define CHECK(x) do { if (!(x)) { printf("slot.cpp:%d: %s\n", __LINE__, #x); exit(1); } } while (0)

static int registry_objects(lua_State* L)
{
	int n = 0;
	lua_pushnil(L);
	while (lua_next(L, LUA_REGISTRYINDEX))
	{
		n += lua_type(L, -1) == LUA_TUSERDATA;
		lua_pop(L, 1);
	}
	return n;
}

int main()
{
	int& enabled = luabind::userdata_slot::enabled;
	CHECK(enabled == 0);
	for (int i = 0; i < 100; ++i)
		objects().push_back(new game_object(i));
	for (int round = 0; round < 2; ++round)
	{
		// The second state must not trust what the objects remember of the first one
		lua_State* L = new_game();
		const int base = registry_objects(L);
		enabled = 0;
		run(L, "assert(not rawequal(object_by_id(1), object_by_id(1)))");
		CHECK(registry_objects(L) == base);
		enabled = 1;
		run(L, "a = object_by_id(1) assert(a == object_by_id(1) and a == a:same()) a.note = {1} assert(object_by_id(1).note[1] == 1)\n"
		       "assert(object_by_id(2).note == nil and object_by_id(2):id() == 2)\n"
		       "assert(not rawequal(a, a:const_self()))\n"
		       "for i = 0, 99 do assert(object_by_id(i):id() == i) end\n"
		       "coroutine.wrap(function() b = object_by_id(99) b.f = 5 end)() collectgarbage() collectgarbage() assert(object_by_id(99).f == 5)");
		CHECK(registry_objects(L) == base + 100);
		// Off in between: new ones again, the kept one comes back afterwards
		enabled = 0;
		run(L, "assert(not rawequal(a, object_by_id(1)) and object_by_id(1).note == nil)");
		enabled = 1;
		run(L, "assert(rawequal(a, object_by_id(1)))");
		// Objects end and others take their memory
		for (int k = 0; k < 2000; ++k)
		{
			const int i = 1 + k % 99;
			delete objects()[i];
			objects()[i] = new game_object(i);
			run(L, "for i = 1, 99 do local o = object_by_id(i) assert(o:id() == i) if i ~= 0 and o.k and o.k ~= i then error('foreign') end o.k = i end");
			if (k % 50 == 0)
				lua_gc(L, LUA_GCCOLLECT, 0);
		}
		CHECK(registry_objects(L) == base + 100);
		if (round)
			for (game_object* o : objects())
				delete o;
		CHECK(registry_objects(L) == (round ? base : base + 100));
		lua_close(L);
	}
	puts("one userdata per object: ok");
}
