// auto_load of the script engine (cut out of script_engine.cpp by run.sh) with a stand-in for the engine: a name without
// a script is asked for once, a script that exists is loaded at its first use, unload() forgets.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include "lua.hpp"

typedef const char* LPCSTR;
static lua_State* state;
struct CScriptEngine
{
	std::set<std::string> no_files, files;
	int asked = 0;
	lua_State* lua() { return state; }
	void process_file_if_exists(LPCSTR name, bool)
	{
		++asked;
		if (no_files.count(name))
			return;
		if (!files.count(name))
		{
			no_files.insert(name);
			return;
		}
		lua_newtable(state);
		lua_setglobal(state, name);
	}
	bool no_file_exists(LPCSTR name) { return no_files.count(name) != 0; }
	void setup_auto_load();
	void unload();
};
struct space { CScriptEngine engine; CScriptEngine& script_engine() { return engine; } };
static space& ai() { static space s; return s; }
#include "auto_load.inl"
void CScriptEngine::unload() { no_files.clear(); clear_absent_names(state); }

static int failed;
static void check(const char* code, int asked)
{
	const int before = ai().engine.asked;
	if (luaL_loadstring(state, code) || lua_pcall(state, 0, 1, 0))
		printf("failed: %s\n", lua_tostring(state, -1)), ++failed;
	else if (!lua_toboolean(state, -1) || ai().engine.asked - before != asked)
		printf("failed: %s (asked %d)\n", code, ai().engine.asked - before), ++failed;
	lua_settop(state, 0);
}

int main()
{
	for (int round = 0; round < 2; ++round)
	{
		state = luaL_newstate();
		luaL_openlibs(state);
		CScriptEngine& e = ai().engine;
		e.setup_auto_load();
		lua_settop(state, 0);
		e.files = {"there"};
		check("return nothing == nil", 1);
		check("return nothing == nil and _G.nothing == nil and _G['nothing'] == nil", 0);
		check("local n = 0 for i = 1, 100000 do if nothing then n = n + 1 end end return n == 0", 0);
		check("script = setmetatable({}, {__index = _G}) return script.nothing == nil and script.print == print", 0);
		check("return type(there) == 'table' and there == _G.there", 1);
		check("nothing = 5 return nothing == 5 and script.nothing == 5", 0);
		check("nothing = nil return nothing == nil", 0);
		check("return _G[1] == nil and _G[1] == nil and _G['1'] == nil and _G['1'] == nil", 3);
		check("return _G[1] == nil and _G[true] == nil and _G[{}] == nil", 1);
		check("return _G['nothing\\0x'] == nil and _G['nothing\\0x'] == nil", 1);
		check("return rawget(_G, 'nothing') == nil and getmetatable(_G).__index(_G, 'nothing') == nil", 1);
		check("return getmetatable(_G).__index({nothing = 7}, 'nothing') == 7", 1);
		check("collectgarbage() collectgarbage() return nothing == nil", 0);
		e.files.insert("nothing"); // as before: not seen until unload
		check("return nothing == nil", 0);
		e.unload();
		check("return type(nothing) == 'table' and other == nil", 2);
		check("return other == nil and other == nil", 0);
		lua_close(state);
		e.no_files.clear();
	}
	printf(failed ? "auto_load: %d failed\n" : "auto_load: ok\n", failed);
	return failed != 0;
}
