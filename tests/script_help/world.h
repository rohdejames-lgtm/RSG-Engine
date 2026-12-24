#pragma once
// The tree's LuaJIT and luabind, and the game's own scripts loaded into it (each file a table of its own that falls back
// to _G, as the engine does).
#include "../luabind_calls/game.h"
#include <fstream>
#include <random>
#include <sstream>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

inline std::string scripts_folders[2]; // the merged installation, the game's archives

inline bool read_script(const char* name, std::string& text)
{
	for (const std::string& folder : scripts_folders)
	{
		std::ifstream file(folder + "/" + name + ".script", std::ios::binary);
		if (!file)
			continue;
		std::stringstream all;
		all << file.rdbuf();
		text = all.str();
		return true;
	}
	return false;
}

// script_text(name): for the loader below
inline int script_text(lua_State* L)
{
	std::string text;
	if (!read_script(lua_tostring(L, 1), text))
		return 0;
	lua_pushlstring(L, text.data(), text.size());
	return 1;
}

inline void load_script(lua_State* L, const char* name)
{
	lua_getglobal(L, "load_script");
	lua_pushstring(L, name);
	if (lua_pcall(L, 1, 0, 0))
	{
		printf("%s: %s\n", name, lua_tostring(L, -1));
		exit(1);
	}
}

inline const char* const loader = R"lua(
	function load_script(name)
		local text = assert(script_text(name), "script not found")
		local t = setmetatable({}, { __index = _G })
		t._G = _G
		t.this = t
		rawset(_G, name, t)
		setfenv(assert(loadstring(text, "@" .. name)), t)()
	end
	-- As auto_load of the engine: the name of a script that is not loaded yet loads it
	setmetatable(_G, { __index = function(_, name)
		if type(name) == "string" and name:find("^state_") and script_text(name) then
			load_script(name)
			return rawget(_G, name)
		end
	end })
	bit_and, bit_or, printf, callstack = bit.band, bit.bor, function() end, function() end
)lua";

// What a script says, or nothing if it fails
inline bool ask(lua_State* L, int nargs, bool& failed)
{
	failed = lua_pcall(L, nargs, 1, 0) != 0;
	const bool answer = !failed && lua_toboolean(L, -1);
	lua_pop(L, 1);
	return answer;
}
