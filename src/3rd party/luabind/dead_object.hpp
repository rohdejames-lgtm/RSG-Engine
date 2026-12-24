#pragma once

// Scripts keep pointers to engine objects longer than those live. An object of a class with a userdata_slot is not
// freed when it ends but marked dead (userdata_slot::set_dead), and an object that belongs to a Lua object can let that
// go (forget_userdata in wrapper_base.hpp). A call or a property that gets such an object, as itself or as an argument,
// is then an ordinary error of the script, raised before the C++ function runs.
//
// The check lies in front of the converters (dead_arguments) and only answers dead_call. The error is raised by the
// function Lua called, after its C++ objects are gone and outside of its try blocks: an error of Lua is a structured
// exception on Win64, without /EH it runs no destructors, and catch (...) would take it.

#include <luabind/config.hpp>
#include <luabind/detail/class_rep.hpp>
#include <luabind/detail/object_rep.hpp>
#include <luabind/userdata_slot.hpp>
#include <type_traits>
#include <typeinfo>

struct lua_State;

namespace luabind
{
	struct LUABIND_API dead_objects
	{
		static int raise; // console variable lua_dead_object_error
		// The last call from C++ into Lua ended with an error. Only read it right after a call, and set it to false
		// before if it is not certain that there is one
		static bool last_call_failed;

		// Is the error on this place of the stack one of ours, also if a script caught it and passed it on?
		static bool is_error(lua_State* L, int index);

		// For scripts: call_apart(f, ...) calls f(...) and answers true, or false if f used an object that is gone. That
		// error is in the log then, as after a call from C++, and ends only f. Any other error is as without call_apart
		static int call_apart(lua_State* L);
		static unsigned ended_apart; // how many calls of call_apart ended so
	};

	// What function(args...) answers, or otherwise if the script failed
	template<class R, class F, class... Args>
	R answer_or(const R& otherwise, F& function, const Args&... args)
	{
		dead_objects::last_call_failed = false;
		R result = function(args...);
		return dead_objects::last_call_failed ? otherwise : result;
	}

	namespace detail
	{
		// Instead of the number of results
		constexpr int dead_call = -0x7dead;

		// Raises the error. owner may be null
		LUABIND_API int raise_dead(lua_State* L, const char* owner, const char* name);

		inline int check_dead(lua_State* L, int results, const char* owner, const char* name)
		{
			return results == dead_call ? raise_dead(L, owner, name) : results;
		}

		template<class T, class = void>
		struct has_userdata_slot : std::false_type {};

		template<class T>
		struct has_userdata_slot<T, std::void_t<decltype(std::declval<T&>().luabind_userdata)>> : std::true_type {};

		template<class T>
		bool is_dead_pointer(const T* ptr)
		{
			if constexpr (has_userdata_slot<T>::value)
				return ptr && ptr->luabind_userdata.dead();
			else
				return false;
		}

		template<class T>
		bool is_dead_argument(lua_State* L, int index)
		{
			// Plain structures like vectors never end before their userdata
			if constexpr (std::is_polymorphic_v<T> || has_userdata_slot<T>::value)
			{
				const object_rep* obj = static_cast<const object_rep*>(lua_touserdata(L, index));
				if (!obj)
					return false; // nil
				if (!obj->ptr())
					return true;
				if constexpr (has_userdata_slot<T>::value)
				{
					const std::type_info* type = obj->crep()->type();
					return (type == &typeid(T) || *type == typeid(T)) && is_dead_pointer(static_cast<const T*>(obj->ptr()));
				}
			}
			return false;
		}
	}
}
