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

#include <vector>
#include <string>

//#include <luabind/detail/signature_match.hpp>
#include <luabind/detail/overload_rep_base.hpp>
#include <luabind/weak_ref.hpp>

namespace luabind { namespace detail
{
	struct construct_rep
	{
		struct overload_t: public overload_rep_base
		{
			overload_t()
		        : construct_fun(nullptr),
		          wrapped_construct_fun(nullptr),
		          plain_construct_fun(nullptr),
		          needs_backref_(true)
			{
			}

			typedef void*(*construct_ptr)(lua_State*, weak_ref const&);
			typedef void*(*wrapped_construct_ptr)(lua_State*, weak_ref const&);
			typedef void(*get_signature_ptr)(lua_State*, string_class&);

			void set_constructor(construct_ptr f) { construct_fun = f; }
			void set_wrapped_constructor(wrapped_construct_ptr f) { wrapped_construct_fun = f; }

			void* construct(lua_State* L, weak_ref const& backref) const
			{ 
				return construct_fun(L, backref); 
			}

			void* construct_wrapped(lua_State* L, weak_ref const& ref) const { return wrapped_construct_fun(L, ref); } 
			bool has_wrapped_construct() const { return wrapped_construct_fun != nullptr; }

			// For plain values: makes the userdata, leaves it on the stack and returns the value inside it
			typedef void*(*plain_construct_ptr)(lua_State*);
			void set_plain_constructor(plain_construct_ptr f) { plain_construct_fun = f; }
			bool has_plain_construct() const { return plain_construct_fun != nullptr; }
			void* construct_plain(lua_State* L) const { return plain_construct_fun(L); }

			// false when construct_fun ignores its weak_ref argument (plain construct_class)
			void set_needs_backref(bool b) { needs_backref_ = b; }
			bool needs_backref() const { return needs_backref_; }

			// Is one of the arguments an object that is gone? To be asked before anything is made
			void set_dead_check(bool (*f)(lua_State*)) { dead_check = f; }
			bool has_dead_argument(lua_State* L) const { return dead_check && dead_check(L); }

			void set_arity(const int arity) { m_arity = arity; }

		private:

			construct_ptr construct_fun;
			wrapped_construct_ptr wrapped_construct_fun;
			plain_construct_ptr plain_construct_fun;
			bool needs_backref_;
			bool (*dead_check)(lua_State*) = nullptr;

		};

		void swap(construct_rep& x)
		{
			std::swap(x.overloads, overloads);
		}

		vector_class<overload_t> overloads;
	};

}}
