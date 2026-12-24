// Samples from another thread (luaJIT_profile_tick) while scripts run: results stay right, samples reach the right
// functions, and the state may be closed at any time. LuaJIT as in the tree, with its pthread locks for Linux.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
extern "C"
{
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "luajit.h"
}
#include <mutex>

// add_caller as in src/xrGame/prof_lua.cpp, with the little it needs of the engine
typedef unsigned int u32;
typedef char string256[256];
#define xr_sprintf snprintf
static u32 GetCurrentThreadId() { return 1; }
namespace prof_sampler { static u32 game_thread = 0; }
static std::mutex lines_lock;
static std::map<std::string, u32> callers;
static u32 main_thread = 1;
#include "add_caller.inc"

static std::map<std::string, int> functions;
static int states[128], with_caller;

static void sample(void*, lua_State* L, int samples, int state)
{
	char file[LUA_IDSIZE];
	int first, at;
	while (luaJIT_profile_trace(L, file, &first, &at))
	{
		++functions[std::string(file) + ":" + std::to_string(first)];
		++states['N'];
	}
	lua_Debug ar;
	if (!samples)
		return;
	if (!lua_getstack(L, 0, &ar) || !lua_getinfo(L, "Sln", &ar))
		return;
	functions[std::string(ar.short_src) + ":" + std::to_string(ar.linedefined)] += samples;
	states[state & 127] += samples;
	with_caller += samples;
	add_caller(L, samples);
}

static const char* const script = R"(
local function heavy(t)          -- line 2
  local s = 0
  for i = 1, 400 do s = (s * 31 + i) % 1000003; t[i % 7] = s end
  return s
end
local function light(t)          -- line 7
  local s = 0
  for i = 1, 100 do s = (s * 31 + i) % 1000003; t[i % 7] = s end
  return s
end
local sum, t = 0, {}
for n = 1, rounds do
  sum = (sum + heavy(t) + light(t) + #tostring(n)) % 1000003
end
return sum
)";

static double run(bool jit, int rounds, bool sampled, bool close_early)
{
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	if (!jit)
		luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
	lua_pushinteger(L, rounds);
	lua_setglobal(L, "rounds");
	if (sampled)
		luaJIT_profile_start(L, "x", sample, nullptr);
	if (luaL_loadbuffer(L, script, strlen(script), "=s") || lua_pcall(L, 0, 1, 0))
	{
		printf("%s\n", lua_tostring(L, -1));
		exit(1);
	}
	const double r = lua_tonumber(L, -1);
	if (!close_early)
		luaJIT_profile_stop(L);
	lua_close(L);
	return r;
}

int main()
{
	std::atomic<bool> end{false};
	std::thread sampler([&]
	{
		while (!end)
		{
			std::this_thread::sleep_for(std::chrono::microseconds(200));
			luaJIT_profile_tick();
		}
	});
	int failed = 0;
	for (int jit = 0; jit < 2; ++jit)
	{
		functions.clear();
		callers.clear();
		with_caller = 0;
		memset(states, 0, sizeof(states));
		const int rounds = jit ? 400000 : 100000;
		const double plain = run(jit, rounds, false, false), with = run(jit, rounds, true, false);
		int total = 0;
		for (auto& f : functions)
			total += f.second;
		printf("%s: result %s, %d samples (I %d, N %d, C %d, G %d)", jit ? "compiled" : "interpreted",
			plain == with ? "same" : "DIFFERENT", total, states['I'], states['N'], states['C'], states['G']);
		for (auto& f : functions)
			printf(", %s %.0f%%", f.first.c_str(), 100.0 * f.second / total);
		printf("\n");
		failed += plain != with || total < 50;
		// Every sample has a caller; the functions stand below the script's main part, named as the caller knows them
		int called = 0, heavy = 0;
		for (auto& c : callers)
		{
			called += c.second;
			heavy += c.first == "M ?:0:s|heavy:2:s" ? c.second : 0;
			failed += c.first.compare(0, 7, "M ?:0:s") != 0;
		}
		failed += called != with_caller || heavy != (jit ? heavy : functions["s:2"]);
		// 400 to 100 steps, but not equally fast ones: measured 3.0 to 4.1 to 1. Samples given to the wrong function
		// would come out near 1 to 1
		failed += functions["s:2"] < 2 * functions["s:7"] || functions["s:2"] > 6 * functions["s:7"];
	}
	const double small = run(true, 300, false, false);
	for (int i = 0; i < 400; ++i)
		failed += run(true, 300, true, true) != small;
	end = true;
	sampler.join();
	failed += luaJIT_profile_running();
	printf(failed ? "lua samples: FAILED\n" : "lua samples: ok\n");
	return failed != 0;
}
