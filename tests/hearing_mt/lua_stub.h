#pragma once
// ---- a little of Lua: tables with one field, a registry, a stack
struct lua_table { bool meta = false; bool has = false; double enemy_id = 0; };
struct lua_value { int kind; lua_table* table; double number; }; // 0 nil, 1 table, 2 number, 3 the string "enemy_id"
struct lua_State { std::vector<lua_value> stack; std::vector<lua_table*> registry; size_t writes = 0; };
typedef double lua_Number;
enum { LUA_REGISTRYINDEX = -10000 };
static bool lua_istable(lua_State* L, int) { return L->stack.back().kind == 1; }
static void lua_pushvalue(lua_State* L, int) { L->stack.push_back(L->stack.back()); }
static void lua_xmove(lua_State* from, lua_State* to, int) { to->stack.push_back(from->stack.back()); from->stack.pop_back(); }
static int luaL_ref(lua_State* L, int) { L->registry.push_back(L->stack.back().table); L->stack.pop_back(); return int(L->registry.size()) - 1; }
static void luaL_unref(lua_State* L, int, int ref) { CHECK(L->registry[ref]); L->registry[ref] = nullptr; }
static bool lua_checkstack(lua_State*, int) { return true; }
static void lua_rawgeti(lua_State* L, int, int ref) { CHECK(L->registry[ref]); L->stack.push_back({1, L->registry[ref], 0}); }
static bool lua_getmetatable(lua_State* L, int) { if (!L->stack.back().table->meta) return false; L->stack.push_back({1, nullptr, 0}); return true; }
static void lua_pop(lua_State* L, int n) { while (n--) L->stack.pop_back(); }
static void lua_pushlstring(lua_State* L, const char* s, size_t n) { CHECK(n == 8 && !memcmp(s, "enemy_id", 8)); L->stack.push_back({3, nullptr, 0}); }
static void lua_pushnumber(lua_State* L, double v) { L->stack.push_back({2, nullptr, v}); }
static void lua_pushnil(lua_State* L) { L->stack.push_back({0, nullptr, 0}); }
static void lua_rawset(lua_State* L, int)
{
	const lua_value v = L->stack.back(); L->stack.pop_back();
	CHECK(L->stack.back().kind == 3); L->stack.pop_back();
	lua_table* t = L->stack.back().table;
	t->has = v.kind == 2; t->enemy_id = v.number; ++L->writes;
}
// script_own_ref.h, which needs a real Lua: tests/luabind_calls/ownref.cpp
namespace script_own_ref
{
	static int add(lua_State* L) { return luaL_ref(L, 0); }
	static void remove(lua_State* L, int ref) { luaL_unref(L, 0, ref); }
	static void push(lua_State* L, int ref) { lua_rawgeti(L, 0, ref); }
}
