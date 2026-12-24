#pragma once
// One Lua state of a script worker. Made with the plain C interface: base, math,
// string, table, bit and ffi only. No luabind, no engine classes, no files, no
// os: a worker function gets its facts as read-only FFI pointers into a frame
// snapshot (npc_frame.h) and can reach nothing else. Every call is protected,
// so a script error here never reaches the engine's error handlers.
//
// A state is entered by one thread at a time; which thread does not matter.
// On Windows every call must come from a thread that has called
// XR_WORKER_THREAD(1), so that the state's memory is in the worker arena.
//
// Only lua.hpp and the standard library: tests/script_workers builds this file
// with the tree's LuaJIT on Linux.
#include "npc_frame.h"
#include "lua.hpp"
#include <string>

namespace script_workers
{
	// One answer of a worker function as the driver loop leaves it
	struct out_cell
	{
		float value;
		uint8_t has; // 0: the function returned nil, "I cannot tell"
		uint8_t pad[3];
	};

	// What a worker file says about itself
	struct kind_info
	{
		std::string name; // "enemy", "visible", or any name a script asks answers for
		int list; // npc_frame_space::pair_list its pairs come from
		bool stateful; // keeps memory between calls: runs in a shard, not in a thread's own state
		double version;
		double max_age_ms; // 0: the console variable's
	};

	class worker_state
	{
	public:
		typedef void (*log_function)(const char* text);

		worker_state() : m_lua(nullptr), m_log(nullptr), m_run_ref(LUA_NOREF), m_add_ref(LUA_NOREF),
		                 m_forget_ref(LUA_NOREF), m_hook_count(0)
		{
		}

		~worker_state()
		{
			close();
		}

		bool valid() const
		{
			return m_lua != nullptr;
		}

		// jit: compile traces; mcode_kb: limit of machine code per state, 0 = LuaJIT's own;
		// hook_count: stop a call after this many interpreted instructions, 0 = never
		bool create(bool jit, int mcode_kb, int hook_count, log_function log, std::string& error)
		{
			close();
			m_log = log;
			// Compiled code does not count instructions, so the limit only exists without the JIT
			m_hook_count = jit ? 0 : hook_count;
			m_lua = luaL_newstate();
			if (!m_lua)
			{
				error = "no memory for a script worker state";
				return false;
			}

			open(luaopen_base, "");
			open(luaopen_math, LUA_MATHLIBNAME);
			open(luaopen_string, LUA_STRLIBNAME);
			open(luaopen_table, LUA_TABLIBNAME);
			open(luaopen_bit, LUA_BITLIBNAME);
			open(luaopen_jit, LUA_JITLIBNAME);
			// ffi is not a global of its own accord, and there is no require here
			lua_pushcfunction(m_lua, luaopen_ffi);
			lua_pushstring(m_lua, LUA_FFILIBNAME);
			lua_call(m_lua, 1, 1);
			lua_setglobal(m_lua, "ffi");
			luaJIT_setmode(m_lua, 0, LUAJIT_MODE_ENGINE | (jit ? LUAJIT_MODE_ON : LUAJIT_MODE_OFF));

			// print goes to the engine's log; nothing here may read or run files
			lua_pushlightuserdata(m_lua, this);
			lua_pushcclosure(m_lua, &lua_print, 1);
			lua_setglobal(m_lua, "print");
			static const char* const removed[] = {"dofile", "loadfile", "load", "loadstring", "module", "require", "package", "io", "os", "debug"};
			for (const char* name : removed)
			{
				lua_pushnil(m_lua);
				lua_setglobal(m_lua, name);
			}

			lua_pushstring(m_lua, npc_frame_space::ffi_text());
			lua_setglobal(m_lua, "__lw_text");
			lua_pushnumber(m_lua, double(sizeof(npc_row)));
			lua_setglobal(m_lua, "__lw_row_size");
			lua_pushnumber(m_lua, double(sizeof(pair_row)));
			lua_setglobal(m_lua, "__lw_pair_size");
			lua_pushnumber(m_lua, double(sizeof(npc_frame_head)));
			lua_setglobal(m_lua, "__lw_head_size");
			lua_pushnumber(m_lua, double(mcode_kb));
			lua_setglobal(m_lua, "__lw_mcode_kb");

			if (luaL_loadbuffer(m_lua, prelude(), strlen(prelude()), "=lua_workers") || protected_call(0, 3, error))
			{
				if (error.empty())
					error = text_at(-1);
				close();
				return false;
			}
			m_forget_ref = luaL_ref(m_lua, LUA_REGISTRYINDEX);
			m_add_ref = luaL_ref(m_lua, LUA_REGISTRYINDEX);
			m_run_ref = luaL_ref(m_lua, LUA_REGISTRYINDEX);
			return true;
		}

		void close()
		{
			if (m_lua)
				lua_close(m_lua);
			m_lua = nullptr;
		}

		// Runs one worker file (its text) and keeps the table it returns as kind number "slot"
		bool load(int slot, const char* file_name, const char* text, size_t size, kind_info& info, std::string& error)
		{
			if (!m_lua)
			{
				error = "no state";
				return false;
			}
			const int top = lua_gettop(m_lua);
			std::string chunk_name = std::string("@") + file_name;
			bool ok = !luaL_loadbuffer(m_lua, text, size, chunk_name.c_str());
			if (!ok)
				error = text_at(-1);
			ok = ok && !protected_call(0, 1, error);
			if (ok && !lua_istable(m_lua, -1))
			{
				error = std::string(file_name) + ": a worker file must return a table";
				ok = false;
			}
			if (ok)
			{
				lua_getfield(m_lua, -1, "kind");
				lua_getfield(m_lua, -2, "judge");
				if (!lua_isstring(m_lua, -2) || !lua_isfunction(m_lua, -1))
				{
					error = std::string(file_name) + ": the table needs kind (a string) and judge (a function)";
					ok = false;
				}
				else
					info.name = lua_tostring(m_lua, -2);
				lua_pop(m_lua, 2);
			}
			if (ok)
			{
				lua_getfield(m_lua, -1, "stateful");
				info.stateful = !!lua_toboolean(m_lua, -1);
				lua_getfield(m_lua, -2, "version");
				info.version = lua_tonumber(m_lua, -1);
				lua_getfield(m_lua, -3, "max_age_ms");
				info.max_age_ms = lua_tonumber(m_lua, -1);
				lua_getfield(m_lua, -4, "pairs");
				const char* pairs = lua_isstring(m_lua, -1) ? lua_tostring(m_lua, -1) : nullptr;
				info.list = npc_frame_space::list_enemy;
				if (pairs ? !strcmp(pairs, "vision") : (info.name == "visible"))
					info.list = npc_frame_space::list_vision;
				else if (pairs && strcmp(pairs, "enemy"))
				{
					error = std::string(file_name) + ": pairs must be \"enemy\" or \"vision\"";
					ok = false;
				}
				lua_pop(m_lua, 4);
			}
			if (ok)
			{
				// add(slot, table)
				lua_rawgeti(m_lua, LUA_REGISTRYINDEX, m_add_ref);
				lua_pushinteger(m_lua, slot);
				lua_pushvalue(m_lua, -3);
				ok = !protected_call(2, 0, error);
			}
			lua_settop(m_lua, top);
			return ok;
		}

		// Calls kind "slot"'s judge for count pairs of the frame's list: pair number indices[i] gives out[i].
		// On an error nothing in "out" may be used.
		bool run(int slot, const npc_frame& frame, int list, const uint32_t* indices, uint32_t count, out_cell* out, std::string& error)
		{
			if (!m_lua)
			{
				error = "no state";
				return false;
			}
			const int top = lua_gettop(m_lua);
			lua_rawgeti(m_lua, LUA_REGISTRYINDEX, m_run_ref);
			lua_pushinteger(m_lua, slot);
			lua_pushlightuserdata(m_lua, const_cast<npc_frame_head*>(&frame.head));
			lua_pushlightuserdata(m_lua, const_cast<npc_row*>(frame.rows.data()));
			lua_pushlightuserdata(m_lua, const_cast<pair_row*>(frame.pairs[list].data()));
			lua_pushlightuserdata(m_lua, const_cast<uint32_t*>(indices));
			lua_pushinteger(m_lua, lua_Integer(count));
			lua_pushlightuserdata(m_lua, out);
			const bool ok = !protected_call(7, 0, error);
			lua_settop(m_lua, top);
			return ok;
		}

		// An object left the game: the kind's forget(mem, id), when it has one
		bool forget(int slot, uint16_t id, std::string& error)
		{
			if (!m_lua)
				return true;
			const int top = lua_gettop(m_lua);
			lua_rawgeti(m_lua, LUA_REGISTRYINDEX, m_forget_ref);
			lua_pushinteger(m_lua, slot);
			lua_pushinteger(m_lua, id);
			const bool ok = !protected_call(2, 0, error);
			lua_settop(m_lua, top);
			return ok;
		}

		// Memory the state holds, KB
		int memory_kb() const
		{
			return m_lua ? lua_gc(m_lua, LUA_GCCOUNT, 0) : 0;
		}

		// A little cleaning after each piece of work, all of it when the thread has nothing to do
		void collect(bool everything)
		{
			if (m_lua)
				lua_gc(m_lua, everything ? LUA_GCCOLLECT : LUA_GCSTEP, 0);
		}

	private:
		worker_state(const worker_state&);
		worker_state& operator=(const worker_state&);

		void open(lua_CFunction function, const char* name)
		{
			lua_pushcfunction(m_lua, function);
			lua_pushstring(m_lua, name);
			lua_call(m_lua, 1, 0);
		}

		std::string text_at(int index)
		{
			const char* text = lua_tostring(m_lua, index);
			return text ? text : "(error without a text)";
		}

		static int lua_print(lua_State* L)
		{
			worker_state* self = static_cast<worker_state*>(lua_touserdata(L, lua_upvalueindex(1)));
			std::string line;
			const int count = lua_gettop(L);
			lua_getglobal(L, "tostring");
			for (int i = 1; i <= count; ++i)
			{
				lua_pushvalue(L, -1);
				lua_pushvalue(L, i);
				lua_call(L, 1, 1);
				const char* text = lua_tostring(L, -1);
				if (i > 1)
					line += "\t";
				line += text ? text : "?";
				lua_pop(L, 1);
			}
			if (self->m_log)
				self->m_log(line.c_str());
			return 0;
		}

		static int traceback(lua_State* L)
		{
			// The debug library is not open here; the message already carries file and line
			if (!lua_isstring(L, 1))
			{
				lua_pushliteral(L, "(error that is not a text)");
				return 1;
			}
			return 1;
		}

		static void count_hook(lua_State* L, lua_Debug*)
		{
			luaL_error(L, "a script worker function ran too long and was stopped");
		}

		// Returns non-zero on an error and puts its text into "error"
		int protected_call(int arguments, int results, std::string& error)
		{
			const int base = lua_gettop(m_lua) - arguments;
			lua_pushcfunction(m_lua, &traceback);
			lua_insert(m_lua, base);
			if (m_hook_count > 0)
				lua_sethook(m_lua, &count_hook, LUA_MASKCOUNT, m_hook_count);
			const int status = lua_pcall(m_lua, arguments, results, base);
			if (m_hook_count > 0)
				lua_sethook(m_lua, nullptr, 0, 0);
			if (status)
			{
				error = (status == LUA_ERRMEM) ? "not enough memory in the script worker arena" : text_at(-1);
				lua_pop(m_lua, 1);
			}
			lua_remove(m_lua, base);
			return status;
		}

		// The Lua side of a state: the struct layout, the kinds and the loop that
		// calls a kind's judge for a run of pairs. Returns run, add, forget.
		static const char* prelude()
		{
			return
				"local ffi = ffi\n"
				"ffi.cdef(__lw_text)\n"
				"ffi.cdef('typedef struct lw_out { float value; uint8_t has; uint8_t pad[3]; } lw_out;')\n"
				"assert(ffi.sizeof('npc_row') == __lw_row_size, 'npc_row: layout differs from the engine')\n"
				"assert(ffi.sizeof('pair_row') == __lw_pair_size, 'pair_row: layout differs from the engine')\n"
				"assert(ffi.sizeof('npc_frame_head') == __lw_head_size, 'npc_frame_head: layout differs from the engine')\n"
				"if __lw_mcode_kb > 0 then jit.opt.start('maxmcode=' .. __lw_mcode_kb) end\n"
				"__lw_text, __lw_row_size, __lw_pair_size, __lw_head_size, __lw_mcode_kb = nil\n"
				// jit.profile and jit.allocprof keep one set of data for the whole process: the game's state owns them
				"jit = nil\n"
				"local head_t, row_t, pair_t = ffi.typeof('const npc_frame_head*'), ffi.typeof('const npc_row*'), ffi.typeof('const pair_row*')\n"
				"local index_t, out_t = ffi.typeof('const uint32_t*'), ffi.typeof('lw_out*')\n"
				"local cast = ffi.cast\n"
				"local kinds = {}\n"
				"local function add(slot, def)\n"
				"  kinds[slot] = { judge = def.judge, forget = def.forget, mem = def.stateful and {} or nil }\n"
				"end\n"
				"local function run(slot, head, rows, pairs, indices, count, out)\n"
				"  local kind = kinds[slot]\n"
				"  local judge, mem = kind.judge, kind.mem\n"
				"  head, rows, pairs = cast(head_t, head), cast(row_t, rows), cast(pair_t, pairs)\n"
				"  indices, out = cast(index_t, indices), cast(out_t, out)\n"
				"  for i = 0, count - 1 do\n"
				"    local pair = pairs[indices[i]]\n"
				"    local verdict = judge(rows[pair.observer_slot], rows[pair.target_slot], pair, mem, head)\n"
				"    local cell = out[i]\n"
				"    if verdict == nil then\n"
				"      cell.has = 0\n"
				"    elseif verdict == true then\n"
				"      cell.value = 1\n"
				"      cell.has = 1\n"
				"    elseif verdict == false then\n"
				"      cell.value = 0\n"
				"      cell.has = 1\n"
				"    elseif type(verdict) == 'number' and verdict == verdict then\n"
				"      cell.value = verdict\n"
				"      cell.has = 1\n"
				"    else\n"
				"      error('judge must return true, false, a number or nil, not ' .. tostring(verdict), 0)\n"
				"    end\n"
				"  end\n"
				"end\n"
				"local function forget(slot, id)\n"
				"  local kind = kinds[slot]\n"
				"  if kind and kind.forget and kind.mem then kind.forget(kind.mem, id) end\n"
				"end\n"
				"return run, add, forget\n";
		}

		lua_State* m_lua;
		log_function m_log;
		int m_run_ref, m_add_ref, m_forget_ref;
		int m_hook_count;
	};
}
