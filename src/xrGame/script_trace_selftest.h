#pragma once
#include <cstdio>
#include <cstring>
#include <lua.hpp>
#include "script_trace_helper.h"

// Console command lua_trace_selftest: do the calls out of compiled Lua code (lua_trace_engine_calls) work as this
// program was built? Calling convention, registers that must survive, and a helper that really reads from a bad address.
// It has a Lua state and a class of its own, no luabind and nothing of the game, takes a fraction of a second and may
// run at any time. The tests build it with the calling convention of Windows too.
namespace script_trace_selftest
{
#ifndef SCRIPT_TRACE_SELFTEST_CLOBBER
#define SCRIPT_TRACE_SELFTEST_CLOBBER() // a test may spoil here what a function may change
#endif

	struct class_info { int methods, getters; };
	struct thing { int number; float light; bool dead; const char* name; };
	struct holder { thing* object; const class_info* klass; int own; };

	inline unsigned helper_calls = 0;

	inline thing* self(lua_State* L, int i = 1) { return static_cast<holder*>(lua_touserdata(L, i))->object; }
	inline float near_to(const thing* a, const thing* b) { return a->light * 3.f - b->light; }

	// The functions as the interpreter calls them
	inline int f_id(lua_State* L) { lua_pushnumber(L, self(L)->number); return 1; }
	inline int f_light(lua_State* L) { lua_pushnumber(L, self(L)->light); return 1; }
	inline int f_alive(lua_State* L) { lua_pushboolean(L, !self(L)->dead); return 1; }
	inline int f_name(lua_State* L) { lua_pushstring(L, self(L)->name); return 1; }
	inline int f_plus(lua_State* L) { lua_pushnumber(L, self(L)->number + static_cast<int>(lua_tointeger(L, 2))); return 1; }
	inline int f_is(lua_State* L) { lua_pushboolean(L, !std::strcmp(self(L)->name, luaL_checkstring(L, 2))); return 1; }
	inline int f_near(lua_State* L)
	{
		if (!lua_isuserdata(L, 2)) return luaL_error(L, "near: no object");
		lua_pushnumber(L, near_to(self(L), self(L, 2)));
		return 1;
	}
	inline int f_time(lua_State* L) { lua_pushnumber(L, 123456); return 1; }

	// The helpers
	namespace helper
	{
		using namespace script_trace_calls;
		inline const thing* usable(const thing* o) { ++helper_calls; return o && !o->dead ? o : nullptr; }
		inline number id(const thing* o) { SCRIPT_TRACE_SELFTEST_CLOBBER(); if (!usable(o)) return no_answer(); return o->number; }
		inline number light(const thing* o) { SCRIPT_TRACE_SELFTEST_CLOBBER(); if (!usable(o)) return no_answer(); return o->light; }
		inline yes_no alive(const thing* o) { SCRIPT_TRACE_SELFTEST_CLOBBER(); if (!usable(o)) return no_answer(); return !o->dead; }
		inline text name(const thing* o) { SCRIPT_TRACE_SELFTEST_CLOBBER(); if (!usable(o)) return no_answer(); return o->name; }
		inline number plus(const thing* o, int n) { SCRIPT_TRACE_SELFTEST_CLOBBER(); if (!usable(o)) return no_answer(); return o->number + n; }
		inline yes_no is(const thing* o, const char* s) { SCRIPT_TRACE_SELFTEST_CLOBBER(); if (!usable(o)) return no_answer(); return !std::strcmp(o->name, s); }
		inline number near_(const thing* o, const thing* p) { SCRIPT_TRACE_SELFTEST_CLOBBER(); if (!usable(o) || !usable(p)) return no_answer(); return near_to(o, p); }
		inline number time() { SCRIPT_TRACE_SELFTEST_CLOBBER(); ++helper_calls; return 123456; }
		// Every seventh object: reads address 8, as with a pointer that is null where nobody expects it
		inline number broken(const thing* o)
		{
			SCRIPT_TRACE_SELFTEST_CLOBBER();
			if (!usable(o)) return no_answer();
			if (o->number % 7 == 0)
			{
#ifdef _MSC_VER
				volatile const thing* volatile nothing = nullptr;
				return nothing->light;
#else
				++faults;
				return no_answer();
#endif
			}
			return o->number;
		}
	}

	inline int find(const void* ud, const char*, size_t, luaJIT_IndexPlan* plan)
	{
		const holder* const h = static_cast<const holder*>(ud);
		plan->nref = 0;
		if (h->own != LUA_NOREF)
			plan->ref[plan->nref++] = h->own;
		plan->ref[plan->nref++] = h->klass->methods;
		plan->getters = h->klass->getters;
		plan->complete = 1;
		return 1;
	}

	// The same in C, for what LuaJIT leaves to it
	inline int index(lua_State* L)
	{
		const holder* const h = static_cast<holder*>(lua_touserdata(L, 1));
		const int tables[] = {h->own, h->klass->methods, h->klass->getters};
		for (int i = 0; i < 3; ++i)
		{
			if (tables[i] == LUA_NOREF)
				continue;
			lua_rawgeti(L, LUA_REGISTRYINDEX, tables[i]);
			lua_pushvalue(L, 2);
			lua_rawget(L, -2);
			if (lua_isnil(L, -1))
				continue;
			if (i < 2)
				return 1;
			lua_pushvalue(L, 1);
			lua_pushvalue(L, 2);
			lua_call(L, 2, 1);
			return 1;
		}
		lua_pushnil(L);
		return 1;
	}

	struct state
	{
		enum : int { objects = 24, functions = 10 };
		class_info klass;
		thing things[objects];
		luaJIT_HostFunction table[functions];
		int count = 0;
		luaJIT_Host host = {};
		lua_State* L = nullptr;

		// The first upvalue tells the functions apart
		template <auto F> void add(const char* name, lua_CFunction function, int where)
		{
			using guard = script_trace_calls::guarded<F>;
			luaJIT_HostFunction& f = table[count++];
			f = luaJIT_HostFunction();
			f.dispatch = function;
			f.key = &f;
			f.call = reinterpret_cast<void (*)()>(&guard::call);
			f.klass = where == LUA_GLOBALSINDEX ? nullptr : &klass;
			f.result = guard::result;
			std::memcpy(f.args, where == klass.getters ? "o-" : guard::arguments, sizeof(f.args));
			if (where == LUA_GLOBALSINDEX)
				lua_pushvalue(L, where);
			else
				lua_rawgeti(L, LUA_REGISTRYINDEX, where);
			lua_pushstring(L, name);
			lua_pushlightuserdata(L, &f);
			lua_pushcclosure(L, function, 1);
			lua_rawset(L, -3);
			lua_pop(L, 1);
		}

		bool open(bool compiled)
		{
			static const char* const names[] = {"sim_default", "bandit", "a rather long name of an object", "x", ""};
			L = luaL_newstate();
			if (!L)
				return false;
			luaL_openlibs(L);
			lua_newtable(L);
			klass.methods = luaL_ref(L, LUA_REGISTRYINDEX);
			lua_newtable(L);
			klass.getters = luaL_ref(L, LUA_REGISTRYINDEX);
			add<&helper::id>("id", &f_id, klass.methods);
			add<&helper::light>("light", &f_light, klass.methods);
			add<&helper::alive>("alive", &f_alive, klass.methods);
			add<&helper::name>("name", &f_name, klass.methods);
			add<&helper::plus>("plus", &f_plus, klass.methods);
			add<&helper::is>("is", &f_is, klass.methods);
			add<&helper::near_>("near", &f_near, klass.methods);
			add<&helper::broken>("broken", &f_id, klass.methods);
			add<&helper::light>("glow", &f_light, klass.getters);
			add<&helper::time>("time", &f_time, LUA_GLOBALSINDEX);

			lua_newtable(L);
			lua_newtable(L); // metatable
			lua_pushcfunction(L, &index);
			lua_setfield(L, -2, "__index");
			luaJIT_setindex(L, 0, &index, &find);
			for (int i = 0; i < objects; ++i)
			{
				things[i] = {i * 1000 - 5005, i * 0.37f - 2.f, i % 11 == 10, names[i % 5]};
				holder* const h = static_cast<holder*>(lua_newuserdata(L, sizeof(holder)));
				h->object = &things[i];
				h->klass = &klass;
				h->own = LUA_NOREF;
				if (i % 6 == 5) // has members of its own
				{
					lua_newtable(L);
					lua_pushnumber(L, i);
					lua_setfield(L, -2, "extra");
					h->own = luaL_ref(L, LUA_REGISTRYINDEX);
				}
				lua_pushvalue(L, -2);
				lua_setmetatable(L, -2);
				lua_rawseti(L, -3, i + 1);
			}
			lua_pop(L, 1);
			lua_setglobal(L, "objects");

			holder h;
			host.func = table;
			host.nfunc = count;
			host.object_ofs = static_cast<int>(reinterpret_cast<char*>(&h.object) - reinterpret_cast<char*>(&h));
			host.class_ofs = static_cast<int>(reinterpret_cast<char*>(&h.klass) - reinterpret_cast<char*>(&h));
			host.table_ofs = static_cast<int>(reinterpret_cast<char*>(&h.own) - reinterpret_cast<char*>(&h));
			host.no_table = LUA_NOREF;
			host.object_slots = 1;
			return !compiled || luaJIT_sethost(L, &host);
		}

		// The results of all functions in one text, on the stack of L
		const char* run()
		{
			// More values stay alive over the calls than there are registers, whole numbers and others
			static const char* const script = R"lua(
local seed = 4711
local function rnd(n) seed = (seed * 16807) % 2147483647 return seed % n + 1 end
local function pick(t) return t[rnd(#t)] end
local function var(kind) return kind .. rnd(kind == "a" and 9 or 7) end
local function num(o, p)
	return pick { o .. ":id()", o .. ":light()", o .. ":plus(i)", o .. ":plus(n" .. rnd(7) .. ")", o .. ":near(" .. p .. ")", o .. ".glow", "time()",
		o .. ":broken()", "#" .. o .. ":name()", "(" .. o .. ".extra or 3)", var("a"), "(" .. var("n") .. " - " .. o .. ":id())" }
end
local function cond(o, p)
	return pick { o .. ":alive()", o .. ":is('bandit')", o .. ":is(s)", o .. ":name() == s", num(o, p) .. " > " .. num(p, o), o .. ".missing" }
end
local function block(depth)
	local t = {}
	for i = 1, 1 + rnd(4) do
		local o, p, k = pick { "o", "p" }, pick { "o", "p", "q" }, rnd(10)
		if k <= 4 then t[i] = var("a") .. " = " .. var("a") .. " * 0.5 + " .. num(o, p)
		elseif k <= 6 then t[i] = var("n") .. " = (" .. var("n") .. " + " .. num(o, p) .. " * 3) % 1009"
		elseif k == 7 then t[i] = "s = " .. o .. ":name()"
		elseif depth < 3 then t[i] = "if " .. cond(o, p) .. " then " .. block(depth + 1) .. " else " .. block(depth + 1) .. " end"
		else t[i] = var("a") .. " = " .. var("a") .. " + " .. num(o, p) end
	end
	return table.concat(t, "\n")
end
local out = {}
for f = 1, 60 do
	local text = [[local l = ...
		local a1, a2, a3, a4, a5, a6, a7, a8, a9, s = 1.5, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5, 8.5, 9.5, "x"
		local n1, n2, n3, n4, n5, n6, n7 = 1, 2, 3, 4, 5, 6, 7
		for i = 1, 400 do
			local o, p, q = l[i % #l + 1], l[i * 7 % #l + 1], l[1]
			]] .. block(0) .. [[

		end
		return a1, a2, a3, a4, a5, a6, a7, a8, a9, n1, n2, n3, n4, n5, n6, n7, s]]
	local run = assert(loadstring(text, "=f" .. f))
	for again = 1, 3 do
		local r = { pcall(run, objects) }
		for i = 1, #r do r[i] = type(r[i]) == "number" and string.format("%.17g", r[i]) or tostring(r[i]) end
		out[#out + 1] = "f" .. f .. ": " .. table.concat(r, " ")
	end
	-- An error with compiled code beneath it, and one from the function that a helper left to the interpreter
	local ok, text = pcall(function() local t = 0 for i = 1, 300 do t = t + objects[3]:id() if i == 290 then error("stop " .. t, 0) end end end)
	local ok2, text2 = pcall(function() local t = 0 for i = 1, 300 do t = t + objects[3]:near(i < 290 and objects[4] or nil) end end)
	out[#out + 1] = tostring(ok) .. text .. tostring(ok2) .. text2
end
return table.concat(out, "\n")
)lua";
			if (luaL_loadstring(L, script) || lua_pcall(L, 0, 1, 0))
				return nullptr;
			return lua_tostring(L, -1);
		}
	};

	// True if all is well. The text says what was done, or what went wrong
	inline bool run(char (&message)[512])
	{
		static state plain, compiled; // one call at a time, on the main thread
		plain = state();
		compiled = state();
		helper_calls = script_trace_calls::faults = 0;
		const char* expected = plain.open(false) ? plain.run() : nullptr;
		const unsigned before = helper_calls;
		const char* got = expected && compiled.open(true) ? compiled.run() : nullptr;
		unsigned traces = 0, calls = 0;
		if (got)
		{
			luaJIT_tracestat(compiled.L, -2, &traces);
			luaJIT_tracestat(compiled.L, -5, &calls);
		}
		bool ok = false;
		if (!got)
			std::snprintf(message, sizeof(message), "the test itself does not run: %s", !expected
				? plain.L ? lua_tostring(plain.L, -1) : "no memory" : compiled.L ? lua_tostring(compiled.L, -1) : "no memory");
		else if (before)
			std::snprintf(message, sizeof(message), "helpers were called without a table");
		else if (std::strcmp(expected, got))
		{
			size_t i = 0, line = 0;
			for (; expected[i] == got[i]; ++i)
				if (expected[i] == '\n')
					line = i + 1;
			std::snprintf(message, sizeof(message), "another result, interpreted / compiled:\n%.200s\n%.200s", expected + line, got + line);
		}
		else if (!traces || !calls || helper_calls < 10000)
			std::snprintf(message, sizeof(message), "nothing was tried: %u traces, %u engine calls in them, %u calls (is the compiler off?)", traces, calls, helper_calls);
		else if (!script_trace_calls::faults)
			std::snprintf(message, sizeof(message), "no fault was caught in a helper");
		else
		{
			std::snprintf(message, sizeof(message), "ok, %u traces with %u engine calls, called %u times, %u faults caught", traces, calls, helper_calls, script_trace_calls::faults);
			ok = true;
		}
		if (plain.L) lua_close(plain.L);
		if (compiled.L) lua_close(compiled.L);
		script_trace_calls::faults = 0;
		return ok;
	}
}
