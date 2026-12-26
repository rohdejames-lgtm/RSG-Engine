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

#include <cstddef>
#include <new>
#include <utility>
#include <list>
#include <functional>

#include <luabind/config.hpp>
#include <luabind/detail/primitives.hpp>
#include <luabind/detail/construct_rep.hpp>
#include <luabind/detail/operator_id.hpp>
#include <luabind/detail/ref.hpp>

namespace luabind
{

	template<typename... Ts>
	struct bases {};
    using no_bases = bases<>;
}

namespace luabind { namespace detail
{
	class object_rep;
	struct method_rep;
	LUABIND_API string_class stack_content_by_name(lua_State* L, int start_index);
	int construct_lua_class_callback(lua_State* L);

	struct class_registration;
	
	// this is class-specific information, poor man's vtable
	// this is allocated statically (removed by the compiler)
	// a pointer to this structure is stored in the lua tables'
	// metatable with the name __classrep
	// it is used when matching parameters to function calls
	// to determine possible implicit casts
	// it is also used when finding the best match for overloaded
	// methods

	// Null, or called after every C++ function that a script has called, with the arguments and the results still on the
	// stack. key: what lua_touserdata gives for the first upvalue of the closure. results may be dead_call
	// lua_near_tables: tables of objects and classes are found by their address instead of through Lua's registry, names of
	// virtual functions are looked up once, and fields of objects of script classes are written without a C function.
	// Same results. May be changed at any time
	extern LUABIND_API int near_tables;

	extern LUABIND_API void (*after_call)(lua_State* L, const void* key, int results);

	class LUABIND_API class_rep
	{
	friend struct class_registration;
	friend int super_callback(lua_State*);
//TODO: avoid the lua-prefix
	friend int lua_class_gettable(lua_State*);
	friend int lua_class_settable(lua_State*);
	friend int static_class_gettable(lua_State*);

		// What an index with a name on an instance reads (find_instance_index), together in 64 bytes

		// this should always be used when accessing
		// members in instances of a class.
		// this table contains c closures for all
		// member functions in this class, they
		// may point to both static and virtual functions
#pragma warning(push)
#pragma warning(disable:4251)
		detail::lua_reference m_table_ref;
		detail::lua_reference m_getter_table_ref;
#pragma warning(pop)
		const void* m_near_table = nullptr; // lua_topointer of the two tables. Both live as long as the class
		const void* m_near_getters = nullptr;
		size_t m_getter_count = 0;

	public:
		struct callback;

		// datamembers, some members may be readonly, and
		// only have a getter function
#pragma warning(push)
#pragma warning(disable:4251)
		map_class<const char*, callback, ltstr> m_getters;
#pragma warning(pop)
		std::pair<void*, void*> allocate(lua_State* L) const;

		enum class_type: unsigned
		{
			cpp_class = 0,
			lua_class = 1
		};

#ifndef NDEBUG
		string_class class_info_string(lua_State*) const;
#endif

		// destructor is a lua callback function that is hooked as garbage collector event on every instance
		// of this class (including those that is not owned by lua). It gets an object_rep as argument
		// on the lua stack. It should delete the object pointed to by object_rep::ptr if object_pre::flags
		// is object_rep::owner (which means that lua owns the object)

		// EXPECTS THE TOP VALUE ON THE LUA STACK TO
		// BE THE USER DATA WHERE THIS CLASS IS BEING
		// INSTANTIATED!
		class_rep(LUABIND_TYPE_INFO type
			, const char* name
			, lua_State* L
			, void(*destructor)(void*)
			, void(*const_holder_destructor)(void*)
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
			, int holder_alignment);

		// used when creating a lua class
		// EXPECTS THE TOP VALUE ON THE LUA STACK TO
		// BE THE USER DATA WHERE THIS CLASS IS BEING
		// INSTANTIATED!
		class_rep(lua_State* L, const char* name);

		~class_rep() { free_direct_calls(); }

		// __gc of the userdata a class_rep lies in
		static int garbage_collector(lua_State* L);

		// The functions of the properties by name, as a table on the stack. They get the object
		void push_getters(lua_State* L)
		{
			if (!getter_table_valid())
				make_getter_table(L);
			m_getter_table_ref.get(L);
		}

		// called from the metamethod for __index
		// the object pointer is passed on the lua stack
		int gettable(lua_State* L);

		// called from the metamethod for __newindex
		// the object pointer is passed on the lua stack
		bool settable(lua_State* L);

		// this is called as __index metamethod on every instance of this class
		static int gettable_dispatcher(lua_State* L);

		// this is called as __newindex metamethod on every instance of this class
		static int settable_dispatcher(lua_State* L);
		static int operator_dispatcher(lua_State* L);

		// this is called as metamethod __call on the class_rep.
		static int constructor_dispatcher(lua_State* L);

		static int function_dispatcher(lua_State* L);

		struct base_info
		{
			ptrdiff_t pointer_offset; // the offset added to the pointer to obtain a basepointer (due to multiple-inheritance)
			class_rep* base;
		};

		void add_base_class(const base_info& binfo);

		const vector_class<base_info>& bases() const throw() { return m_bases; }

		void set_type(LUABIND_TYPE_INFO t) { m_type = t; forget_casts(); }
		void forget_casts() const { for (cast_answer& c : m_casts) c = cast_answer(); }
		LUABIND_TYPE_INFO type() const throw() { return m_type; }
		LUABIND_TYPE_INFO holder_type() const throw() { return m_holder_type; }
		LUABIND_TYPE_INFO const_holder_type() const throw() { return m_const_holder_type; }
		bool has_holder() const throw() { return m_construct_holder != 0; }

		const char* name() const throw() { return m_name; }

		// the lua reference to this class_rep
		// TODO: remove
//		int self_ref() const throw() { return m_self_ref; }
		// the lua reference to the metatable for this class' instances
		int metatable_ref() const throw() { return m_instance_metatable; }

		const unsigned serial = next_serial();

		// ai_counters: how many userdata of this class were made, by the way they came about.
		// Only counted while counting is true
		enum made_kind { made_for_pointer, made_for_value, made_by_script, made_kinds };
		static bool counting;
		unsigned made[made_kinds] = {};
		void count_made(made_kind kind) { if (counting) ++made[kind]; }

#pragma warning(push)
#pragma warning(disable:4251)
		kept_virtuals virtuals;
#pragma warning(pop)
		void find_virtual(lua_State* L, unsigned slot, const char* name, void (*default_)());

		void get_table(lua_State* L) const { m_table_ref.get(L); }
		// do_call_member_selection for the object on top of the stack: puts the function below it. False if it has to be
		// done the long way; then nothing has changed
		static bool select_near(lua_State* L, const char* name);

		void get_default_table(lua_State* L) const { m_default_table_ref.get(L); }

		void(*destructor() const)(void*) { return m_destructor; }
		void(*const_holder_destructor() const)(void*) { return m_const_holder_destructor; }
		typedef const void*(*t_const_extractor)(void*);
		t_const_extractor const_extractor() const { return m_const_extractor; }
		typedef void*(*t_extractor)(void*);
		t_extractor extractor() const { return m_extractor; }

		void(*const_converter() const)(void*,void*) { return m_const_converter; }

		class_type get_class_type() const { return m_class_type; }

		void add_static_constant(const char* name, int val);
		void add_method(detail::method_rep&& m);
		void register_methods(lua_State* L);

		// takes a pointer to the instance object
		// and if it has a wrapper, the wrapper
		// will convert its weak_ptr into a strong ptr.
		void adopt(bool const_obj, void* obj);

		static int super_callback(lua_State* L);

		static int lua_settable_dispatcher(lua_State* L);
		static int construct_lua_class_callback(lua_State* L);

		// called from the metamethod for __index
		// obj is the object pointer
		static int lua_class_gettable(lua_State* L);

		// called from the metamethod for __newindex
		// obj is the object pointer
		static int lua_class_settable(lua_State* L);

		// called from the metamethod for __index
		// obj is the object pointer
		static int static_class_gettable(lua_State* L);

		void* convert_to(LUABIND_TYPE_INFO target_type, const object_rep* obj, void*) const;

		// implicit_cast from this class, with the last answers remembered
		int cast_to(LUABIND_TYPE_INFO target_type, ptrdiff_t& pointer_offset) const;

		// Tell LuaJIT where the __index functions of instances and classes look (luaJIT_setindex)
		static int find_instance_index(const void* ud, const char* key, size_t len, luaJIT_IndexPlan* plan);
		static int find_static_index(const void* ud, const char* key, size_t len, luaJIT_IndexPlan* plan);
		static int find_own_table(const void* ud, const char* key, size_t len, luaJIT_IndexPlan* plan); // luaJIT_setnewindex

		bool has_operator_in_lua(lua_State*, int id);

		// this is used to describe setters and getters
		struct callback
		{
		public:

            callback(): func(),
#ifndef LUABIND_NO_ERROR_CHECKING
                  match(nullptr),
                  sig(nullptr),
#endif
                  pointer_offset(0)
            {
            }

            callback(const callback&) = default;

            callback(callback&& that):
                  func(std::move(that.func)),
#ifndef LUABIND_NO_ERROR_CHECKING
                  match(that.match),
                  sig(that.sig),
#endif
                  pointer_offset(that.pointer_offset)
            {
#ifndef LUABIND_NO_ERROR_CHECKING
                that.match = nullptr;
                that.sig = nullptr;
#endif
                that.pointer_offset = 0;
            }

            callback& operator= (const callback&) = delete;

            callback& operator= (callback&& that)
            {
                func = std::move(that.func);
#ifndef LUABIND_NO_ERROR_CHECKING
                match = that.match;
                that.match = nullptr;
                sig = that.sig;
                that.sig = nullptr;
#endif
                pointer_offset = that.pointer_offset;
                that.pointer_offset = 0;

                return *this;
            }

            std::function<int(lua_State*, ptrdiff_t)> func;

#ifndef LUABIND_NO_ERROR_CHECKING
			int (*match)(lua_State*, int);

			typedef void(*get_sig_ptr)(lua_State*, string_class&);
			get_sig_ptr sig;
#endif
			ptrdiff_t pointer_offset;
		};

		const map_class<const char*, callback, ltstr>& properties() const;
		typedef map_class<const char*, callback, ltstr> property_map;

		int holder_alignment() const
		{
			return m_holder_alignment;
		}

		int holder_size() const
		{
			return m_holder_size;
		}

		void set_holder_alignment(int n)
		{
			m_holder_alignment = n;
		}

		void set_holder_size(int n)
		{
			m_holder_size = n;
		}
	
		void derived_from(const class_rep* base)
		{
			m_holder_alignment = base->m_holder_alignment;
			m_holder_size = base->m_holder_size;
			m_holder_type = base->m_holder_type;
			m_const_holder_type = base->m_const_holder_type;
			m_extractor = base->m_extractor;
			m_const_extractor = base->m_const_extractor;
			m_const_converter = base->m_const_converter;
			m_construct_holder = base->m_construct_holder;
			m_construct_const_holder = base->m_construct_const_holder;
			m_default_construct_holder = base->m_default_construct_holder;
			m_default_construct_const_holder = base->m_default_construct_const_holder;
		}

		struct operator_callback: public overload_rep_base
		{
			inline void set_fun(int (*f)(lua_State*)) { func = f; }
			inline int call(lua_State* L) { return func(L); }
			inline void set_arity(int arity) { m_arity = arity; }

		private:
			int(*func)(lua_State*);
		};
		
		typedef map_class<const char*, int, ltstr> STATIC_CONSTANTS;

#pragma warning(push)
#pragma warning(disable:4251)
		// ***** the maps below contains all members in this class *****
		// FX: Moved to public for make debug printing functional (IXR 18.08.2025)

		// list of methods. pointers into this list is put
		// in the m_table_ref and m_default_table_ref
		// for access. The struct contains the function-
		// signatures for every overload
		list_class<method_rep> m_methods;


		map_class<const char*, callback, ltstr> m_setters;

		vector_class<operator_callback> m_operators[number_of_operators]; // the operators in lua
#pragma warning(pop)

	private:

		static unsigned next_serial();

		void cache_operators(lua_State*);

		// m_getters and m_static_constants as Lua tables, found by the address of the name instead of by comparing
		// strings. Made at the first use that needs them, and again if members were added after that
		static int property_getter(lua_State* L);
		void make_getter_table(lua_State* L);
		void make_constant_table(lua_State* L);
		bool getter_table_valid() const { return m_getter_table_ref.is_valid() && m_getter_count == m_getters.size(); }
		bool constant_table_valid() const { return m_constant_table_ref.is_valid() && m_constant_count == m_static_constants.size(); }

		void make_direct_calls();
		void free_direct_calls();
		detail::lua_reference m_constant_table_ref;
		size_t m_constant_count = 0;
		size_t m_setter_count = 0; // when the table of getters was made; -1 if a setter has no getter
		const void* m_near_default_table = nullptr;
		const void* m_near_constants = nullptr;

		// The names of virtual functions as LuaJIT knows them, by the address of the literal
		struct known_name { const char* name; const void* fixed; };
		known_name m_known_names[8] = {};
		const void* fixed_name(lua_State* L, const char* name);

		// Copies of the functions of methods with a single overload, each in a cache line of its own. The closure in
		// the method table points to its copy, so a call does not walk method, overload list and overload in memory
		using direct_call = std::function<int(lua_State*)>;
		static constexpr size_t direct_call_size = (sizeof(direct_call) + 63) / 64 * 64;
		direct_call* direct_call_at(size_t i) const { return reinterpret_cast<direct_call*>(m_direct_calls + i * direct_call_size); }
		void* m_direct_memory = nullptr;
		char* m_direct_calls = nullptr;
		size_t m_direct_count = 0;

		// Answers of implicit_cast. A state is used by one thread at a time, and a class_rep belongs to one state
		struct cast_answer
		{
			LUABIND_TYPE_INFO target;
			ptrdiff_t offset;
			int steps;
		};
		mutable cast_answer m_casts[4] = {};

		// this is a pointer to the type_info structure for
		// this type
		// warning: this may be a problem when using dll:s, since
		// typeid() may actually return different pointers for the same
		// type.
		LUABIND_TYPE_INFO m_type;
		LUABIND_TYPE_INFO m_holder_type;
		LUABIND_TYPE_INFO m_const_holder_type;

		// this function pointer is used if the type is held by
		// a smart pointer. This function takes the type we are holding
		// (the held_type, the smart pointer) and extracts the actual
		// pointer.
		void*(*m_extractor)(void*);
		const void*(*m_const_extractor)(void*);

		void(*m_const_converter)(void*, void*);

		// this function is used to construct the held_type
		// (the smart pointer). The arguments are the memory
		// in which it should be constructed (with placement new)
		// and the raw pointer that should be wrapped in the
		// smart pointer
		typedef void(*construct_held_type_t)(void*,void*);
		construct_held_type_t m_construct_holder;
		construct_held_type_t m_construct_const_holder;
	
		typedef void(*default_construct_held_type_t)(void*);
		default_construct_held_type_t m_default_construct_holder;
		default_construct_held_type_t m_default_construct_const_holder;

		typedef void(*adopt_t)(void*);
		adopt_t m_adopt_fun;

		// this is the size of the userdata chunk
		// for each object_rep of this class. We
		// need this since held_types are constructed
		// in the same memory (to avoid fragmentation)
		int m_holder_size;
		int m_holder_alignment;

		// a list of info for every class this class derives from
		// the information stored here is sufficient to do
		// type casts to the base classes
#pragma warning(push)
#pragma warning(disable:4251)
		vector_class<base_info> m_bases;
#pragma warning(pop)

		// the class' name (as given when registered to lua with class_)
		const char* m_name;

		// contains signatures and construction functions
		// for all constructors
		construct_rep m_constructor;

		// a reference to this structure itself. Since this struct
		// is kept inside lua (to let lua collect it when lua_close()
		// is called) we need to lock it to prevent collection.
		// the actual reference is not currently used.
#pragma warning(push)
#pragma warning(disable:4251)
		detail::lua_reference m_self_ref;
#pragma warning(pop)

		// this table contains default implementations of the
		// virtual functions in m_table_ref.
#pragma warning(push)
#pragma warning(disable:4251)
		detail::lua_reference m_default_table_ref;
#pragma warning(pop)

		// the type of this class.. determines if it's written in c++ or lua
#pragma warning(push)
#pragma warning(disable:4251)
		class_type m_class_type;
#pragma warning(pop)

		// this is a lua reference that points to the lua table
		// that is to be used as meta table for all instances
		// of this class.
		int m_instance_metatable;

		void(*m_destructor)(void*);
		void(*m_const_holder_destructor)(void*);

#pragma warning(push)
#pragma warning(disable:4251)
		STATIC_CONSTANTS m_static_constants;
#pragma warning(pop)

		// the first time an operator is invoked
		// we check the associated lua table
		// and cache the result
		int m_operator_cache;

		public:
			inline const STATIC_CONSTANTS &static_constants() const {return m_static_constants;}
			inline const construct_rep &constructors() const {return m_constructor;}
	};

	bool is_class_rep(lua_State* L, int index);

}}
