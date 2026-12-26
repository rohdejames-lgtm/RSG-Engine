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

#include <new>
#include <type_traits>
#include <luabind/config.hpp>
#include <luabind/detail/ref.hpp>

namespace luabind { namespace detail
{
	//class class_rep;

	void finalize(lua_State* L, class_rep* crep);

	// this class is allocated inside lua for each pointer.
	// it contains the actual c++ object-pointer.
	// it also tells if it is const or not.
	class LUABIND_API object_rep
	{
	public:
		// plain: the userdata has no finalizer (luaJIT_newuserdata_plain), ~object_rep never runs.
		// It refers to an object of the engine, or holds a plain value right behind the object_rep.
		// has_anchors: see keep_reference
		enum: unsigned { constant = 1, owner = 2, lua_class = 4, call_super = 8, plain = 16, has_anchors = 32 };

		// dest is a function that is called to delete the c++ object this struct holds
		object_rep(void* obj, class_rep* crep, int flags, void(*dest)(void*));
		object_rep(class_rep* crep, int flags, detail::lua_reference const& table_ref);
		~object_rep();

		void* ptr() const { return m_object; }

		void* ptr(ptrdiff_t pointer_offset) const
		{
			return reinterpret_cast<char*>(m_object) + pointer_offset;
		}

		const class_rep* crep() const { return m_classrep; }
		class_rep* crep() { return m_classrep; }
		int flags() const { return m_flags; }
		void set_flags(int flags) { m_flags = flags; }

		detail::lua_reference& get_lua_table() { return m_lua_table_ref; }
		detail::lua_reference const& get_lua_table() const { return m_lua_table_ref; }
		// The own table itself: lua_topointer of what get_lua_table refers to, null if there is none
		const void* near_table() const { return reinterpret_cast<const void*>(static_cast<size_t>(m_near_table)); }
		// After get_lua_table was set for the first time
		void find_near_table(lua_State* L);

		void remove_ownership();
		void set_destructor(void(*ptr)(void*));

		void set_object(void* p) { m_object = p; }

		// self: where this object lies on the stack
		void add_dependency(lua_State* L, int self, int index);

		// Must follow whenever a lua_reference of this object is set for the first time. A plain object
		// cannot give it back itself, so a small userdata with a finalizer does, which dies with the object
		void keep_reference(lua_State* L, int self, detail::lua_reference const& ref)
		{
			if (m_flags & plain)
				anchor_reference(L, self, ref);
		}

		static int garbage_collector(lua_State* L);

		// Where compiled Lua code finds object, class and own table in the userdata
		static void describe_to(luaJIT_Host& host)
		{
			host.object_ofs = int(offsetof(object_rep, m_object));
			host.class_ofs = int(offsetof(object_rep, m_classrep));
			host.table_ofs = int(offsetof(object_rep, m_lua_table_ref) + detail::lua_reference::ref_offset());
			host.no_table = LUA_NOREF;
			host.object_slots = 1 << 0 | 1 << 1; // class_registry: the slots with find_instance_index
		}

	private:

		void anchor_reference(lua_State* L, int self, detail::lua_reference const& ref);

		void* m_object; // pointer to the c++ object or holder / if lua class, this is a pointer the the instance of the
									// c++ base or 0.
		class_rep* m_classrep; // the class information about this object's type
		int m_flags;
		unsigned m_near_table = 0; // in what would be a gap; Lua's memory lies below 4 GB (else it stays 0)
#pragma warning(push)
#pragma warning(disable:4251)
		detail::lua_reference m_lua_table_ref; // reference to lua table if this is a lua class
#pragma warning(pop)
		void(*m_destructor)(void*); // this could be in class_rep? it can't: see intrusive_ptr
		int m_dependency_cnt; // counts dependencies
#pragma warning(push)
#pragma warning(disable:4251)
		detail::lua_reference m_dependency_ref; // reference to lua table holding dependency references
#pragma warning(pop)

		// ======== the new way, separate object_rep from the holder
//		instance_holder* m_instance;
	};

	// Userdata for a pointer that Lua does not own
	inline void* new_pointer_rep(lua_State* L, void* object, class_rep* crep, int flags)
	{
		void* obj = luaJIT_newuserdata_plain(L, sizeof(object_rep));
		new(obj) object_rep(object, crep, flags | object_rep::plain, nullptr);
		return obj;
	}

	// Values that are nothing but their bytes, such as Fvector: they lie in the userdata itself and need no destructor.
	// Lua gives memory aligned to 8
	template<class T>
	struct is_plain_value
	{
		static constexpr bool value = std::is_trivially_destructible_v<T> && std::is_trivially_copyable_v<T>
			&& !std::is_polymorphic_v<T> && alignof(T) <= 8 && sizeof(T) <= 128;
	};

	static_assert(sizeof(object_rep) % 8 == 0, "a plain value lies right behind the object_rep");

	// Leaves the userdata on the stack and returns the memory of the value. Finish with finish_plain_value
	template<class T>
	void* new_plain_value(lua_State* L)
	{
		static_assert(is_plain_value<T>::value);
		return static_cast<char*>(luaJIT_newuserdata_plain(L, sizeof(object_rep) + sizeof(T))) + sizeof(object_rep);
	}

	inline void finish_plain_value(void* value, class_rep* crep)
	{
		new(static_cast<char*>(value) - sizeof(object_rep)) object_rep(value, crep, object_rep::owner | object_rep::plain, nullptr);
	}

	template<class T>
	struct delete_s
	{
		static void apply(void* ptr)
		{
			T*				temp = static_cast<T*>(ptr);
			luabind_delete	(temp);
		}
	};

	template<class T>
	struct destruct_only_s
	{
		static void apply(void* ptr)
		{
			static_cast<T*>(ptr)->~T();
		}
	};


	inline object_rep* is_class_object(lua_State* L, int index)
	{
		object_rep* obj = static_cast<detail::object_rep*>(lua_touserdata(L, index));
		if (!obj) return nullptr;
		const int marked = luaJIT_udatamark(L, index); // the lookup below without making the name first
		if (marked >= 0) return marked ? obj : nullptr;
		if (!lua_getmetatable(L, index)) return 0;

		lua_pushstring(L, "__luabind_class");
		lua_gettable(L, -2);
		bool confirmation = lua_toboolean(L, -1) != 0;
		lua_pop(L, 2);
		if (!confirmation) return nullptr;
		return obj;
	}
}}
