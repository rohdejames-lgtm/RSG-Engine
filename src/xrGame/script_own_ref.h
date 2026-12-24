#pragma once
#include <lua.hpp>

// References of the engine to values of the game's Lua state. NOT luaL_ref(L, LUA_REGISTRYINDEX) there: luabind keeps
// references in the registry too and counts them itself (luabind/src/ref.cpp), so both hand out the same numbers and
// one overwrites the value of the other. These live in a table of their own. (A state without luabind, as the script
// workers have, may use luaL_ref.) No engine headers here: the tests build this too.
namespace script_own_ref
{
	// The table on top of the stack
	inline void push_table(lua_State* L)
	{
		static char key;
		lua_pushlightuserdata(L, &key);
		lua_rawget(L, LUA_REGISTRYINDEX);
		if (lua_istable(L, -1))
			return;
		lua_pop(L, 1);
		lua_newtable(L);
		lua_pushlightuserdata(L, &key);
		lua_pushvalue(L, -2);
		lua_rawset(L, LUA_REGISTRYINDEX);
	}

	// Takes the value from the top of the stack
	inline int add(lua_State* L)
	{
		push_table(L);
		lua_insert(L, -2);
		const int ref = luaL_ref(L, -2);
		lua_pop(L, 1);
		return ref;
	}

	inline void remove(lua_State* L, int ref)
	{
		push_table(L);
		luaL_unref(L, -1, ref);
		lua_pop(L, 1);
	}

	// The value on top of the stack, with room for two
	inline void push(lua_State* L, int ref)
	{
		push_table(L);
		lua_rawgeti(L, -1, ref);
		lua_remove(L, -2);
	}
}
