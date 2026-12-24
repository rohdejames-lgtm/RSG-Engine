#pragma once
// ai_counters 1, the script memory part: who allocates in the game's Lua state, and what its garbage
// collector does about it. Needs only LuaJIT and luabind: tests/luabind_gc builds this file alone.
#include <luabind/luabind.hpp>
#include <luabind/detail/class_registry.hpp>
#include <luabind/detail/pcall.hpp>
#include <luajit.h>
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace lua_counters_core
{
	// Bytes and time of one script function called by the engine, without the calls inside it
	// that went through the engine again
	struct callee
	{
		std::string name;
		unsigned long long calls = 0, bytes = 0, ticks = 0;
	};

	struct level
	{
		callee* who;
		unsigned long long bytes, inner_bytes, ticks, inner_ticks;
	};

	struct state
	{
		lua_State* lua = nullptr;
		const void* registry = nullptr; // the same for all coroutines of a state
		unsigned long long (*clock)() = nullptr;
		luaJIT_GCCount gc{};
		std::map<std::pair<const char*, int>, callee> callees; // by chunk name and line
		std::vector<level> levels;
	};

	inline state& current()
	{
		static state s;
		return s;
	}

	// Around every luabind::detail::pcall. One thread at a time is in the game's state
	inline void observe(lua_State* L, int nargs)
	{
		state& s = current();
		if (lua_topointer(L, LUA_REGISTRYINDEX) != s.registry) // the shader scripts have a state of their own
			return;
		if (nargs >= 0)
		{
			lua_Debug ar;
			lua_pushvalue(L, -nargs - 1);
			if (!lua_isfunction(L, -1) || !lua_getinfo(L, ">S", &ar))
			{
				if (!lua_isfunction(L, -1))
					lua_pop(L, 1);
				s.levels.push_back({nullptr, 0, 0, 0, 0});
				return;
			}
			callee& who = s.callees[std::make_pair(ar.source, ar.linedefined)];
			if (who.name.empty())
			{
				char name[LUA_IDSIZE + 16];
				snprintf(name, sizeof(name), "%s:%d", ar.short_src, ar.linedefined);
				who.name = name;
			}
			s.levels.push_back({&who, s.gc.bytes, 0, s.clock(), 0});
			return;
		}
		if (s.levels.empty()) // switched on inside a call
			return;
		const level done = s.levels.back();
		s.levels.pop_back();
		if (!done.who)
			return;
		const unsigned long long bytes = s.gc.bytes - done.bytes, ticks = s.clock() - done.ticks;
		done.who->calls++;
		done.who->bytes += bytes - done.inner_bytes;
		done.who->ticks += ticks - done.inner_ticks;
		if (!s.levels.empty())
		{
			s.levels.back().inner_bytes += bytes;
			s.levels.back().inner_ticks += ticks;
		}
	}

	inline void clear()
	{
		state& s = current();
		s.gc = luaJIT_GCCount{};
		s.callees.clear();
		s.levels.clear();
		if (s.lua)
			luabind::detail::class_registry::get_registry(s.lua)->for_each_class(
				[](luabind::detail::class_rep& c) { std::fill(c.made, c.made + c.made_kinds, 0u); });
	}

	inline void stop()
	{
		state& s = current();
		luabind::detail::pcall_observer = nullptr;
		luabind::detail::class_rep::counting = false;
		if (s.lua)
			luaJIT_gc_count(s.lua, nullptr, nullptr);
		s.lua = nullptr;
	}

	// Must be called between frames, when no script runs
	inline void start(lua_State* L, unsigned long long (*clock)())
	{
		state& s = current();
		s.lua = L;
		s.registry = lua_topointer(L, LUA_REGISTRYINDEX);
		s.clock = clock;
		clear();
		luaJIT_gc_count(L, &s.gc, clock);
		luabind::detail::class_rep::counting = true;
		luabind::detail::pcall_observer = &observe;
	}

	// Averages per frame since start or the last report, one line per call of print
	template <class Print>
	void report(Print print, unsigned frames, double ticks_per_second, size_t top = 15)
	{
		state& s = current();
		if (!s.lua || !frames)
			return;
		const double f = frames, us = 1000000.0 / ticks_per_second;
		const luaJIT_GCCount& c = s.gc;
		char line[256];
		snprintf(line, sizeof(line), "script memory: %.1f KB/frame new, %d KB in use", c.bytes / f / 1024, lua_gc(s.lua, LUA_GCCOUNT, 0));
		print(line);
		const struct { const char* name; unsigned long long count, bytes; } kinds[] = {
			{"userdata", c.udata, c.udata_bytes}, {"closures", c.func, c.func_bytes},
			{"tables", c.tab, c.tab_bytes}, {"strings", c.str, c.str_bytes}};
		for (const auto& k : kinds)
		{
			snprintf(line, sizeof(line), "  %-9s %8.1f/frame %8.2f KB/frame", k.name, k.count / f, k.bytes / f / 1024);
			print(line);
		}
		snprintf(line, sizeof(line), "  %.1f userdata/frame without finalizer; %.2f collections, %.0f userdata looked at in each",
		         c.udata_plain / f, double(c.cycles), c.atomics[0] + c.atomics[1] ? double(c.walked) / (c.atomics[0] + c.atomics[1]) : 0.0);
		print(line);
		static const char* const who[] = {"collector inside script calls", "collector asked by the engine"};
		for (int i = 0; i < 2; ++i)
		{
			snprintf(line, sizeof(line), "  %-30s %7.1f us/frame, %6.1f steps, longest %7.1f us; atomic phase %llu times, mean %7.1f, longest %7.1f us",
			         who[i], c.step_ticks[i] * us / f, c.steps[i] / f, c.step_max[i] * us, c.atomics[i],
			         c.atomics[i] ? c.atomic_ticks[i] * us / c.atomics[i] : 0.0, c.atomic_max[i] * us);
			print(line);
		}

		std::vector<const callee*> callees;
		for (const auto& i : s.callees)
			callees.push_back(&i.second);
		std::sort(callees.begin(), callees.end(), [](const callee* a, const callee* b) { return a->bytes > b->bytes; });
		print("script functions called by the engine, most memory first (KB/frame, calls/frame, us/frame):");
		for (size_t i = 0; i < callees.size() && i < top; ++i)
		{
			snprintf(line, sizeof(line), "  %8.2f %8.1f %8.1f  %s", callees[i]->bytes / f / 1024, callees[i]->calls / f,
			         callees[i]->ticks * us / f, callees[i]->name.c_str());
			print(line);
		}

		typedef luabind::detail::class_rep class_rep;
		std::vector<const class_rep*> classes;
		const auto total = [](const class_rep* c) { return c->made[0] + c->made[1] + c->made[2]; };
		luabind::detail::class_registry::get_registry(s.lua)->for_each_class(
			[&](class_rep& c) { if (total(&c)) classes.push_back(&c); });
		std::sort(classes.begin(), classes.end(), [&](const class_rep* a, const class_rep* b) { return total(a) > total(b); });
		print("userdata per frame by class (for a pointer, for a value, by the class's constructor):");
		for (size_t i = 0; i < classes.size() && i < top; ++i)
		{
			snprintf(line, sizeof(line), "  %8.1f %8.1f %8.1f  %s", classes[i]->made[0] / f, classes[i]->made[1] / f,
			         classes[i]->made[2] / f, classes[i]->name());
			print(line);
		}
		clear();
	}
}
