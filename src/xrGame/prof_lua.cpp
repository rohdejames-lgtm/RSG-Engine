#include "pch_script.h"
#include "prof_lua.h"
#include "ai_space.h"
#include "script_engine.h"
#include "script_trace_selftest.h"
#include "../xrEngine/prof_sampler.h"
#include "../xrEngine/xr_ioconsole.h"
#include "../xrEngine/xr_ioc_cmd.h"
#include <mutex>
#include <string>
#include <unordered_map>

namespace script_trace_calls // script_trace_calls.h
{
	void report();
}

extern "C"
{
#include "luajit.h"
extern const char lj_vm_asm_begin[];
}

// The script side of the sampling profiler. The sampler only says "a sample was inside Lua" (luaJIT_profile_tick);
// LuaJIT then calls script_sample before the next interpreted instruction, where the state may be read. Compiled code
// is not interrupted, its samples ('N') count for the function and line where the running trace starts.
namespace
{
std::mutex lines_lock;
std::unordered_map<std::string, u32> lines; // state, line, first line of the function, function, file
std::unordered_map<std::string, u32> callers; // thread, then the functions from the one the engine called on
u32 main_thread = 0;

void add(int state, int line, int first, const char* function, const char* file, int samples)
{
	string512 key;
	xr_sprintf(key, sizeof(key), "%c %d %d %s %s", state, line, first, function, file);
	std::lock_guard<std::mutex> guard(lines_lock);
	lines[key] += samples;
}

// Which callback a sample belongs to: the outermost functions of the stack, "M name:first line:file|name:first line:file"
void add_caller(lua_State* L, int samples)
{
	const int most = 5;
	lua_Debug ar;
	int depth = 0;
	while (lua_getstack(L, depth, &ar))
		++depth;
	const u32 thread = GetCurrentThreadId();
	std::string key(1, thread == prof_sampler::game_thread ? 'G' : thread == main_thread ? 'M' : 'O');
	for (int level = depth - 1, found = 0; level >= 0 && found < most; --level)
	{
		if (!lua_getstack(L, level, &ar) || !lua_getinfo(L, "Sn", &ar) || ar.what[0] == 'C')
			continue;
		string256 function;
		xr_sprintf(function, sizeof(function), "%c%.60s:%d:%s", found++ ? '|' : ' ', ar.name && ar.name[0] ? ar.name : "?",
			ar.linedefined, ar.short_src);
		key += function;
	}
	std::lock_guard<std::mutex> guard(lines_lock);
	callers[key] += samples;
}

void script_sample(void*, lua_State* L, int samples, int state)
{
	char file[LUA_IDSIZE];
	int first, at;
	while (luaJIT_profile_trace(L, file, &first, &at))
		add('N', at, first, "?", file, 1);

	lua_Debug ar;
	if (!samples || !lua_getstack(L, 0, &ar) || !lua_getinfo(L, "Sln", &ar))
		return;
	add(state, ar.currentline, ar.linedefined, ar.name && ar.name[0] ? ar.name : "?", ar.short_src, samples);
	add_caller(L, samples);
}

void lua_frame(bool on)
{
	main_thread = GetCurrentThreadId();
	CScriptEngine* const engine = ai().get_script_engine();
	lua_State* const L = engine ? engine->lua() : nullptr;
	if (!L || on == !!luaJIT_profile_running())
		return;
	if (on)
		luaJIT_profile_start(L, "x", script_sample, nullptr);
	else
		luaJIT_profile_stop(L);
}

void lua_reset()
{
	std::lock_guard<std::mutex> guard(lines_lock);
	lines.clear();
	callers.clear();
}

void lua_write(FILE* f)
{
	std::lock_guard<std::mutex> guard(lines_lock);
	for (const auto& line : lines)
		fprintf(f, "lua %u %s\n", line.second, line.first.c_str());
	for (const auto& caller : callers)
		fprintf(f, "luacall %u %s\n", caller.second, caller.first.c_str());
}

// Not kept in user.ltx: a profiler that comes back with the next start would be a trap
class CCC_ProfInteger : public CCC_Integer
{
public:
	CCC_ProfInteger(LPCSTR N, int* V, int _min, int _max) : CCC_Integer(N, V, _min, _max)
	{
	};
	virtual void	Save(IWriter* F)
	{
	}
};

class CCC_ProfDump : public IConsole_Command
{
public:
	CCC_ProfDump(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = true; };
	virtual void	Execute(LPCSTR args)
	{
		prof_sampler::dump_wanted = true;
		prof_sampler::busy = true;
	}
	virtual void	Info(TInfo& I)
	{
		xr_strcpy(I, "writes the samples since prof_sample or the last dump to logs\\prof_<time>.prof");
	}
};

// Why the scripts are not compiled: what LuaJIT's trace recorder did since the start of the game
class CCC_LuaTraceStats : public IConsole_Command
{
public:
	CCC_LuaTraceStats(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = true; };
	virtual void	Execute(LPCSTR args)
	{
		CScriptEngine* const engine = ai().get_script_engine();
		lua_State* const L = engine ? engine->lua() : nullptr;
		if (!L)
			return;
		unsigned int count;
		for (int i = -5; const char* name = luaJIT_tracestat(L, i, &count); ++i)
			if (count || i < 0)
				Msg("* lua traces: %8u %s%s", count, i < 0 ? "" : "given up: ", name);
		script_trace_calls::report();
	}
	virtual void	Info(TInfo& I)
	{
		xr_strcpy(I, "counts of LuaJIT's trace recorder: started, compiled, blacklisted, reasons to give up");
	}
};

// Do direct calls out of compiled Lua code work in this build? Not in the game's Lua state
class CCC_LuaTraceSelftest : public IConsole_Command
{
public:
	CCC_LuaTraceSelftest(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = true; };
	virtual void	Execute(LPCSTR args)
	{
		char message[512];
		const bool ok = script_trace_selftest::run(message);
		Msg("%c lua_trace_selftest: %s", ok ? '*' : '!', message);
	}
	virtual void	Info(TInfo& I)
	{
		xr_strcpy(I, "tries the direct calls of lua_trace_engine_calls in a Lua state of its own");
	}
};
}

void prof_register_commands()
{
	prof_sampler::lua = {lj_vm_asm_begin, lua_frame, luaJIT_profile_tick, lua_reset, lua_write};
	CMD4(CCC_ProfInteger, "prof_sample", &prof_sampler::rate, 0, 2000);
	CMD4(CCC_ProfInteger, "prof_sample_all", &prof_sampler::all_threads, 0, 1);
	CMD1(CCC_ProfDump, "prof_sample_dump");
	CMD1(CCC_LuaTraceStats, "lua_trace_stats");
	CMD1(CCC_LuaTraceSelftest, "lua_trace_selftest");
}
