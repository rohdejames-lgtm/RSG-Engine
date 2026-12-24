#pragma once
// What the game's scripts see of the script lanes: the table lua_lanes, plain C functions without
// luabind. Shared by the engine (script_workers_lanes.cpp) and by the add-on's test runner, so that
// the scripts' side is tested against these very functions.
//
//   lua_lanes.mode()                  0 off, 1 lanes answer, 2 the script answers and lanes are compared
//   lua_lanes.kind(name)              number of the kind a lane file answers, -1 when there is none
//   lua_lanes.kind_on(kind, bool)     the scripts' copies are complete and the original is the known one
//   lua_lanes.fact(id, slot, number)  a number about an object; no_fact(id, slot); forget(id)
//   lua_lanes.frame(slot, number)     a number for everybody
//   lua_lanes.reg(reg, key, number)   the scripts' table reg holds number under key; no_reg(reg, key): nothing
//   lua_lanes.begin_sync()            before the reg calls of a sync: see lanes::begin_sync
//   lua_lanes.wanted()                the next object id a lane missed facts for, -1 when there is none
//   lua_lanes.blob(index, text)
//   lua_lanes.on_sync(function)       called once a frame before any NPC thinks
//   lua_lanes.on_write(function)      function(reg, key, has, number, told_only): a lane answer wrote this into
//                                     the scripts' table reg. told_only (lua_lanes 2): the script has written
//                                     it itself; only what was told to the lanes last is to be noted
//   lua_lanes.epoch()                 changes when the engine has forgotten everything told (level change,
//                                     lanes loaded again): tell everything again
#include "script_workers_lanes_core.h"
#include "script_own_ref.h"

namespace script_lanes
{
	struct script_side
	{
		lanes* set;
		int mode;
		int sync_ref, write_ref;
		const void* registry; // of the Lua state the two functions are in, all its coroutines included
		std::vector<uint32_t> wanted;

		script_side() : set(nullptr), mode(0), sync_ref(LUA_NOREF), write_ref(LUA_NOREF), registry(nullptr)
		{
		}

		// The game's Lua state is gone or going: its functions are not ours any more
		void drop_functions()
		{
			sync_ref = write_ref = LUA_NOREF;
			registry = nullptr;
			wanted.clear();
		}

		// luabind has one hook for all Lua states, and the renderer's shader scripts have one of their own: a shader made
		// while answers wait for the game's scripts comes by here too. Reads nothing of the game's state, so any thread may ask
		bool lives_in(lua_State* L) const
		{
			return registry && lua_topointer(L, LUA_REGISTRYINDEX) == registry;
		}
	};

	inline script_side*& bound_side()
	{
		static script_side* side = nullptr;
		return side;
	}

	namespace api
	{
		inline lanes& set()
		{
			return *bound_side()->set;
		}

		inline int mode(lua_State* L)
		{
			lua_pushinteger(L, bound_side()->mode);
			return 1;
		}

		inline int kind(lua_State* L)
		{
			const int k = set().find(luaL_checkstring(L, 1));
			lua_pushinteger(L, set().kind(k) ? k : -1);
			return 1;
		}

		inline int kind_on(lua_State* L)
		{
			set().set_kind_on(int(luaL_checkinteger(L, 1)), !!lua_toboolean(L, 2));
			return 0;
		}

		inline int fact(lua_State* L)
		{
			set().set_fact(uint32_t(luaL_checknumber(L, 1)), uint32_t(luaL_checknumber(L, 2)), true, luaL_checknumber(L, 3));
			return 0;
		}

		inline int no_fact(lua_State* L)
		{
			set().set_fact(uint32_t(luaL_checknumber(L, 1)), uint32_t(luaL_checknumber(L, 2)), false, 0.0);
			return 0;
		}

		inline int forget(lua_State* L)
		{
			set().forget(uint32_t(luaL_checknumber(L, 1)));
			return 0;
		}

		inline int frame(lua_State* L)
		{
			set().set_frame(uint32_t(luaL_checknumber(L, 1)), true, luaL_checknumber(L, 2));
			return 0;
		}

		inline int reg(lua_State* L)
		{
			set().set_reg(uint32_t(luaL_checknumber(L, 1)), uint32_t(luaL_checknumber(L, 2)), true, luaL_checknumber(L, 3));
			return 0;
		}

		inline int no_reg(lua_State* L)
		{
			set().set_reg(uint32_t(luaL_checknumber(L, 1)), uint32_t(luaL_checknumber(L, 2)), false, 0.0);
			return 0;
		}

		inline int begin_sync(lua_State*)
		{
			set().begin_sync();
			return 0;
		}

		inline int wanted(lua_State* L)
		{
			std::vector<uint32_t>& list = bound_side()->wanted;
			if (list.empty())
				set().take_wanted([&list](uint32_t id) { list.push_back(id); });
			if (list.empty())
			{
				lua_pushinteger(L, -1);
				return 1;
			}
			lua_pushnumber(L, lua_Number(list.back()));
			list.pop_back();
			return 1;
		}

		inline int keep(lua_State* L, int& ref)
		{
			luaL_checktype(L, 1, LUA_TFUNCTION);
			if (ref != LUA_NOREF)
				script_own_ref::remove(L, ref);
			lua_pushvalue(L, 1);
			ref = script_own_ref::add(L);
			bound_side()->registry = lua_topointer(L, LUA_REGISTRYINDEX);
			return 0;
		}

		inline int on_sync(lua_State* L)
		{
			return keep(L, bound_side()->sync_ref);
		}

		inline int on_write(lua_State* L)
		{
			return keep(L, bound_side()->write_ref);
		}

		inline int epoch(lua_State* L)
		{
			lua_pushnumber(L, lua_Number(set().epoch()));
			return 1;
		}

		inline int blob(lua_State* L)
		{
			size_t size = 0;
			const char* text = luaL_checklstring(L, 2, &size);
			set().set_blob(uint32_t(luaL_checknumber(L, 1)), text, size);
			return 0;
		}
	}

	// Makes the table and leaves it on the stack
	inline void push_script_table(lua_State* L, script_side* side)
	{
		bound_side() = side;
		static const luaL_Reg functions[] = {
			{"mode", &api::mode}, {"kind", &api::kind}, {"kind_on", &api::kind_on}, {"fact", &api::fact}, {"no_fact", &api::no_fact},
			{"forget", &api::forget}, {"frame", &api::frame}, {"reg", &api::reg}, {"no_reg", &api::no_reg},
			{"begin_sync", &api::begin_sync}, {"wanted", &api::wanted}, {"on_sync", &api::on_sync}, {"on_write", &api::on_write},
			{"blob", &api::blob}, {"epoch", &api::epoch}, {nullptr, nullptr}
		};
		lua_newtable(L);
		for (const luaL_Reg* f = functions; f->name; ++f)
		{
			lua_pushcfunction(L, f->func);
			lua_setfield(L, -2, f->name);
		}
	}

	// The scripts' sync function. False: it raised an error, which is on the stack as a text.
	inline bool call_sync(lua_State* L, script_side& side)
	{
		if (side.sync_ref == LUA_NOREF)
			return true;
		script_own_ref::push(L, side.sync_ref);
		return !lua_pcall(L, 0, 0, 0);
	}

	// Everything committed goes into the scripts' tables, through their write function. Before the
	// game's state runs anything else. False: the function raised an error, which is on the stack.
	// told_only: see on_write above.
	inline bool flush_to_scripts(lua_State* L, script_side& side, bool told_only = false)
	{
		if (!side.set->pending())
			return true;
		std::vector<write> writes;
		side.set->flush([&writes](const write& w) { writes.push_back(w); });
		if (side.write_ref == LUA_NOREF)
			return true;
		for (const write& w : writes)
		{
			script_own_ref::push(L, side.write_ref);
			lua_pushnumber(L, lua_Number(w.reg));
			lua_pushnumber(L, lua_Number(w.key));
			lua_pushboolean(L, w.has);
			lua_pushnumber(L, w.value);
			lua_pushboolean(L, told_only);
			if (lua_pcall(L, 5, 0, 0))
				return false;
		}
		return true;
	}
}
