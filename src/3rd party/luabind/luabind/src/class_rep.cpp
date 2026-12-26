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
#include <luabind/lua_include.hpp>
#include <luabind/detail/stack_utils.hpp>
#include <luabind/luabind.hpp>
#include <atomic>
#include <utility>
#include <luabind/detail/find_best_match.hpp>

using namespace luabind::detail;

namespace luabind { namespace detail
{
	struct method_name
	{
		method_name(char const* n): name(n) {}
		bool operator()(method_rep const& o) const
		{ return std::strcmp(o.name, name) == 0; }
		char const* name;
	};

	void (*after_call)(lua_State* L, const void* key, int results) = nullptr;
}}


#ifndef LUABIND_NO_ERROR_CHECKING

	string_class luabind::detail::get_overload_signatures_candidates(
			lua_State* L
			, vector_class<const overload_rep_base*>::iterator start
			, vector_class<const overload_rep_base*>::iterator end
			, string_class name)
	{
		string_class s;
		for (; start != end; ++start)
		{
			s += name;
			(*start)->get_signature(L, s);
			s += "\n";
		}
		return s;
	}

#endif


bool luabind::detail::class_rep::counting = false;
int luabind::detail::near_tables = 1;

unsigned luabind::detail::class_rep::next_serial()
{
	static std::atomic<unsigned> last(0);
	return ++last;
}

int luabind::userdata_slot::enabled = 0;

bool luabind::userdata_slot::push(lua_State* L, unsigned serial) const
{
	if (!enabled || m_serial != serial)
		return false;
	detail::getref(L, m_ref);
	return true;
}

void luabind::userdata_slot::store(lua_State* L, unsigned serial)
{
	// Filled already (switched off in between), or left over from a state that is gone
	if (!enabled || m_serial == serial || dead())
		return;
	lua_pushvalue(L, -1);
	m_ref = detail::ref(L);
	m_serial = serial;
}

luabind::detail::class_rep::class_rep(LUABIND_TYPE_INFO type
	, const char* name
	, lua_State* L
	,  void(*destructor)(void*)
	,  void(*const_holder_destructor)(void*)
	, LUABIND_TYPE_INFO holder_type
	, LUABIND_TYPE_INFO const_holder_type
	, void*(*extractor)(void*)
	, const void*(*const_extractor)(void*)
	, void(*const_converter)(void*,void*)
	, void(*construct_holder)(void*,void*)
	, void(*construct_const_holder)(void*,void*)
	, void(*default_construct_holder)(void*)
	, void(*default_construct_const_holder)(void*)
	, void(*adopt_fun)(void*)
	, int holder_size
	, int holder_alignment)

	: m_type(type)
	, m_holder_type(holder_type)
	, m_const_holder_type(const_holder_type)
	, m_extractor(extractor)
	, m_const_extractor(const_extractor)
	, m_const_converter(const_converter)
	, m_construct_holder(construct_holder)
	, m_construct_const_holder(construct_const_holder)
	, m_default_construct_holder(default_construct_holder)
	, m_default_construct_const_holder(default_construct_const_holder)
	, m_adopt_fun(adopt_fun)
	, m_holder_size(holder_size)
	, m_holder_alignment(holder_alignment)
	, m_name(name)
	, m_class_type(cpp_class)
	, m_destructor(destructor)
	, m_const_holder_destructor(const_holder_destructor)
	, m_operator_cache(0)
{
	assert(m_holder_alignment >= 1 && "internal error");

	lua_newtable(L);
	m_near_table = lua_topointer(L, -1);
	m_table_ref.set(L);

	lua_newtable(L);
	m_near_default_table = lua_topointer(L, -1);
	m_default_table_ref.set(L);

	class_registry* r = class_registry::get_registry(L);
	assert((r->cpp_class() != LUA_NOREF) && "you must call luabind::open()");

	detail::getref(L, r->cpp_class());
	lua_setmetatable(L, -2);

	lua_pushvalue(L, -1); // duplicate our user data
	m_self_ref.set(L);

	m_instance_metatable = r->cpp_instance();
}

luabind::detail::class_rep::class_rep(lua_State* L, const char* name)
	: m_type(LUABIND_INVALID_TYPE_INFO)
	, m_holder_type(LUABIND_INVALID_TYPE_INFO)
	, m_const_holder_type(LUABIND_INVALID_TYPE_INFO)
	, m_extractor(0)
	, m_const_extractor(0)
	, m_const_converter(0)
	, m_construct_holder(0)
	, m_construct_const_holder(0)
	, m_default_construct_holder(0)
	, m_default_construct_const_holder(0)
	, m_adopt_fun(0)
	, m_holder_size(0)
	, m_holder_alignment(1)
	, m_name(name)
	, m_class_type(lua_class)
	, m_destructor(0)
	, m_const_holder_destructor(0)
	, m_operator_cache(0)
{
	lua_newtable(L);
	m_near_table = lua_topointer(L, -1);
	m_table_ref.set(L);

	lua_newtable(L);
	m_near_default_table = lua_topointer(L, -1);
	m_default_table_ref.set(L);

	class_registry* r = class_registry::get_registry(L);
	assert((r->cpp_class() != LUA_NOREF) && "you must call luabind::open()");

	detail::getref(L, r->lua_class());
	lua_setmetatable(L, -2);
	lua_pushvalue(L, -1); // duplicate our user data
	m_self_ref.set(L);

	m_instance_metatable = r->lua_instance();
}

// leaves object on lua stack
std::pair<void*,void*> luabind::detail::class_rep::allocate(lua_State* L) const
{
	const int overlap = sizeof(object_rep)&(m_holder_alignment-1);
	const int padding = overlap==0?0:m_holder_alignment-overlap;
	const int size = sizeof(object_rep) + padding + m_holder_size;

	char* mem = static_cast<char*>(lua_newuserdata(L, size));
	char* ptr = mem + sizeof(object_rep) + padding;

	return std::pair<void*,void*>(mem,ptr);
}

void luabind::detail::class_rep::adopt(bool const_obj, void* obj)
{
	if (m_adopt_fun == 0) return;

	if (m_extractor)
	{
		assert(m_const_extractor);
		if (const_obj)
			m_adopt_fun(const_cast<void*>(m_const_extractor(obj)));
		else
			m_adopt_fun(m_extractor(obj));
	}
	else
	{
		m_adopt_fun(obj);
	}
}

int luabind::detail::class_rep::garbage_collector(lua_State* L)
{
	class_rep* crep = static_cast<class_rep*>(lua_touserdata(L, -1));
	for (detail::lua_reference* ref : {&crep->m_self_ref, &crep->m_table_ref, &crep->m_default_table_ref,
			&crep->m_getter_table_ref, &crep->m_constant_table_ref})
		ref->use_state(L);
	crep->~class_rep();
	return 0;
}

int luabind::detail::class_rep::property_getter(lua_State* L)
{
	callback* c = static_cast<callback*>(lua_touserdata(L, lua_upvalueindex(1)));
	const int results = c->func(L, c->pointer_offset);
	if (after_call)
		after_call(L, c, results);
	return check_dead(L, results, nullptr, lua_tostring(L, 2));
}

void luabind::detail::class_rep::make_getter_table(lua_State* L)
{
	lua_newtable(L);
	for (map_class<const char*, callback, ltstr>::iterator i = m_getters.begin(); i != m_getters.end(); ++i)
	{
		lua_pushstring(L, i->first);
		lua_pushlightuserdata(L, &i->second); // entries of a std::map stay where they are
		lua_pushcclosure(L, &property_getter, 1);
		lua_rawset(L, -3);
	}
	m_near_getters = lua_topointer(L, -1);
	m_getter_table_ref.set(L);
	m_getter_count = m_getters.size();
	m_setter_count = m_setters.size();
	for (const auto& setter : m_setters)
		if (m_getters.find(setter.first) == m_getters.end())
			m_setter_count = size_t(-1);
}

void luabind::detail::class_rep::make_constant_table(lua_State* L)
{
	lua_newtable(L);
	for (map_class<const char*, int, ltstr>::const_iterator i = m_static_constants.begin(); i != m_static_constants.end(); ++i)
	{
		lua_pushstring(L, i->first);
		lua_pushnumber(L, i->second);
		lua_rawset(L, -3);
	}
	m_near_constants = lua_topointer(L, -1);
	m_constant_table_ref.set(L);
	m_constant_count = m_static_constants.size();
}

// The same places in the same order as gettable and lua_class_gettable
int luabind::detail::class_rep::find_instance_index(const void* ud, const char* key, size_t len, luaJIT_IndexPlan* plan)
{
#ifdef LUABIND_NO_ERROR_CHECKING
	const object_rep* obj = static_cast<const object_rep*>(ud);
	if (len >= 4 && key[0] == '_' && !std::strcmp(key, "__ok"))
		return 0;

	const bool near_ones = near_tables != 0;
	const class_rep* crep = obj->crep();
	plan->nref = 0;
	if (obj->get_lua_table().is_valid())
	{
		plan->near_ref[0] = near_ones ? obj->near_table() : nullptr;
		plan->ref[plan->nref++] = obj->get_lua_table().get_ref();
	}
	plan->near_ref[plan->nref] = near_ones ? crep->m_near_table : nullptr;
	plan->ref[plan->nref++] = crep->m_table_ref.get_ref();
	plan->getters = plan->complete = 0;
	if (crep->getter_table_valid())
	{
		plan->near_getters = near_ones ? crep->m_near_getters : nullptr;
		plan->getters = crep->m_getter_table_ref.get_ref();
		plan->complete = 1;
	}
	return 1;
#else
	return 0; // the functions check more than they look up
#endif
}

// The same places in the same order as static_class_gettable
int luabind::detail::class_rep::find_static_index(const void* ud, const char*, size_t, luaJIT_IndexPlan* plan)
{
	const bool near_ones = near_tables != 0;
	const class_rep* crep = static_cast<const class_rep*>(ud);
	plan->nref = 0;
	plan->near_ref[0] = near_ones ? crep->m_near_default_table : nullptr;
	plan->ref[plan->nref++] = crep->m_default_table_ref.get_ref();
	plan->getters = plan->complete = 0;
	if (crep->constant_table_valid())
	{
		plan->near_ref[plan->nref] = near_ones ? crep->m_near_constants : nullptr;
		plan->ref[plan->nref++] = crep->m_constant_table_ref.get_ref();
#ifdef LUABIND_NO_ERROR_CHECKING
		plan->complete = 1; // otherwise an unknown name is an error
#endif
	}
	return 1;
}

// lua_class_settable writes every name without a setter into the object's own table
int luabind::detail::class_rep::find_own_table(const void* ud, const char*, size_t, luaJIT_IndexPlan* plan)
{
#ifdef LUABIND_NO_ERROR_CHECKING
	const object_rep* obj = static_cast<const object_rep*>(ud);
	if (!near_tables || !obj->get_lua_table().is_valid() || !obj->near_table())
		return 0;
	const class_rep* crep = obj->crep();
	if (!crep->getter_table_valid() || crep->m_setter_count != crep->m_setters.size())
		return 0;
	plan->near_ref[0] = obj->near_table();
	plan->near_getters = crep->m_near_getters;
	return 1;
#else
	return 0;
#endif
}

const void* luabind::detail::class_rep::fixed_name(lua_State* L, const char* name)
{
	for (known_name& known : m_known_names)
	{
		if (known.name == name)
			return known.fixed;
		if (!known.name)
		{
			known.fixed = luaJIT_fixedname(L, name);
			known.name = name;
			return known.fixed;
		}
	}
	return nullptr;
}

bool luabind::detail::class_rep::select_near(lua_State* L, const char* name)
{
	const object_rep* obj = static_cast<const object_rep*>(lua_touserdata(L, -1));
	if (!obj)
		return false;
	class_rep* crep = const_cast<class_rep*>(obj->crep());
	const void* fixed = crep->fixed_name(L, name);
	if (!fixed || !luaJIT_pushfield(L, crep->m_near_table, fixed))
		return false;
	if (lua_iscfunction(L, -1) && lua_getupvalue(L, -1, 3))
	{
		const bool ours = lua_touserdata(L, -1) == reinterpret_cast<void*>(0x1337);
		lua_pop(L, 1);
		if (ours)
		{
			// Not replaced by a script: the default implementation
			lua_pop(L, 1);
			if (!luaJIT_pushfield(L, crep->m_near_default_table, fixed))
				return false;
		}
	}
	lua_insert(L, -2);
	return true;
}

int luabind::detail::class_rep::cast_to(LUABIND_TYPE_INFO target_type, ptrdiff_t& pointer_offset) const
{
	if (m_type == target_type)
		return 0;

	cast_answer& c = m_casts[(reinterpret_cast<size_t>(target_type) >> 4) & 3];
	if (c.target != target_type)
	{
		ptrdiff_t offset = 0;
		c.steps = implicit_cast(this, target_type, offset);
		c.offset = offset;
		c.target = target_type;
	}
	pointer_offset = c.offset;
	return c.steps;
}

void luabind::detail::class_rep::make_direct_calls()
{
	free_direct_calls();
#if defined(LUABIND_NO_ERROR_CHECKING) && defined(LUABIND_NO_EXCEPTIONS)
	size_t count = 0;
	for (list_class<method_rep>::const_iterator m = m_methods.begin(); m != m_methods.end(); ++m)
		if (m->overloads().size() == 1)
			count += m->overloads()[0].has_static() ? 2 : 1;
	if (!count)
		return;
	m_direct_memory = call_allocator(nullptr, count * direct_call_size + 63);
	m_direct_calls = reinterpret_cast<char*>((reinterpret_cast<size_t>(m_direct_memory) + 63) & ~size_t(63));
#endif
}

void luabind::detail::class_rep::free_direct_calls()
{
	for (size_t i = 0; i < m_direct_count; ++i)
		direct_call_at(i)->~direct_call();
	if (m_direct_memory)
		call_allocator(m_direct_memory, 0);
	m_direct_memory = nullptr;
	m_direct_calls = nullptr;
	m_direct_count = 0;
}

// lua stack: userdata, key
int luabind::detail::class_rep::gettable(lua_State* L)
{
	// if key is nil, return nil
	if (lua_isnil(L, 2))
	{
		lua_pushnil(L);
		return 1;
	}

	object_rep* obj = static_cast<object_rep*>(lua_touserdata(L, 1));

	// From the next time on find_instance_index can answer
	if (!obj->crep()->getter_table_valid())
		obj->crep()->make_getter_table(L);

	// we have to ignore the first argument since this may point to
	// a method that is not present in this class (but in a subclass)
	const char* key = lua_tostring(L, 2);

#ifndef LUABIND_NO_ERROR_CHECKING

	if (std::strlen(key) != lua_strlen(L, 2))
	{
		{
			string_class msg("luabind does not support "
				"member names with extra nulls:\n");
			msg += string_class(lua_tostring(L, 2), lua_strlen(L, 2));
			lua_pushstring(L, msg.c_str());
		}
		lua_error(L);
	}

#endif

	// special case to see if this is a null-pointer
	if (key && !std::strcmp(key, "__ok"))
	{
		class_rep* crep = obj->crep();

		void* p = crep->extractor() ? crep->extractor()(obj->ptr())
			: obj->ptr();

		lua_pushboolean(L, p != 0);
		return 1;
	}

// First, look in the instance's table
	detail::lua_reference const& tbl = obj->get_lua_table();
	if (tbl.is_valid())
	{
		tbl.get(L);
		lua_pushvalue(L, 2);
		lua_gettable(L, -2);
		if (!lua_isnil(L, -1)) 
		{
			lua_remove(L, -2); // more table
			return 1;
		}
		lua_pop(L, 2);
	}

// Then look in the class' table for this member
	obj->crep()->get_table(L);
	lua_pushvalue(L, 2);
	lua_gettable(L, -2);

	if (!lua_isnil(L, -1)) 
	{
		lua_remove(L, -2); // more table
		return 1;
	}
	lua_pop(L, 2);

	// a table, an object or a boolean as key names no property (key is null)
	map_class<const char*, callback, ltstr>::iterator j = key ? m_getters.find(key) : m_getters.end();
	if (j != m_getters.end())
	{
		// the name is a data member
		return check_dead(L, j->second.func(L, j->second.pointer_offset), nullptr, key);
	}

	lua_pushnil(L);
	return 1;
}

// called from the metamethod for __newindex
// the object pointer is passed on the lua stack
// lua stack: userdata, key, value
bool luabind::detail::class_rep::settable(lua_State* L)
{
	// if the key is 'nil' fail
	if (lua_isnil(L, 2)) return false;

	// we have to ignore the first argument since this may point to
	// a method that is not present in this class (but in a subclass)

	const char* key = lua_tostring(L, 2);

	if (key && std::strlen(key) == lua_strlen(L, 2))
	{
		map_class<const char*, callback, ltstr>::iterator j = m_setters.find(key);
		if (j != m_setters.end())
		{
			// the name is a data member
#ifndef LUABIND_NO_ERROR_CHECKING
			if (j->second.match(L, 3) < 0)
			{
				string_class msg("the attribute '");
				msg += m_name;
				msg += ".";
				msg += key;
				msg += "' is of type: ";
				j->second.sig(L, msg);
				msg += "\nand does not match: (";
				msg += stack_content_by_name(L, 3);
				msg += ")";

				// log the callstack
				luabind::object debug_space = luabind::get_globals(L)["debug"];
				luabind::object traceback = debug_space["traceback"];
				string_class tracebackstr = luabind::call_function<string_class>(traceback);
				msg += "\n traceback: \n";
				msg += tracebackstr;

				lua_pushstring(L, msg.c_str());
				return false;
			}
#endif
			check_dead(L, j->second.func(L, j->second.pointer_offset), m_name, key);
			return true;
		}

		if (m_getters.find(key) != m_getters.end())
		{
			// this means that we have a getter but no
			// setter for an attribute. We will then fail
			// because that attribute is read-only
			string_class msg("the attribute '");
			msg += m_name;
			msg += ".";
			msg += key;
			msg += "' is read only";

			// log the callstack
			luabind::object debug_space = luabind::get_globals(L)["debug"];
			luabind::object traceback = debug_space["traceback"];
			string_class tracebackstr = luabind::call_function<string_class>(traceback);
			msg += "\n traceback: \n";
			msg += tracebackstr;

			lua_pushstring(L, msg.c_str());
			return false;
		}
	}

	// set the attribute to the object's table
	object_rep* obj = static_cast<object_rep*>(lua_touserdata(L, 1));
	detail::lua_reference& tbl = obj->get_lua_table();
	if (!tbl.is_valid())
	{
		// this is the first time we are trying to add
		// a member to this instance, create the table.
		lua_newtable(L);
		lua_pushvalue(L, -1);
		tbl.set(L);
		obj->find_near_table(L);
		obj->keep_reference(L, 1, tbl);
	}
	else
	{
		tbl.get(L);
	}
	lua_pushvalue(L, 2);
	lua_pushvalue(L, 3);
	lua_settable(L, 4);
	lua_pop(L, 3);
	return true;
}

int class_rep::gettable_dispatcher(lua_State* L)
{
	object_rep* obj = static_cast<object_rep*>(lua_touserdata(L, 1));
	return obj->crep()->gettable(L);
}

// this is called as __newindex metamethod on every instance of this class
int luabind::detail::class_rep::settable_dispatcher(lua_State* L)
{
	object_rep* obj = static_cast<object_rep*>(lua_touserdata(L, 1));

#ifndef LUABIND_NO_ERROR_CHECKING
	bool success =
#endif // #ifndef LUABIND_NO_ERROR_CHECKING
		obj->crep()->settable(L);

#ifndef LUABIND_NO_ERROR_CHECKING

	if (!success)
	{
		// class_rep::settable() will leave
		// error message on the stack in case
		// of failure
		lua_error(L);
	}

#endif

	return 0;
}


int luabind::detail::class_rep::operator_dispatcher(lua_State* L)
{
	for (int i = 0; i < 2; ++i)
	{
		if (is_class_object(L, 1 + i))
		{
            int nargs = lua_gettop(L);

            lua_pushvalue(L, lua_upvalueindex(1));
			lua_gettable(L, 1 + i);

			if (lua_isnil(L, -1))
			{
				lua_pop(L, 1);
				continue;
			}

			lua_insert(L, 1); // move the function to the bottom

            nargs = lua_toboolean(L, lua_upvalueindex(2)) ? 1 : nargs;

            if (lua_toboolean(L, lua_upvalueindex(2))) // remove trailing nil
                lua_remove(L, 3);

            lua_call(L, nargs, 1);
            return 1;
		}
	}

	object_rep* obj = static_cast<object_rep*>(lua_touserdata(L, 1));
	class_rep* crep = obj->crep();
	auto ptr = lua_tostring(L, lua_upvalueindex(1));
	if (ptr && std::strcmp(ptr, "__tostring") == 0)
	{
		lua_pop(L, lua_gettop(L));
		lua_pushstring(L, crep->name());
		return 1;
	}
	lua_pop(L, lua_gettop(L));

	char err_str[512];
	sprintf(err_str, "! No such operator [%s] defined in class [%s]", ptr, crep->name());
	lua_pushstring(L, err_str);

	lua_error(L);

	return 0;
}

// this is called as metamethod __call on the class_rep.
int luabind::detail::class_rep::constructor_dispatcher(lua_State* L)
{
	class_rep* crep = static_cast<class_rep*>(lua_touserdata(L, 1));
	construct_rep* rep = &crep->m_constructor;

	bool ambiguous = false;
	int match_index = -1;
	int min_match = std::numeric_limits<int>::max();
	[[maybe_unused]]bool found = false;

#ifdef LUABIND_NO_ERROR_CHECKING

	if (rep->overloads.size() == 1)
	{
		match_index = 0;
	}
	else
	{

#endif

		int num_params = lua_gettop(L) - 1;
		found = find_best_match(L, &rep->overloads.front(), rep->overloads.size(), sizeof(construct_rep::overload_t), ambiguous, min_match, match_index, num_params);

#ifdef LUABIND_NO_ERROR_CHECKING
	}

#else

	if (!found)
	{
		{
			string_class msg("no constructor of '");
			msg += crep->name();
			msg += "' matched the arguments (";
			msg += stack_content_by_name(L, 2);
			msg += ")\n candidates are:\n";

			msg += get_overload_signatures(L, rep->overloads.begin(), rep->overloads.end(), crep->name());

			// log the callstack
			luabind::object debug_space = luabind::get_globals(L)["debug"];
			luabind::object traceback = debug_space["traceback"];
			string_class tracebackstr = luabind::call_function<string_class>(traceback);
			msg += "\n traceback: \n";
			msg += tracebackstr;

			lua_pushstring(L, msg.c_str());
		}
		lua_error(L);
	}
	else if (ambiguous)
	{
		{
			string_class msg("call of overloaded constructor '");
			msg += crep->m_name;
			msg +=  "(";
			msg += stack_content_by_name(L, 2);
			msg += ")' is ambiguous\nnone of the overloads have a best conversion:\n";

			vector_class<const overload_rep_base*> candidates;
			find_exact_match(L, &rep->overloads.front(), rep->overloads.size(), sizeof(construct_rep::overload_t), min_match, num_params, candidates);
			msg += get_overload_signatures_candidates(L, candidates.begin(), candidates.end(), crep->name());

			// log the callstack
			luabind::object debug_space = luabind::get_globals(L)["debug"];
			luabind::object traceback = debug_space["traceback"];
			string_class tracebackstr = luabind::call_function<string_class>(traceback);
			msg += "\n traceback: \n";
			msg += tracebackstr;

			lua_pushstring(L, msg.c_str());
		}
		lua_error(L);
	}

#endif

#ifndef LUABIND_NO_EXCEPTIONS

	try
	{

#endif
		void* obj_rep;
		void* held;

		crep->count_made(class_rep::made_by_script);
		const construct_rep::overload_t& overload = rep->overloads[match_index];
		if (overload.has_dead_argument(L))
			return raise_dead(L, nullptr, crep->name());
		if (overload.has_plain_construct() && !crep->has_holder())
		{
			finish_plain_value(overload.construct_plain(L), crep);
			detail::getref(L, crep->m_instance_metatable);
			lua_setmetatable(L, -2);
			return 1;
		}

		std::tie(obj_rep,held) = crep->allocate(L);

		// the weak ref costs an allocation and registry/table writes; only wrapped constructors use it
		void* object_ptr = overload.needs_backref()
			? overload.construct(L, weak_ref(L, -1))
			: overload.construct(L, weak_ref());

		if (crep->has_holder())
		{
			crep->m_construct_holder(held, object_ptr);
			object_ptr = held;
		}
		new(obj_rep) object_rep(object_ptr, crep, object_rep::owner, crep->destructor());

		detail::getref(L, crep->m_instance_metatable);
		lua_setmetatable(L, -2);
		return 1;

#ifndef LUABIND_NO_EXCEPTIONS

	}
    
    catch(const error&)
    {
    }
	catch(const std::exception& e)
	{
		lua_pushstring(L, e.what());
	}
	catch(const char* s)
	{
		lua_pushstring(L, s);
	}
	catch(...)
	{
		{
			string_class msg = crep->name();
			msg += "() threw an exception";
			lua_pushstring(L, msg.c_str());
		}
	}

	// we can only reach this line if an exception was thrown
	lua_error(L);
	return 0; // will never be reached

#endif

}

/*
	the functions dispatcher assumes the following:

	upvalues:
	1: method_rep* method, points to the method_rep that this dispatcher is to call
	2: boolean force_static, is true if this is to be a static call
       and false if it is a normal call (= virtual if possible).
	3: 0x1337, tells such a function from others
	4: direct_call*, the function to call if there is no choice of overloads, or null

	stack:
	1: object_rep* self, points to the object the call is being made on
*/

int luabind::detail::class_rep::function_dispatcher(lua_State* L)
{
#ifndef NDEBUG

/*	lua_Debug tmp_;
	assert(lua_getinfo(L, "u", &tmp_));
	assert(tmp_.nups == 2);*/
	assert(lua_type(L, lua_upvalueindex(1)) == LUA_TLIGHTUSERDATA);
	assert(lua_type(L, lua_upvalueindex(2)) == LUA_TBOOLEAN);
	assert(lua_type(L, lua_upvalueindex(3)) == LUA_TLIGHTUSERDATA);
	assert(lua_touserdata(L, lua_upvalueindex(3)) == reinterpret_cast<void*>(0x1337));



//	assert(lua_type(L, 1) == LUA_TUSERDATA);

#endif

#if defined(LUABIND_NO_ERROR_CHECKING) && defined(LUABIND_NO_EXCEPTIONS)
	// The only overload of a method is called without a look at the arguments. Same steps as at the end of this function
	if (const direct_call* call = static_cast<const direct_call*>(lua_touserdata(L, lua_upvalueindex(4))))
	{
		int results = 0;
		bool success = true;
		try
		{
			results = (*call)(L);
		}
		catch (...)
		{
			auto cb = get_error_callback_not_crash();
			if (cb)
				cb(L);
			success = false;
		}
		if (!success)
			results = (*call)(L);
		if (after_call)
			after_call(L, lua_touserdata(L, lua_upvalueindex(1)), results);
		if (results == dead_call)
		{
			const method_rep* rep = static_cast<const method_rep*>(lua_touserdata(L, lua_upvalueindex(1)));
			return raise_dead(L, rep->crep->name(), rep->name);
		}
		return results;
	}
#endif

	method_rep* rep = static_cast<method_rep*>(lua_touserdata(L, lua_upvalueindex(1)));
	int force_static_call = lua_toboolean(L, lua_upvalueindex(2));

	bool ambiguous = false;
	int match_index = -1;
	int min_match = std::numeric_limits<int>::max();
	[[maybe_unused]]bool found;

#ifdef LUABIND_NO_ERROR_CHECKING
	if (rep->overloads().size() == 1)
	{
		match_index = 0;
	}
	else
	{
#endif

		int num_params = lua_gettop(L) /*- 1*/;
		auto begin_value = rep->overloads().empty() ? 0 : &rep->overloads().front();
		found = find_best_match(L, begin_value, rep->overloads().size(), sizeof(overload_rep), ambiguous, min_match, match_index, num_params);

#ifdef LUABIND_NO_ERROR_CHECKING

	}

#else

	if (!found)
	{
		{
			string_class msg = "no overload of  '";
			msg += rep->crep->name();
			msg += ":";
			msg += rep->name;
			msg += "' matched the arguments (";
			msg += stack_content_by_name(L, 1);
			msg += ")\ncandidates are:\n";

			string_class function_name;
			function_name += rep->crep->name();
			function_name += ":";
			function_name += rep->name;

			msg += get_overload_signatures(L, rep->overloads().begin(), rep->overloads().end(), function_name);

			// log the callstack
			luabind::object debug_space = luabind::get_globals(L)["debug"];
			luabind::object traceback = debug_space["traceback"];
			string_class tracebackstr = luabind::call_function<string_class>(traceback);
			msg += "\n traceback: \n";
			msg += tracebackstr;

			lua_pushstring(L, msg.c_str());
		}
		lua_error(L);
	}
	else if (ambiguous)
	{
		{
			string_class msg = "call of overloaded  '";
			msg += rep->crep->name();
			msg += ":";
			msg += rep->name;
			msg += "(";
			msg += stack_content_by_name(L, 1);
			msg += ")' is ambiguous\nnone of the overloads have a best conversion:\n";

			vector_class<const overload_rep_base*> candidates;
			find_exact_match(L, &rep->overloads().front(), rep->overloads().size(), sizeof(overload_rep), min_match, num_params, candidates);

			string_class function_name;
			function_name += rep->crep->name();
			function_name += ":";
			function_name += rep->name;

			msg += get_overload_signatures_candidates(L, candidates.begin(), candidates.end(), function_name);

			// log the callstack
			luabind::object debug_space = luabind::get_globals(L)["debug"];
			luabind::object traceback = debug_space["traceback"];
			string_class tracebackstr = luabind::call_function<string_class>(traceback);
			msg += "\n traceback: \n";
			msg += tracebackstr;

			lua_pushstring(L, msg.c_str());
		}
		lua_error(L);
	}

#endif

	// a call that matched no overload raises an error instead of indexing before the overload table
	if (match_index < 0)
	{
		{
			string_class msg = "no matching overload for '";
			msg += rep->name;
			msg += "'";
			lua_pushstring(L, msg.c_str());
		}

		lua_error(L);
	}

#ifndef LUABIND_NO_EXCEPTIONS

	try
	{

#else
        bool success = true;
        int results = 0;
        bool called = false;
        try
        {

            const overload_rep& o = rep->overloads()[match_index];

            if (force_static_call && !o.has_static())
            {
                lua_pushstring(L, "pure virtual function called");
            }
            else
            {
                results = o.call(L, force_static_call != 0);
                called = true;
            }
        }
        catch (...)
        {
            auto cb = get_error_callback_not_crash();
            if (cb)
            {
                cb(L);
            }
            success = false;
        }

        if (!success)
        {
            // Execute it any way to not crash in game
            const overload_rep& o = rep->overloads()[match_index];

            if (force_static_call && !o.has_static())
            {
                lua_pushstring(L, "pure virtual function called");
            }
            else
            {
                results = o.call(L, force_static_call != 0);
                called = true;
            }
        }

        if (called)
        {
            if (after_call)
                after_call(L, rep, results);
            return check_dead(L, results, rep->crep->name(), rep->name);
        }
#endif
#ifndef LUABIND_NO_EXCEPTIONS

	}
    catch(const error&)
    {
    }
    catch(const std::exception& e)
	{
		lua_pushstring(L, e.what());
	}
	catch (const char* s)
	{
		lua_pushstring(L, s);
	}
	catch(...)
	{
		string_class msg = rep->crep->name();
		msg += ":";
		msg += rep->name;
		msg += "() threw an exception";
		lua_pushstring(L, msg.c_str());
	}

#endif

	// we can only reach this line if an error occured
	lua_error(L);
	return 0; // will never be reached
}

void luabind::detail::class_rep::add_base_class(const luabind::detail::class_rep::base_info& binfo)
{
	// If you hit this assert you are deriving from a type that is not registered
	// in lua. That is, in the class_<> you are giving a baseclass that isn't registered.
	// Please note that if you don't need to have access to the base class or the
	// conversion from the derived class to the base class, you don't need
	// to tell luabind that it derives.
	assert(binfo.base && "You cannot derive from an unregistered type");

	class_rep* bcrep = binfo.base;

	// import all functions from the base
	typedef list_class<detail::method_rep> methods_t;

	for (methods_t::const_iterator i = bcrep->m_methods.begin();
		i != bcrep->m_methods.end(); ++i)
    {
        auto copy = *i;
		add_method(std::move(copy));
    }

	// import all getters from the base
	for (map_class<const char*, callback, ltstr>::const_iterator i = bcrep->m_getters.begin(); 
			i != bcrep->m_getters.end(); ++i)
	{
		callback& m = m_getters[i->first];
		m.pointer_offset = i->second.pointer_offset + binfo.pointer_offset;
		m.func = i->second.func;

#ifndef LUABIND_NO_ERROR_CHECKING
		m.match = i->second.match;
		m.sig = i->second.sig;
#endif
	}

	// import all setters from the base
	for (map_class<const char*, callback, ltstr>::const_iterator i = bcrep->m_setters.begin(); 
			i != bcrep->m_setters.end(); ++i)
	{
		callback& m = m_setters[i->first];
		m.pointer_offset = i->second.pointer_offset + binfo.pointer_offset;
		m.func = i->second.func;

#ifndef LUABIND_NO_ERROR_CHECKING
		m.match = i->second.match;
		m.sig = i->second.sig;
#endif
	}

	// import all static constants
	for (map_class<const char*, int, ltstr>::const_iterator i = bcrep->m_static_constants.begin(); 
			i != bcrep->m_static_constants.end(); ++i)
	{
		int& v = m_static_constants[i->first];
		v = i->second;
	}

	// import all operators
	for (int i = 0; i < number_of_operators; ++i)
	{
		for (vector_class<operator_callback>::const_iterator j = bcrep->m_operators[i].begin(); 
				j != bcrep->m_operators[i].end(); ++j)
			m_operators[i].push_back(*j);
	}

	// also, save the baseclass info to be used for typecasts
	m_bases.push_back(binfo);
	forget_casts();
}

int luabind::detail::class_rep::super_callback(lua_State* L)
{
	int args = lua_gettop(L);
		
	object_rep* obj = static_cast<object_rep*>(lua_touserdata(L, lua_upvalueindex(2)));
	class_rep* crep = static_cast<class_rep*>(lua_touserdata(L, lua_upvalueindex(1)));
	class_rep* base = crep->bases()[0].base;

	if (base->get_class_type() == class_rep::lua_class)
	{
		if (base->bases().empty())
		{
			obj->set_flags(obj->flags() & ~object_rep::call_super);

			lua_pushstring(L, "super");
			lua_pushnil(L);
			lua_settable(L, LUA_GLOBALSINDEX);
		}
		else
		{
			lua_pushstring(L, "super");
			lua_pushlightuserdata(L, base);
			lua_pushvalue(L, lua_upvalueindex(2));
			lua_pushcclosure(L, super_callback, 2);
			lua_settable(L, LUA_GLOBALSINDEX);
		}

		base->get_table(L);
		lua_pushstring(L, "__init");
		lua_gettable(L, -2);
		lua_insert(L, 1);
		lua_pop(L, 1);

		lua_pushvalue(L, lua_upvalueindex(2));
		lua_insert(L, 2);

		lua_call(L, args + 1, 0);

		// TODO: instead of clearing the global variable "super"
		// store it temporarily in the registry. maybe we should
		// have some kind of warning if the super global is used?
		lua_pushstring(L, "super");
		lua_pushnil(L);
		lua_settable(L, LUA_GLOBALSINDEX);
	}
	else
	{
		obj->set_flags(obj->flags() & ~object_rep::call_super);

		// we need to push some garbage at index 1 to make the construction work
		lua_pushboolean(L, 1);
		lua_insert(L, 1);

		construct_rep* rep = &base->m_constructor;

		bool ambiguous = false;
		int match_index = -1;
		int min_match = std::numeric_limits<int>::max();
		[[maybe_unused]]bool found;
			
#ifdef LUABIND_NO_ERROR_CHECKING

		if (rep->overloads.size() == 1)
		{
			match_index = 0;
		}
		else
		{

#endif

			int num_params = lua_gettop(L) - 1;
			found = find_best_match(L, &rep->overloads.front(), rep->overloads.size(), sizeof(construct_rep::overload_t), ambiguous, min_match, match_index, num_params);

#ifdef LUABIND_NO_ERROR_CHECKING

		}

#else
				
		if (!found)
		{
			{
				string_class msg = "no constructor of '";
				msg += base->m_name;
				msg += "' matched the arguments (";
				msg += stack_content_by_name(L, 2);
				msg += ")";
				lua_pushstring(L, msg.c_str());
			}
			lua_error(L);
		}
		else if (ambiguous)
		{
			{
				string_class msg = "call of overloaded constructor '";
				msg += base->m_name;
				msg +=  "(";
				msg += stack_content_by_name(L, 2);
				msg += ")' is ambiguous";
				lua_pushstring(L, msg.c_str());
			}
			lua_error(L);
		}

			// TODO: should this be a warning or something?
/*
			// since the derived class is a lua class
			// it may have reimplemented virtual functions
			// therefore, we have to instantiate the Basewrapper
			// if there is no basewrapper, throw a run-time error
			if (!rep->overloads[match_index].has_wrapped_construct())
			{
				{
					string_class msg = "Cannot derive from C++ class '";
					msg += base->name();
					msg += "'. It does not have a wrapped type";
					lua_pushstring(L, msg.c_str());
				}
				lua_error(L);
			}
*/
#endif

		// Before the C++ objects below are made
		if (rep->overloads[match_index].has_dead_argument(L))
			return raise_dead(L, nullptr, base->name());

#ifndef LUABIND_NO_EXCEPTIONS

		try
		{

#endif
			weak_ref backref;
			if (rep->overloads[match_index].needs_backref())
			{
				lua_pushvalue(L, lua_upvalueindex(2));
				weak_ref(L, -1).swap(backref);
				lua_pop(L, 1);
			}

			void* storage_ptr = obj->ptr();		

			if (!rep->overloads[match_index].has_wrapped_construct())
			{
				// if the type doesn't have a wrapped type, use the ordinary constructor
				void* instance = rep->overloads[match_index].construct(L, backref);

				if (crep->has_holder())
				{
					crep->m_construct_holder(storage_ptr, instance);
				}
				else
				{
					obj->set_object(instance);
				}
			}
			else
			{
				// get reference to lua object
/*				lua_pushvalue(L, lua_upvalueindex(2));
				detail::lua_reference ref;
				ref.set(L);
				void* instance = rep->overloads[match_index].construct_wrapped(L, ref);*/

				void* instance = rep->overloads[match_index].construct_wrapped(L, backref);

				if (crep->has_holder())
				{
					crep->m_construct_holder(storage_ptr, instance);			
				}
				else
				{
					obj->set_object(instance);
				}
			}
			// TODO: is the wrapped type destructed correctly?
			// it should, since the destructor is either the wrapped type's
			// destructor or the base type's destructor, depending on wether
			// the type has a wrapped type or not.
			obj->set_destructor(base->destructor());
			return 0;

#ifndef LUABIND_NO_EXCEPTIONS

		}
        catch(const error&)
        {
        }
        catch(const std::exception& e)
		{
			lua_pushstring(L, e.what());
		}
		catch(const char* s)
		{
			lua_pushstring(L, s);
		}
		catch(...)
		{
			string_class msg = base->m_name;
			msg += "() threw an exception";
			lua_pushstring(L, msg.c_str());
		}
		// can only be reached if an exception was thrown
		lua_error(L);
#endif
	}

	return 0;

}



int luabind::detail::class_rep::lua_settable_dispatcher(lua_State* L)
{
	class_rep* crep = static_cast<class_rep*>(lua_touserdata(L, 1));

	// get first table
	crep->get_table(L);

	// copy key, value
	lua_pushvalue(L, -3);
	lua_pushvalue(L, -3);
	lua_rawset(L, -3);
	// pop table
	lua_pop(L, 1);

	// get default table
	crep->get_default_table(L);
	lua_replace(L, 1);
	lua_rawset(L, -3);

	crep->m_operator_cache = 0; // invalidate cache
	crep->virtuals = kept_virtuals();
	
	return 0;
}

int luabind::detail::class_rep::construct_lua_class_callback(lua_State* L)
{
	class_rep* crep = static_cast<class_rep*>(lua_touserdata(L, 1));

	int args = lua_gettop(L);

	// lua stack: crep <arguments>

	lua_newtable(L);
	detail::lua_reference ref;
	ref.set(L);

	bool has_bases = !crep->bases().empty();
		
	if (has_bases)
	{
		lua_pushstring(L, "super");
		lua_pushvalue(L, 1); // crep
	}

	// lua stack: crep <arguments> "super" crep
	// or
	// lua stack: crep <arguments>

	// if we have a baseclass we set the flag to say that the super has not yet been called
	// we will use this flag later to check that it actually was called from __init()
	int flags = object_rep::lua_class | object_rep::owner | (has_bases ? object_rep::call_super : 0);

//	void* obj_ptr = lua_newuserdata(L, sizeof(object_rep));
	void* obj_ptr;
	void* held_storage;

	crep->count_made(class_rep::made_by_script);
	std::tie(obj_ptr, held_storage) = crep->allocate(L);
	(new(obj_ptr) object_rep(crep, flags, ref))->set_object(held_storage);

	detail::getref(L, crep->metatable_ref());
	lua_setmetatable(L, -2);

	// lua stack: crep <arguments> "super" crep obj_ptr
	// or
	// lua stack: crep <arguments> obj_ptr

	if (has_bases)	lua_pushvalue(L, -1); // obj_ptr
	lua_replace(L, 1); // obj_ptr

	// lua stack: obj_ptr <arguments> "super" crep obj_ptr
	// or
	// lua stack: obj_ptr <arguments>

	if (has_bases)
	{
		lua_pushcclosure(L, super_callback, 2);
		// lua stack: crep <arguments> "super" function
		lua_settable(L, LUA_GLOBALSINDEX);
	}

	// lua stack: crep <arguments>

	lua_pushvalue(L, 1);
	lua_insert(L, 1);

	crep->get_table(L);
	lua_pushstring(L, "__init");
	lua_gettable(L, -2);

#ifndef LUABIND_NO_ERROR_CHECKING

	// TODO: should this be a run-time error?
	// maybe the default behavior should be to just call
	// the base calss' constructor. We should register
	// the super callback funktion as __init
	if (!lua_isfunction(L, -1))
	{
		{
			string_class msg = crep->name();
			msg += ":__init is not defined";
			lua_pushstring(L, msg.c_str());
		}
		lua_error(L);
	}

#endif

	lua_insert(L, 2); // function first on stack
	lua_pop(L, 1);
	// TODO: lua_call may invoke longjump! make sure we don't have any memory leaks!
	// we don't have any stack objects here
	lua_call(L, args, 0);

#ifndef LUABIND_NO_ERROR_CHECKING

	object_rep* obj = static_cast<object_rep*>(obj_ptr);
	if (obj->flags() & object_rep::call_super)
	{
		lua_pushstring(L, "derived class must call super on base");
		lua_error(L);
	}

#endif

	return 1;
}

// called from the metamethod for __index
// obj is the object pointer
int luabind::detail::class_rep::lua_class_gettable(lua_State* L)
{
	object_rep* obj = static_cast<object_rep*>(lua_touserdata(L, 1));
	class_rep* crep = obj->crep();

#ifndef LUABIND_NO_ERROR_CHECKING

	if (obj->flags() & object_rep::call_super)
	{
		lua_pushstring(L, "derived class must call super on base");
		lua_error(L);
	}

#endif

	// we have to ignore the first argument since this may point to
	// a method that is not present in this class (but in a subclass)

	// From the next time on find_instance_index can answer
	if (!crep->getter_table_valid())
		crep->make_getter_table(L);

	// BUG: This might catch members called "__ok\0foobar"
	const char* key		= lua_tostring(L, 2);
	const char* _ok_	= "__ok";

	if (key && !std::strcmp(key, _ok_))
	{
		class_rep* pCrep = obj->crep();

		void* p = pCrep->extractor() ? pCrep->extractor()(obj->ptr())
			: obj->ptr();

		lua_pushboolean(L, p != 0);
		return 1;
	}
	
	// first look in the instance's table
	detail::lua_reference const& tbl = obj->get_lua_table();
	assert(tbl.is_valid());
	tbl.get(L);
	lua_pushvalue(L, 2);
	lua_gettable(L, -2);
	if (!lua_isnil(L, -1)) 
	{
		lua_remove(L, -2); // remove table
		return 1;
	}
	lua_pop(L, 2);

	// then look in the class' table
	crep->get_table(L);
	lua_pushvalue(L, 2);
	lua_gettable(L, -2);

	if (!lua_isnil(L, -1)) 
	{
		lua_remove(L, -2); // more table
		return 1;
	}

	lua_pop(L, 2);

	if (lua_isnil(L, 2))
	{
		lua_pushnil(L);
		return 1;
	}

	// a table, an object or a boolean as key names no property (key is null)
	map_class<const char*, class_rep::callback, ltstr>::iterator j = key ? crep->m_getters.find(key) : crep->m_getters.end();
	if (j != crep->m_getters.end())
	{
		// the name is a data member
		return check_dead(L, j->second.func(L, j->second.pointer_offset), nullptr, key);
	}

	lua_pushnil(L);
	return 1;
}

// called from the metamethod for __newindex
// obj is the object pointer
int luabind::detail::class_rep::lua_class_settable(lua_State* L)
{
	object_rep* obj = static_cast<object_rep*>(lua_touserdata(L, 1));
	class_rep* crep = obj->crep();

#ifndef LUABIND_NO_ERROR_CHECKING

	if (obj->flags() & object_rep::call_super)
	{
		// this block makes sure the string_class is destructed
		// before lua_error is called
		{
			string_class msg = "derived class '";
			msg += crep->name();
			msg += "'must call super on base";
			lua_pushstring(L, msg.c_str());
		}
		lua_error(L);
	}

#endif

	// we have to ignore the first argument since this may point to
	// a method that is not present in this class (but in a subclass)
	// BUG: This will not work with keys with extra nulls in them
	const char* key = lua_tostring(L, 2);


	map_class<const char*, class_rep::callback, ltstr>::iterator j = key ? crep->m_setters.find(key) : crep->m_setters.end();

	// if the strlen(key) is not the true length,
	// it means that the member-name contains
	// extra nulls. luabind does not support such
	// names as member names. So, use the lua
	// table as fall-back
	if (j == crep->m_setters.end()
		|| std::strlen(key) != lua_strlen(L, 2))
	{
#ifndef LUABIND_NO_ERROR_CHECKING
		map_class<const char*, class_rep::callback, ltstr>::iterator k = crep->m_getters.find(key);

		if (k != crep->m_getters.end())
		{
			{
				string_class msg = "cannot set property '";
				msg += crep->name();
				msg += ".";
				msg += key;
				msg += "', because it's read only";
				lua_pushstring(L, msg.c_str());
			}
			lua_error(L);
		}
#endif

		detail::lua_reference const& tbl = obj->get_lua_table();
		assert(tbl.is_valid());
		tbl.get(L);
		lua_replace(L, 1);
		lua_settable(L, 1);
	}
	else
	{
		// the name is a data member
		check_dead(L, j->second.func(L, j->second.pointer_offset), crep->name(), key);
	}

	return 0;
}

/*
	stack:
	1: class_rep
	2: member name
*/
int luabind::detail::class_rep::static_class_gettable(lua_State* L)
{
	class_rep* crep = static_cast<class_rep*>(lua_touserdata(L, 1));

	// From the next time on find_static_index can answer
	if (!crep->constant_table_valid())
		crep->make_constant_table(L);

	// look in the static function table
	crep->get_default_table(L);
	lua_pushvalue(L, 2);
	lua_gettable(L, -2);
	if (!lua_isnil(L, -1)) return 1;
	else lua_pop(L, 2);

	const char* key = lua_tostring(L, 2);

	if (!key || std::strlen(key) != lua_strlen(L, 2))
	{
		lua_pushnil(L);
		return 1;
	}

	map_class<const char*, int, ltstr>::const_iterator j = crep->m_static_constants.find(key);

	if (j != crep->m_static_constants.end())
	{
		lua_pushnumber(L, j->second);
		return 1;
	}

#ifndef LUABIND_NO_ERROR_CHECKING

	{
		string_class msg = "no static '";
		msg += key;
		msg += "' in class '";
		msg += crep->name();
		msg += "'";

		// log the callstack
		luabind::object debug_space = luabind::get_globals(L)["debug"];
		luabind::object traceback = debug_space["traceback"];
		string_class tracebackstr = luabind::call_function<string_class>(traceback);
		msg += "\n traceback: \n";
		msg += tracebackstr;

		lua_pushstring(L, msg.c_str());
	}
	lua_error(L);

#endif

	lua_pushnil(L);

	return 1;
}

bool luabind::detail::is_class_rep(lua_State* L, int index)
{
	if (lua_getmetatable(L, index) == 0) return false;

	lua_pushstring(L, "__luabind_classrep");
	lua_gettable(L, -2);
	if (lua_toboolean(L, -1))
	{
		lua_pop(L, 2);
		return true;
	}

	lua_pop(L, 2);
	return false;
}

void luabind::detail::finalize(lua_State* L, class_rep* crep)
{
	if (crep->get_class_type() != class_rep::lua_class) return;

//	lua_pushvalue(L, -1); // copy the object ref
	crep->get_table(L);
	lua_pushstring(L, "__finalize");
	lua_gettable(L, -2);
	lua_remove(L, -2);

	if (lua_isnil(L, -1))
	{
		lua_pop(L, 1);
	}
	else
	{
		lua_pushvalue(L, -2);
		// The collector runs inside of anything that takes memory, also where no call into Lua would take the error
		if (lua_pcall(L, 1, 0, 0))
		{
			if (!dead_objects::is_error(L, -1))
				lua_error(L);
			lua_pop(L, 1);
		}
	}

	for (vector_class<class_rep::base_info>::const_iterator 
			i = crep->bases().begin(); i != crep->bases().end(); ++i)
	{
		if (i->base) finalize(L, i->base);
	}
}

void* luabind::detail::class_rep::convert_to(
	LUABIND_TYPE_INFO target_type
	, const object_rep* obj
	, void* target_memory) const
{
	// TODO: since this is a member function, we don't have to use the accesor functions for
	// the types and the extractor

	assert(obj == 0 || obj->crep() == this);

	// Without a holder both holder types are the invalid type, which is never asked for
	if (!has_holder())
	{
		ptrdiff_t offset = 0;
		cast_to(target_type, offset);
		return static_cast<char*>(obj ? obj->ptr() : nullptr) + offset;
	}

	int steps = 0;
	ptrdiff_t offset = 0;
	if (!(LUABIND_TYPE_INFO_EQUAL(holder_type(), target_type))
		&& !(LUABIND_TYPE_INFO_EQUAL(const_holder_type(), target_type)))
	{
		steps = cast_to(target_type, offset);
	}

	// should never be called with a type that can't be cast
	assert((steps >= 0) && "internal error, please report");

	if (LUABIND_TYPE_INFO_EQUAL(target_type, holder_type()))
	{
		if (obj == 0)
		{
			// we are trying to convert nil to a holder type
			m_default_construct_holder(target_memory);
			return target_memory;
		}
		// if the type we are trying to convert to is the holder_type
		// it means that his crep has a holder_type (since it would have
		// been invalid otherwise, and T cannot be invalid). It also means
		// that we need no conversion, since the holder_type is what the
		// object points to.
		return obj->ptr();
	}

	if (LUABIND_TYPE_INFO_EQUAL(target_type, const_holder_type()))
	{
		if (obj == 0)
		{
			// we are trying to convert nil to a const holder type
			m_default_construct_const_holder(target_memory);
			return target_memory;
		}

		if (obj->flags() & object_rep::constant)
		{
			// we are holding a constant
			return obj->ptr();
		}
		else
		{
			// we are holding a non-constant, we need to convert it
			// to a const_holder.
			m_const_converter(obj->ptr(), target_memory);
			return target_memory;
		}
	}

	void* raw_pointer;

	if (has_holder())
	{
		assert(obj);
		// this means that we have a holder type where the
		// raw-pointer needs to be extracted
		raw_pointer = extractor()(obj->ptr());
	}
	else
	{
		if (obj == 0) raw_pointer = 0;
		else raw_pointer = obj->ptr();
	}

	return static_cast<char*>(raw_pointer) + offset;
}

void luabind::detail::class_rep::cache_operators(lua_State* L)
{
	m_operator_cache = 0x1;

	for (int i = 0; i < number_of_operators; ++i)
	{
		get_table(L);
		lua_pushstring(L, get_operator_name(i));
		lua_rawget(L, -2);

		if (lua_isfunction(L, -1)) m_operator_cache |= 1 << (i + 1);

		lua_pop(L, 2);
	}
}

bool luabind::detail::class_rep::has_operator_in_lua(lua_State* L, int id)
{
	if ((m_operator_cache & 0x1) == 0)
		cache_operators(L);

	const int mask = 1 << (id + 1);

	return (m_operator_cache & mask) != 0;
}


// this will merge all overloads of fun into the list of
// overloads in this class
void luabind::detail::class_rep::add_method(luabind::detail::method_rep && fun)
{
	typedef list_class<detail::method_rep> methods_t;

	methods_t::iterator m = std::find_if(
		m_methods.begin()
		, m_methods.end()
		, method_name(fun.name));
	if (m == m_methods.end())
	{
		m_methods.push_back(method_rep());
		m = m_methods.end();
		std::advance(m, -1);
		m->name = fun.name;
	}
	m->crep = this;

	typedef vector_class<detail::overload_rep> overloads_t;

    for (overloads_t::const_iterator j = fun.overloads().begin();
		j != fun.overloads().end(); ++j)
    {
        m->add_overload(std::move(*j));
    }
}

// this function will add all the overloads in method rep to
// this class' lua tables. If there already are overloads with this
// name, thses will simply be appended to the overload list
void luabind::detail::class_rep::register_methods(lua_State* L)
{
	virtuals = kept_virtuals();
	// insert the function in the normal member table
	// and in the default member table
	m_default_table_ref.get(L);
	m_table_ref.get(L);

	// pops the tables
	detail::stack_pop pop_tables(L, 2);

	make_direct_calls();
	const auto push_direct_call = [&](const method_rep& m, bool force_static)
	{
		direct_call* call = nullptr;
		if (m_direct_calls && m.overloads().size() == 1 && (!force_static || m.overloads()[0].has_static()))
			call = new(direct_call_at(m_direct_count++)) direct_call(m.overloads()[0].function(force_static));
		lua_pushlightuserdata(L, call);
	};

	for (list_class<method_rep>::const_iterator m = m_methods.begin();
		m != m_methods.end(); ++m)
	{
		// create the function closure in m_table_ref
		lua_pushstring(L, m->name);
		lua_pushlightuserdata(L, const_cast<void*>((const void*)&(*m)));
		lua_pushboolean(L, 0);
		lua_pushlightuserdata(L, reinterpret_cast<void*>(0x1337));
		push_direct_call(*m, false);
		lua_pushcclosure(L, function_dispatcher, 4);
		lua_settable(L, -3);

		// create the function closure in m_default_table_ref
		lua_pushstring(L, m->name);
		lua_pushlightuserdata(L, const_cast<void*>((const void*)&(*m)));
		lua_pushboolean(L, 1);
		lua_pushlightuserdata(L, reinterpret_cast<void*>(0x1337));
		push_direct_call(*m, true);
		lua_pushcclosure(L, function_dispatcher, 4);
		lua_settable(L, -4);
	}
}

// Looks as do_call_member_selection and function_dispatcher would: is it "default_" that a call of this name ends in?
void luabind::detail::class_rep::find_virtual(lua_State* L, unsigned slot, const char* name, void (*default_)())
{
	// The method behind a closure of register_methods, null for any other function. Takes the function off the stack
	const auto method_of = [L](bool& force_static) -> const method_rep*
	{
		const method_rep* found = nullptr;
		if (lua_iscfunction(L, -1) && lua_getupvalue(L, -1, 3))
		{
			const bool ours = lua_touserdata(L, -1) == reinterpret_cast<void*>(0x1337);
			lua_pop(L, 1);
			if (ours)
			{
				lua_getupvalue(L, -1, 1);
				lua_getupvalue(L, -2, 2);
				found = static_cast<const method_rep*>(lua_touserdata(L, -2));
				force_static = !!lua_toboolean(L, -1);
				lua_pop(L, 2);
			}
		}
		lua_pop(L, 1);
		return found;
	};
	const auto look = [&](const lua_reference& table, bool& force_static)
	{
		table.get(L);
		lua_pushstring(L, name);
		lua_rawget(L, -2);
		lua_remove(L, -2);
		return method_of(force_static);
	};

	bool force_static = false, kept = false;
	if (look(m_table_ref, force_static)) // else a script has replaced it
		if (const method_rep* method = look(m_default_table_ref, force_static))
		{
			// Of several overloads the one with this number of arguments is taken
			const overload_rep* ours = nullptr;
			for (const overload_rep& o : method->overloads())
				if (o.default_function == default_)
					ours = &o;
			kept = ours && force_static;
			for (const overload_rep& o : method->overloads())
				if (ours && &o != ours && o.m_arity == ours->m_arity)
					kept = false;
		}
	virtuals.looked |= 1u << slot;
	virtuals.kept = (virtuals.kept & ~(1u << slot)) | unsigned(kept) << slot;
}

const class_rep::property_map& luabind::detail::class_rep::properties() const
{
	return m_getters;
}

