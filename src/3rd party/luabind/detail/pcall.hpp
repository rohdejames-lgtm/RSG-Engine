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

#pragma once

#include <luabind/config.hpp>

struct lua_State;

namespace luabind { namespace detail
{
	LUABIND_API int pcall(lua_State *L, int nargs, int nresults);

	// ai_counters: called around every pcall, first with the number of arguments (the function lies
	// below them on the stack), then with -1. Null = off
	typedef void (*pcall_observer_fun)(lua_State *L, int nargs);
	extern LUABIND_API pcall_observer_fun pcall_observer;

	// lua_lanes: called in front of every pcall and resume while set; it puts what script lanes have
	// written into the scripts' tables and takes itself away. Null = nothing waits
	typedef void (*pcall_before_fun)(lua_State *L);
	extern LUABIND_API pcall_before_fun pcall_before;

	// After a call that failed: tells the game (get_error_callback), which ends it or comes back for an error it can
	// live with. The text of the error on the stack then becomes the result, nil
	LUABIND_API void survive_error(lua_State *L, int nresults);

	LUABIND_API int resume_impl(lua_State *L, int nargs, int nresults);
}}
