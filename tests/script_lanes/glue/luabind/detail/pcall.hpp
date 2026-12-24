#pragma once
// As in src/3rd party/luabind/detail/pcall.hpp
struct lua_State;
namespace luabind { namespace detail
{
	typedef void (*pcall_before_fun)(lua_State *L);
	extern pcall_before_fun pcall_before;
}}
