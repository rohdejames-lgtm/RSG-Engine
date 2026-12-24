#pragma once
#include <cstdint>
#include <cstring>
#include <luabind/luabind.hpp>
#include "script_own_ref.h"
#include "script_trace_helper.h"

// Compiled Lua code calls functions of the engine by itself (console variable lua_trace_engine_calls, docs/lua-trace.md).
//
// LuaJIT leaves compiled code at every C function, and with luabind already at the lookup of its name. For the
// functions in a table of ours it does not have to (luajit.h, luaJIT_sethost): for each there is a helper that compiled
// code may call. This file is the part without engine headers, so that the tests build it too. The table with the
// functions of the game is in script_trace_calls.cpp.
namespace script_trace_calls
{
	struct entry
	{
		enum kinds : char { method, property, function };
		const char* name; // of a function with its namespace: "level.get_time_hours"
		kinds kind;
		char result;
		const char* arguments;
		void (*call)();
	};

	template <auto F> entry method(const char* name) { return {name, entry::method, guarded<F>::result, guarded<F>::arguments, reinterpret_cast<void (*)()>(&guarded<F>::call)}; }
	template <auto F> entry property(const char* name) { static_assert(guarded<F>::arguments[0] == 'o' && !guarded<F>::arguments[1]); return {name, entry::property, guarded<F>::result, guarded<F>::arguments, reinterpret_cast<void (*)()>(&guarded<F>::call)}; }
	template <auto F> entry function(const char* name) { return {name, entry::function, guarded<F>::result, guarded<F>::arguments, reinterpret_cast<void (*)()>(&guarded<F>::call)}; }

	struct counts { unsigned same, different, unknown; };

	enum modes { off, compiled, compare };

	// Of the game's Lua state, there is one. The states of script_workers and script_lanes never get a host. All calls
	// come from the thread that has the state, and outside of Lua
	class table
	{
	public:
		enum : int { capacity = 128, places = 1024 };
		using log_function = void (*)(const char* name, const char* message);

		// A new state, before any script has run: scripts replace functions of the engine later
		void opened(lua_State* L, log_function log)
		{
			m_state = L;
			m_registry = lua_topointer(L, LUA_REGISTRYINDEX);
			m_log = log;
			m_mode = off;
			m_count = 0;
			std::memset(m_places, 0, sizeof(m_places));
			std::memset(m_counts, 0, sizeof(m_counts));
			luabind::detail::after_call = nullptr;
			luabind::detail::object_rep::describe_to(m_host);
			m_host.func = m_functions;
			m_host.nfunc = 0;
		}

		// Class of the entries that follow
		template <class T>
		void in_class()
		{
			m_class = luabind::detail::get_class_rep<T>(m_state);
		}

		void add(const entry& e)
		{
			lua_State* const L = m_state;
			const int top = lua_gettop(L);
			if (e.kind == entry::function)
				push_global(L, e.name);
			else if (m_class)
			{
				if (e.kind == entry::method)
					m_class->get_table(L);
				else
					m_class->push_getters(L);
				lua_pushstring(L, e.name);
				lua_rawget(L, -2);
			}
			else
				lua_pushnil(L);

			luaJIT_HostFunction f = {};
			f.dispatch = lua_tocfunction(L, -1);
			if (f.dispatch && lua_getupvalue(L, -1, 1))
			{
				f.key = lua_touserdata(L, -1);
				lua_pop(L, 1);
			}
			if (!f.dispatch || !f.key || m_count == capacity)
				m_log(e.name, "is no function of the engine, scripts call it as before");
			else
			{
				f.call = e.call;
				f.klass = e.kind == entry::function ? nullptr : m_class;
				f.result = e.result;
				std::memcpy(f.args, e.kind == entry::property ? "o-" : e.arguments, sizeof(f.args));
				unsigned at = place(f.key);
				while (m_places[at])
					at = (at + 1) % places;
				m_functions[m_count] = f;
				m_names[m_count] = e.name;
				m_places[at] = static_cast<unsigned char>(++m_count);
				m_host.nfunc = m_count;
				// The key of a free function is memory of the closure's userdata. While that lives nothing else gets the address
				lua_pushvalue(L, -1);
				script_own_ref::add(L);
			}
			lua_settop(L, top);
		}

		// Does what the console variable says. False: not now (inside a finalizer), ask again
		bool apply(int mode)
		{
			if (!m_state || mode == m_mode)
				return true;
			if (!luaJIT_sethost(m_state, mode == compiled ? &m_host : nullptr))
				return false;
			luabind::detail::after_call = mode == compare ? &compare_call : nullptr;
			current() = this;
			// Far more code than before is compiled, and at a limit LuaJIT throws all of it away and starts again
			static constexpr struct { const char* name; int value; } limits[limits_count] = {
				{"maxtrace", 8000}, {"maxmcode", 16384}, {"maxirconst", 2000}, {"maxside", 200}};
			for (int i = 0; i < limits_count; ++i)
			{
				if (mode == compiled)
					m_limits[i] = luaJIT_param(m_state, limits[i].name, limits[i].value);
				else if (m_mode == compiled)
					luaJIT_param(m_state, limits[i].name, m_limits[i]);
			}
			m_mode = mode;
			return true;
		}

		int mode() const { return m_mode; }
		int size() const { return m_count; }
		lua_State* state() const { return m_state; }
		const char* name(int i) const { return m_names[i]; }
		const counts& count(int i) const { return m_counts[i]; }

		int find(const void* key) const
		{
			for (unsigned at = place(key); m_places[at]; at = (at + 1) % places)
				if (m_functions[m_places[at] - 1].key == key)
					return m_places[at] - 1;
			return -1;
		}

	private:
		enum : int { limits_count = 4 };

		static table*& current()
		{
			static table* t = nullptr;
			return t;
		}

		static unsigned place(const void* key)
		{
			return static_cast<unsigned>((reinterpret_cast<uintptr_t>(key) >> 3) * 0x9E3779B97F4A7C15ull >> 54);
		}

		static void push_global(lua_State* L, const char* name)
		{
			lua_pushvalue(L, LUA_GLOBALSINDEX);
			while (const char* dot = std::strchr(name, '.'))
			{
				lua_pushlstring(L, name, dot - name);
				lua_rawget(L, -2);
				lua_remove(L, -2);
				if (!lua_istable(L, -1))
				{
					lua_pushnil(L);
					return;
				}
				name = dot + 1;
			}
			lua_pushstring(L, name);
			lua_rawget(L, -2);
			lua_remove(L, -2);
		}

		// lua_trace_engine_calls 2: the function has run and scripts get its result; does the helper say the same?
		static void compare_call(lua_State* L, const void* key, int results)
		{
			table& t = *current();
			// Another state than the game's? Do not ask m_state, it can be closed by now. L can be a coroutine
			if (lua_topointer(L, LUA_REGISTRYINDEX) != t.m_registry)
				return;
			const int i = t.find(key);
			if (i >= 0)
				t.check(L, i, results);
		}

		void check(lua_State* L, int i, int results)
		{
			const luaJIT_HostFunction& f = m_functions[i];
			int wanted = static_cast<int>(std::strlen(f.args));
			if (results >= 0 && lua_gettop(L) - results != wanted)
				return; // another overload
			if (wanted == 2 && f.args[1] == '-')
				wanted = 1;
			const void* pointer[2] = {};
			int whole = 0;
			for (int a = 0; a < wanted; ++a)
			{
				if (f.args[a] == 'o')
				{
					const char* const ud = static_cast<const char*>(lua_touserdata(L, a + 1));
					if (!ud || !luabind::detail::is_class_object(L, a + 1) ||
						*reinterpret_cast<void* const*>(ud + m_host.class_ofs) != f.klass)
						return;
					pointer[a] = *reinterpret_cast<void* const*>(ud + m_host.object_ofs);
				}
				else if (f.args[a] == 's')
				{
					if (lua_type(L, a + 1) != LUA_TSTRING)
						return;
					pointer[a] = lua_tostring(L, a + 1);
				}
				else
				{
					if (lua_type(L, a + 1) != LUA_TNUMBER || lua_tonumber(L, a + 1) != static_cast<int>(lua_tonumber(L, a + 1)))
						return;
					whole = static_cast<int>(lua_tonumber(L, a + 1));
				}
			}
			bool known, same;
			if (f.result == 's')
			{
				const char* const v = ask<const char*>(f, wanted, pointer, whole);
				known = v != nullptr;
				same = known && results == 1 && lua_type(L, -1) == LUA_TSTRING && !std::strcmp(v, lua_tostring(L, -1));
			}
			else
			{
				const double v = ask<double>(f, wanted, pointer, whole);
				known = v == v;
				same = known && results == 1 &&
					(f.result == 'b' ? lua_type(L, -1) == LUA_TBOOLEAN && v == lua_toboolean(L, -1)
					                 : lua_type(L, -1) == LUA_TNUMBER && v == lua_tonumber(L, -1));
			}
			counts& c = m_counts[i];
			++(!known ? c.unknown : same ? c.same : c.different);
			if (known && !same && c.different <= 3)
				m_log(m_names[i], "compiled code would have got another answer");
		}

		template <class R>
		static R ask(const luaJIT_HostFunction& f, int wanted, const void* const* pointer, int whole)
		{
			if (wanted == 0)
				return reinterpret_cast<R (*)()>(f.call)();
			if (wanted == 1)
				return reinterpret_cast<R (*)(const void*)>(f.call)(pointer[0]);
			if (f.args[1] == 'i')
				return reinterpret_cast<R (*)(const void*, int)>(f.call)(pointer[0], whole);
			return reinterpret_cast<R (*)(const void*, const void*)>(f.call)(pointer[0], pointer[1]);
		}

		lua_State* m_state = nullptr;
		const void* m_registry = nullptr;
		luabind::detail::class_rep* m_class = nullptr;
		log_function m_log = nullptr;
		int m_mode = off;
		int m_count = 0;
		int m_limits[limits_count] = {};
		luaJIT_Host m_host = {};
		luaJIT_HostFunction m_functions[capacity];
		const char* m_names[capacity];
		counts m_counts[capacity];
		unsigned char m_places[places];
	};

	// The game's table, script_trace_calls.cpp
	void opened(); // the engine's functions are in the new Lua state and no script has run
	void frame(); // once a frame, outside of Lua, on the thread that has the state
	void report(); // lua_trace_stats
}
