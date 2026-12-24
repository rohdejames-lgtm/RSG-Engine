#pragma once

// One userdata for an engine object for its whole life, instead of a new one whenever the object goes to a script.
// A class takes part by having a member "luabind::userdata_slot luabind_userdata" and calling release in its destructor.
//
// Scripts can tell the difference: two results for the same object are then the same key of a table, are equal
// (without the slot == between them is an error), and a field set on one is seen on the other. So it is a switch.

struct lua_State;

namespace luabind
{
	class userdata_slot
	{
	public:
		static int enabled; // console variable lua_object_cache

		userdata_slot() : m_serial(0), m_ref(0) {}
		// A copy is another object
		userdata_slot(const userdata_slot&) : m_serial(0), m_ref(0) {}
		userdata_slot& operator=(const userdata_slot&) { return *this; }

		bool empty() const { return !m_serial; }
		// The engine object is gone, only the pointers of scripts are left (dead_object.hpp). After release
		void set_dead() { m_serial = dead_serial; }
		bool dead() const { return m_serial == dead_serial; }
		// serial is that of the class_rep, unique among all Lua states there ever were
		bool push(lua_State* L, unsigned serial) const;
		// Keeps the userdata on top of the stack
		void store(lua_State* L, unsigned serial);
		// The object ends. L: the game's state, any thread of it
		template <class T>
		void release(lua_State* L);

	private:
		static constexpr unsigned dead_serial = ~0u; // no class_rep has it
		unsigned m_serial;
		int m_ref;
	};
}
