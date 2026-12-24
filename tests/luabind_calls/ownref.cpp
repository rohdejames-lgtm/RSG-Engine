// References of the engine beside those of luabind in one state (src/xrGame/script_own_ref.h): nobody's value is
// overwritten. "old" shows the fault of luaL_ref in the registry.
#include <luabind/luabind.hpp>
#include <luabind/detail/ref.hpp>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include "script_own_ref.h"

int main(int argc, char** argv)
{
	const bool old = argc > 1 && !strcmp(argv[1], "old");
	lua_State* L = luaL_newstate();
	luabind::open(L);
	std::map<int, int> theirs, ours;
	std::mt19937 random(7);
	int wrong = 0, value = 0;
	const auto get = [&](bool mine, int ref) {
		if (mine && !old) script_own_ref::push(L, ref); else lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
		const int v = lua_istable(L, -1) ? (lua_rawgeti(L, -1, 1), int(lua_tonumber(L, -1))) : -1;
		lua_settop(L, 0);
		return v;
	};
	for (int step = 0; step < 20000; ++step)
	{
		const bool mine = random() & 1;
		std::map<int, int>& refs = mine ? ours : theirs;
		if (refs.size() < 200 && random() % 3)
		{
			lua_newtable(L);
			lua_pushinteger(L, ++value);
			lua_rawseti(L, -2, 1);
			const int ref = !mine ? luabind::detail::ref(L) : old ? luaL_ref(L, LUA_REGISTRYINDEX) : script_own_ref::add(L);
			refs[ref] = value;
		}
		else if (!refs.empty())
		{
			const auto i = std::next(refs.begin(), random() % refs.size());
			if (!mine) luabind::detail::unref(L, i->first);
			else if (old) luaL_unref(L, LUA_REGISTRYINDEX, i->first);
			else script_own_ref::remove(L, i->first);
			refs.erase(i);
		}
		if (lua_gettop(L)) { printf("stack not empty\n"); return 2; }
		if (step % 100 == 0)
		{
			for (const auto& r : theirs) wrong += get(false, r.first) != r.second;
			for (const auto& r : ours) wrong += get(true, r.first) != r.second;
		}
		if (old && wrong) break;
	}
	printf("%s: %d wrong values\n", old ? "luaL_ref in the registry" : "own table", wrong);
	return (wrong != 0) != old;
}
