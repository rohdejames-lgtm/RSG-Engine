// random <first seed> <seeds> <rounds>: the scripts of random.lua, once interpreted and once with compiled engine calls
#include "engine.h"
#include <fstream>
#include <sstream>

static std::vector<std::string> lines(lua_State* L, int index)
{
	std::vector<std::string> v;
	for (int i = 1;; ++i)
	{
		lua_rawgeti(L, index, i);
		const char* s = lua_tostring(L, -1);
		if (!s) return lua_pop(L, 1), v;
		v.push_back(s);
		lua_pop(L, 1);
	}
}
struct outcome { std::vector<std::string> transcript, texts; unsigned recorded = 0, compiled = 0, helpers = 0; };

static void destroy(lua_State* L, int id)
{
	thing* t = object_by_id(id);
	if (!t->luabind_userdata.empty() && !t->luabind_userdata.dead())
		t->luabind_userdata.release<thing>(L);
	t->luabind_userdata.set_dead();
	t->gone = true;
}

static outcome run(const std::string& script, int seed, int rounds, int mode)
{
	for (thing* t : things) delete t;
	things.clear();
	for (int i = 0; i < 40; ++i) things.push_back(new thing(i));
	now = 1000; engine_log.clear(); helper_calls = 0;
	luabind::userdata_slot::enabled = seed & 1;
	luabind::dead_objects::raise = seed >> 1 & 1;
	lua_State* L = new_engine(mode);
	lua_register(L, "destroy", [](lua_State* L) { destroy(L, lua_tointeger(L, 1)); return 0; });
	lua_register(L, "advance", [](lua_State* L) { now += lua_tointeger(L, 1); return 0; });
	lua_register(L, "take_log", [](lua_State* L) { lua_pushstring(L, engine_log.c_str()); engine_log.clear(); return 1; });
	outcome o;
	if (luaL_loadbuffer(L, script.data(), script.size(), "=random.lua")) printf("%s\n", lua_tostring(L, -1)), exit(1);
	lua_pushinteger(L, seed); lua_pushinteger(L, rounds);
	if (lua_pcall(L, 2, 2, 0)) printf("seed %d mode %d: %s\n", seed, mode, lua_tostring(L, -1)), exit(1);
	o.transcript = lines(L, lua_gettop(L) - 1);
	o.texts = lines(L, lua_gettop(L));
	luaJIT_tracestat(L, -5, &o.recorded);
	luaJIT_tracestat(L, -2, &o.compiled);
	o.helpers = helper_calls;
	if (mode == script_trace_calls::compare)
		for (int i = 0; i < trace_calls.size(); ++i)
			if (trace_calls.count(i).different) printf("seed %d: %s differs\n", seed, trace_calls.name(i)), exit(1);
	lua_settop(L, 0);
	lua_close(L);
	for (thing* t : things) t->luabind_userdata = luabind::userdata_slot();
	return o;
}

int main(int argc, char** argv)
{
	const int first = argc > 1 ? atoi(argv[1]) : 1, seeds = argc > 2 ? atoi(argv[2]) : 40, rounds = argc > 3 ? atoi(argv[3]) : 1500;
	std::string path = __FILE__;
	std::ifstream file(path.substr(0, path.rfind('/')) + "/random.lua");
	std::stringstream s; s << file.rdbuf();
	unsigned long long results = 0, helpers = 0, recorded = 0, compiled = 0;
	for (int seed = first; seed < first + seeds; ++seed)
	{
		const outcome a = run(s.str(), seed, rounds, 0);
		for (int mode = 1; mode <= 2; ++mode)
		{
			const outcome b = run(s.str(), seed, rounds, mode);
			for (size_t i = 0; i < a.transcript.size() || i < b.transcript.size(); ++i)
				if (i >= a.transcript.size() || i >= b.transcript.size() || a.transcript[i] != b.transcript[i])
				{
					printf("seed %d mode %d line %zu\n  interpreted: %s\n  compiled:    %s\n", seed, mode, i,
						i < a.transcript.size() ? a.transcript[i].c_str() : "-", i < b.transcript.size() ? b.transcript[i].c_str() : "-");
					const size_t f = a.transcript[i].find(" f");
					if (f != std::string::npos) printf("%s\n", a.texts[atoi(a.transcript[i].c_str() + f + 2) - 1].c_str());
					return 1;
				}
			if (mode == 1) helpers += b.helpers, recorded += b.recorded, compiled += b.compiled;
		}
		results += a.transcript.size();
	}
	printf("random: %d seeds, %llu results the same; compiled code: %llu traces, %llu engine calls in them, helpers called %llu times\n", seeds, results, compiled, recorded, helpers);
	return !(compiled && recorded && helpers > results);
}
