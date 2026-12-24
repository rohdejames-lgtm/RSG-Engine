// Copyright (c) 2003 Daniel Wallin and Arvid Norberg

// Permission is hereby granted, free of charge, to any person obtaining a
// copy of this software and associated documentation files (the "Software"),
// to deal in the Software without restriction, including without limitation
// the rights to use, copy, modify, merge, publish, distribute, sublicense,
// and/or sell copies of the Software, and to permit persons to whom the
// Software is furnished to do so, subject to the following conditions:

// The above copyright notice and this permission notice shall be included
// in all copies or substantial portions of the Software.

// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF
// ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
// TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
// PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT
// SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR
// ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
// ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE
// OR OTHER DEALINGS IN THE SOFTWARE.
#include "luabind_api.h"
#include <luabind/detail/class_rep.hpp>
#include <luabind/detail/method_rep.hpp>
#include <luabind/detail/overload_rep_impl.hpp>
#include <luabind/dead_object.hpp>
#include <luabind/detail/pcall.hpp>
#include <cassert>
#include <luabind/error.hpp>
#include <luabind/lua_include.hpp>

namespace luabind { namespace detail
{
	pcall_observer_fun pcall_observer = nullptr;
	pcall_before_fun pcall_before = nullptr;

	static int unobserved_pcall(lua_State *L, int nargs, int nresults)
	{
		pcall_callback_fun e = get_pcall_callback();
		int en = 0;
		if ( e )
		{
			int base = lua_gettop(L) - nargs;
			// One closure per handler for the life of the state instead of a new one per call
			lua_pushlightuserdata(L, reinterpret_cast<void*>(e));
			lua_rawget(L, LUA_REGISTRYINDEX);
			if (lua_isnil(L, -1))
			{
				lua_pop(L, 1);
				lua_pushlightuserdata(L, reinterpret_cast<void*>(e));
				lua_pushcfunction(L, e);
				lua_pushvalue(L, -1);
				lua_insert(L, -3);
				lua_rawset(L, LUA_REGISTRYINDEX);
			}
			lua_insert(L, base);  // push pcall_callback under chunk and args
			en = base;
  		}
		int result = lua_pcall(L, nargs, nresults, en);
		if ( en )
			lua_remove(L, en);  // remove pcall_callback
		return result;
	}

	int pcall(lua_State *L, int nargs, int nresults)
	{
		const pcall_before_fun before = pcall_before;
		if (before)
			before(L);
		const pcall_observer_fun observer = pcall_observer;
		if (observer)
			observer(L, nargs);
		const int result = unobserved_pcall(L, nargs, nresults);
		if (observer)
			observer(L, -1);
		dead_objects::last_call_failed = result != 0;
		return result;
	}

	void survive_error(lua_State *L, int nresults)
	{
#ifdef LUABIND_NO_EXCEPTIONS
		error_callback_fun e = get_error_callback();
		assert(e && "the lua function threw an error and exceptions are disabled."
			" If you want to handle the error you can use luabind::set_error_callback()");
		if (e) e(L);
#endif
		lua_pop(L, 1);
		if (nresults)
			lua_pushnil(L);
	}

	int resume_impl(lua_State *L, int nargs, int)
	{
		const pcall_before_fun before = pcall_before;
		if (before)
			before(L);
		return lua_resume(L, nargs);
	}

}}
luabind::memory_allocation_function_pointer		luabind::allocator = 0;
luabind::memory_allocation_function_parameter	luabind::allocator_parameter = 0;