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
#include <luabind/error.hpp>
#include <luabind/detail/class_rep.hpp>
#include <luabind/detail/method_rep.hpp>
#include <luabind/detail/overload_rep_impl.hpp>
#include <luabind/dead_object.hpp>
#include <luabind/detail/pcall.hpp>
#include <luabind/wrapper_base.hpp>
#include <luabind/lua_include.hpp>
#include <cstring>

namespace luabind
{

	namespace
	{
		pcall_callback_fun pcall_callback = 0;
		pregister_callback_fun pregister_callback = 0;
#ifdef LUABIND_NO_EXCEPTIONS
        error_callback_fun error_callback = 0;
        error_callback_fun error_callback_not_crash = 0;
		cast_failed_callback_fun cast_failed_callback = 0;
#endif
	}


#ifdef LUABIND_NO_EXCEPTIONS

	typedef void(*error_callback_fun)(lua_State*);
	typedef void(*cast_failed_callback_fun)(lua_State*, LUABIND_TYPE_INFO);

	void set_error_callback(error_callback_fun e)
	{
		error_callback = e;
	}

    void set_error_callback_not_crash(error_callback_fun e)
    {
        error_callback_not_crash = e;
    }

	void set_cast_failed_callback(cast_failed_callback_fun c)
	{
		cast_failed_callback = c;
	}

	error_callback_fun get_error_callback()
	{
		return error_callback;
	}

    error_callback_fun get_error_callback_not_crash()
    {
        return error_callback_not_crash;
    }

	cast_failed_callback_fun get_cast_failed_callback()
	{
		return cast_failed_callback;
	}

#endif

	void set_pcall_callback(pcall_callback_fun e)
	{
		pcall_callback = e;
	}

	pcall_callback_fun get_pcall_callback()
	{
		return pcall_callback;
	}

	void set_pregister_callback(pregister_callback_fun e)
	{
		pregister_callback = e;
	}

	pregister_callback_fun get_pregister_callback()
	{
		return pregister_callback;
	}

}

int luabind::dead_objects::raise = 1;
bool luabind::dead_objects::last_call_failed = false;
unsigned luabind::dead_objects::ended_apart = 0;

static const char dead_object_text[] = "the script kept an object that the game has removed";

bool luabind::dead_objects::is_error(lua_State* L, int index)
{
	const char* text = lua_type(L, index) == LUA_TSTRING ? lua_tostring(L, index) : nullptr;
	return text && std::strstr(text, dead_object_text);
}

int luabind::dead_objects::call_apart(lua_State* L)
{
	luaL_checkany(L, 1);
	const int result = detail::pcall(L, lua_gettop(L) - 1, 0);
	if (result && !is_error(L, -1))
		return ::lua_error(L);
	ended_apart += result != 0;
	lua_pushboolean(L, !result);
	return 1;
}

int luabind::detail::raise_dead(lua_State* L, const char* owner, const char* name)
{
	return luaL_error(L, "%s%s%s: %s", owner ? owner : "", owner ? ":" : "", name ? name : "?", dead_object_text);
}

void luabind::detail::forget_userdata(const wrap_base& wrapper)
{
	const wrapped_self_t& self = wrap_access::ref(wrapper);
	if (!dead_objects::raise || !self.m_strong_ref.is_valid())
		return; // belongs to Lua, so no script has it any more
	lua_State* L = self.state();
	self.m_strong_ref.get(L);
	if (object_rep* obj = is_class_object(L, -1))
		if (!(obj->flags() & object_rep::owner) && !obj->crep()->has_holder())
			obj->set_object(nullptr);
	lua_pop(L, 1);
}
