// Does the trace recorder stop trying? 2000 functions that call a C function, more than it used to remember.
#include <cstdio>
#include "lua.hpp"

int main()
{
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	lua_pushcfunction(L, [](lua_State*) { return 0; });
	lua_setglobal(L, "engine_call");
	const auto run = [&](const char* code) { if (luaL_dostring(L, code)) { printf("%s\n", lua_tostring(L, -1)); return false; } return true; };
	if (!run("f = {} for i = 1, 2000 do f[i] = loadstring('return function() local a = ' .. i .. ' engine_call() return a end')() end"
	         " function many() local s = 0 for i = 1, #f do s = s + f[i]() end return s end jit.off(many)"))
		return 1;
	unsigned int before = 0, count = 0, last = 0;
	for (int part = 0; part < 5; ++part)
	{
		if (!run("for i = 1, 20000 do many() end"))
			return 1;
		luaJIT_tracestat(L, -3, &count);
		last = count - before;
		printf("part %d: %u recordings started for 40 million calls\n", part + 1, last);
		before = count;
	}
	for (int i = -3; const char* name = luaJIT_tracestat(L, i, &count); ++i)
		if (count)
			printf("%8u %s\n", count, name);
	lua_close(L);
	if (last > 5000)
		return printf("traces: still recording\n"), 1;
	return printf("traces: ok\n"), 0;
}
