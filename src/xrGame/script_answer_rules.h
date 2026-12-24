#pragma once
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "script_own_ref.h"

// Rules under which a script evaluator's answer is known without calling it: plain fields of script tables and facts of
// the engine, compared. docs/script-help.md, "Answers without a call". No engine headers: tests/answer_rules builds this too.
//
// A rule only reads. Whatever a rule cannot decide as Lua would (a field of something that is no table, a table whose
// metatable would be asked, two objects that may have an __eq) ends in "ask": the script is called.

namespace answer_rules
{
	enum answer : uint8_t { no, yes, ask };

	struct value
	{
		// object: something of the engine or a function
		enum kind : uint8_t { nil, boolean, number, string, table, object, text, unknown };

		kind type = nil;
		bool flag = false;
		double num = 0;
		bool may_equal = false; // table and object: has a metatable, which may call it equal to another one
		const void* address = nullptr; // string, table, object: of the Lua object. Strings are unique, equal ones are one object
		const char* chars = nullptr; // string and text (one the engine has, no Lua object)

		static value of(bool v) { value r; r.type = boolean; r.flag = v; return r; }
		static value of(double v) { value r; r.type = number; r.num = v; return r; }
		static value of_text(const char* v) { value r; r.type = v ? text : nil; r.chars = v; return r; }
		static value none() { return value(); }
		static value not_known() { value r; r.type = unknown; return r; }

		bool truthy() const { return type != nil && (type != boolean || flag); }
	};

	// What the engine says about the NPC whose evaluator it is. The names a rule uses, with @ in front
#define ANSWER_RULES_FACTS(X) \
	X(alive) X(enemy) X(enemy_alive) X(enemy_seen) X(enemy_wounded) X(enemy_distance_sqr) X(danger) X(critically_wounded) \
	X(smart_cover) X(turning) X(companion) X(community) X(item) X(item_class) X(item_state) X(item_strapping) \
	X(weapon) X(weapon_class) X(weapon_strapping) X(strapped) X(unstrapped) X(action) X(time)

	enum fact : uint8_t
	{
#define X(name) fact_##name,
		ANSWER_RULES_FACTS(X)
#undef X
		fact_count
	};

	inline const char* const* fact_names()
	{
		static const char* const names[] = {
#define X(name) #name,
			ANSWER_RULES_FACTS(X)
#undef X
		};
		return names;
	}

	enum operation : uint8_t { holds, holds_not, equal, differs, at_least, less, is_empty, touches_not };

	struct step
	{
		bool by_fact; // the key is a fact, else constants[index]
		uint16_t index;
	};

	struct operand
	{
		enum source : uint8_t { literal, engine, context, storage, globals };

		source from = literal;
		fact asked = fact_count;
		value constant;
		uint16_t first = 0, count = 0; // steps
		bool again = false; // the same as the left side of the condition before
	};

	struct condition
	{
		operation what;
		operand a, b;
	};

	struct rule
	{
		answer result;
		uint16_t first, count;
	};

	// One kind of evaluator, for all NPCs
	struct program
	{
		std::string name;
		std::vector<rule> rules;
		std::vector<condition> conditions;
		std::vector<step> steps;
		answer otherwise = ask;
		int constants = -1; // own reference: { globals, db's table, "storage", "id", class table, "evaluate", the function, keys and strings ... }
		// since the last report
		uint32_t answered = 0, asked = 0, wrong = 0;
	};

	enum constant_slot { slot_globals = 1, slot_db, slot_storage, slot_id, slot_class, slot_evaluate, slot_function, slot_contexts, slot_count = slot_contexts };

	// The tables k of all evaluators, by number. Weak: a table lives as long as the scripts hold it (the evaluator does), so
	// this keeps no NPC's tables alive. Numbers are given here, luaL_ref does not work on a table that loses entries
	class context_table
	{
	public:
		// The table on top of the stack stays there
		uint32_t add(lua_State* L)
		{
			push(L);
			uint32_t number;
			if (free.empty())
				number = ++last;
			else
			{
				number = free.back();
				free.pop_back();
			}
			lua_pushvalue(L, -2);
			lua_rawseti(L, -2, int(number));
			lua_pop(L, 1);
			return number;
		}

		void remove(lua_State* L, uint32_t number)
		{
			push(L);
			lua_pushnil(L);
			lua_rawseti(L, -2, int(number));
			lua_pop(L, 1);
			free.push_back(number);
		}

		void push(lua_State* L)
		{
			if (reference < 0)
			{
				lua_newtable(L);
				lua_newtable(L);
				lua_pushliteral(L, "v");
				lua_setfield(L, -2, "__mode");
				lua_setmetatable(L, -2);
				reference = script_own_ref::add(L);
			}
			script_own_ref::push(L, reference);
		}

		// The Lua state goes
		void forget()
		{
			reference = -1;
			last = 0;
			free.clear();
		}

	private:
		int reference = -1;
		uint32_t last = 0;
		std::vector<uint32_t> free;
	};

	// A new table with the first constants of a program, on top of the stack. All indices absolute
	inline void push_constants(lua_State* L, int globals, int db, int class_table, int function, context_table& contexts)
	{
		lua_newtable(L);
		const int t = lua_gettop(L);
		lua_pushvalue(L, globals); lua_rawseti(L, t, slot_globals);
		lua_pushvalue(L, db); lua_rawseti(L, t, slot_db);
		lua_pushliteral(L, "storage"); lua_rawseti(L, t, slot_storage);
		lua_pushliteral(L, "id"); lua_rawseti(L, t, slot_id);
		lua_pushvalue(L, class_table); lua_rawseti(L, t, slot_class);
		lua_pushliteral(L, "evaluate"); lua_rawseti(L, t, slot_evaluate);
		lua_pushvalue(L, function); lua_rawseti(L, t, slot_function);
		contexts.push(L); lua_rawseti(L, t, slot_contexts);
	}

	// ---- text to program ----

	class compiler
	{
	public:
		compiler(lua_State* L, program& p) : L(L), p(p) {}

		// The table of rules at "rules", { { answer, condition ... } ..., otherwise = answer }; the table of constants, with its
		// first slots filled, on top of the stack
		bool run(int rules, std::string& error)
		{
			constants = lua_gettop(L);
			next_constant = slot_count + 1;
			lua_getfield(L, rules, "otherwise");
			const bool good = read_answer(-1, p.otherwise);
			lua_pop(L, 1);
			if (!good)
				return fail(error, "otherwise");
			const int count = int(lua_objlen(L, rules));
			for (int i = 1; i <= count; ++i)
			{
				lua_rawgeti(L, rules, i);
				const int row = lua_gettop(L);
				rule r;
				r.first = uint16_t(p.conditions.size());
				bool fine = lua_istable(L, row);
				if (fine)
				{
					lua_rawgeti(L, row, 1);
					fine = read_answer(-1, r.result);
					lua_pop(L, 1);
				}
				const int parts = fine ? int(lua_objlen(L, row)) : 0;
				for (int n = 2; fine && n <= parts; ++n)
				{
					lua_rawgeti(L, row, n);
					fine = lua_type(L, -1) == LUA_TSTRING && read_condition(lua_tostring(L, -1));
					if (!fine && lua_type(L, -1) == LUA_TSTRING)
						error = lua_tostring(L, -1);
					lua_pop(L, 1);
				}
				lua_settop(L, row - 1);
				if (!fine)
					return fail(error, error.empty() ? "a rule" : "");
				r.count = uint16_t(p.conditions.size() - r.first);
				p.rules.push_back(r);
			}
			return true;
		}

	private:
		static bool fail(std::string& error, const char* what)
		{
			error += what;
			return false;
		}

		bool read_answer(int index, answer& to)
		{
			if (lua_isnil(L, index))
				to = ask;
			else if (lua_isboolean(L, index))
				to = lua_toboolean(L, index) ? yes : no;
			else if (lua_type(L, index) == LUA_TSTRING && !strcmp(lua_tostring(L, index), "ask"))
				to = ask;
			else
				return false;
			return true;
		}

		uint16_t add_string(const char* s, size_t length)
		{
			lua_pushlstring(L, s, length);
			lua_rawseti(L, constants, next_constant);
			return uint16_t(next_constant++);
		}

		static bool find_fact(const char* s, size_t length, fact& to)
		{
			for (int i = 0; i < fact_count; ++i)
				if (strlen(fact_names()[i]) == length && !strncmp(fact_names()[i], s, length))
				{
					to = fact(i);
					return true;
				}
			return false;
		}

		bool read_operand(const std::string& s, operand& to)
		{
			if (s.empty())
				return false;
			if (s == "nil") { to.constant = value::none(); return true; }
			if (s == "true" || s == "false") { to.constant = value::of(s == "true"); return true; }
			if (s[0] == '\'')
			{
				if (s.size() < 2 || s.back() != '\'')
					return false;
				const int index = add_string(s.data() + 1, s.size() - 2);
				lua_rawgeti(L, constants, index); // the constants keep it alive
				to.constant.type = value::string;
				to.constant.address = lua_topointer(L, -1);
				to.constant.chars = lua_tostring(L, -1);
				lua_pop(L, 1);
				return true;
			}
			if ((s[0] >= '0' && s[0] <= '9') || s[0] == '-')
			{
				char* end = nullptr;
				to.constant = value::of(strtod(s.c_str(), &end));
				return !*end;
			}
			if (s[0] == '@')
			{
				to.from = operand::engine;
				return find_fact(s.data() + 1, s.size() - 1, to.asked);
			}
			switch (s[0])
			{
			case 'k': to.from = operand::context; break;
			case 'S': to.from = operand::storage; break;
			case 'g': to.from = operand::globals; break;
			default: return false;
			}
			to.first = uint16_t(p.steps.size());
			size_t at = 1;
			while (at < s.size())
			{
				step next;
				if (s[at] == '.')
				{
					const size_t end = s.find_first_of(".[", ++at);
					const size_t length = (end == std::string::npos ? s.size() : end) - at;
					if (!length)
						return false;
					next.by_fact = false;
					next.index = add_string(s.data() + at, length);
					at += length;
				}
				else if (s[at] == '[' && at + 1 < s.size() && s[at + 1] == '@')
				{
					const size_t end = s.find(']', at);
					fact f;
					if (end == std::string::npos || !find_fact(s.data() + at + 2, end - at - 2, f))
						return false;
					next.by_fact = true;
					next.index = f;
					at = end + 1;
				}
				else
					return false;
				p.steps.push_back(next);
			}
			to.count = uint16_t(p.steps.size() - to.first);
			return to.count || to.from == operand::storage;
		}

		bool read_condition(const char* text)
		{
			std::vector<std::string> words;
			for (const char* c = text; *c;)
			{
				while (*c == ' ')
					++c;
				const char* start = c;
				while (*c && *c != ' ')
					++c;
				if (c != start)
					words.emplace_back(start, c);
			}
			condition r;
			if (words.size() == 1)
			{
				r.what = holds;
				if (!read_operand(words[0], r.a))
					return false;
			}
			else if (words.size() == 2)
			{
				if (words[0] == "not") r.what = holds_not;
				else if (words[0] == "empty") r.what = is_empty;
				else if (words[0] == "touches_not") r.what = touches_not;
				else return false;
				if (!read_operand(words[1], r.a))
					return false;
			}
			else if (words.size() == 3)
			{
				if (words[1] == "==") r.what = equal;
				else if (words[1] == "~=") r.what = differs;
				else if (words[1] == ">=") r.what = at_least;
				else if (words[1] == "<") r.what = less;
				else return false;
				if (!read_operand(words[0], r.a) || !read_operand(words[2], r.b))
					return false;
			}
			else
				return false;
			const std::string& left = words.size() == 2 ? words[1] : words[0];
			r.a.again = !last_left.empty() && left == last_left;
			last_left = left;
			p.conditions.push_back(r);
			return true;
		}

		lua_State* L;
		program& p;
		std::string last_left;
		int constants = 0, next_constant = 0;
	};

	// ---- program to answer ----

	// Facts: value get(fact), and touches(L, index): 1 when the NPC touches an object whose visual is a key with a true
	// value in the table at index, 0 when not
	template <typename Facts>
	class runner
	{
	public:
		runner(lua_State* L, const program& p, Facts& facts) : L(L), p(p), facts(facts) {}

		answer run(uint32_t context_number)
		{
			const int top = lua_gettop(L);
			if (!lua_checkstack(L, 14))
				return ask;
			script_own_ref::push_table(L);
			lua_rawgeti(L, -1, p.constants);
			constants = top + 2;
			context = top + 4;
			storage = top + 5;
			answer result = ask;
			if (lua_istable(L, constants))
			{
				lua_rawgeti(L, constants, slot_contexts);
				lua_rawgeti(L, -1, int(context_number));
				lua_pushnil(L); // storage
				if (lua_istable(L, context) && same_function())
					result = decide();
			}
			lua_settop(L, top);
			return result;
		}

	private:
		// The class still has the function the rules stand for
		bool same_function()
		{
			lua_rawgeti(L, constants, slot_class);
			lua_rawgeti(L, constants, slot_evaluate);
			lua_rawget(L, -2);
			lua_rawgeti(L, constants, slot_function);
			const bool same = lua_rawequal(L, -1, -2) != 0;
			lua_pop(L, 3);
			return same;
		}

		answer decide()
		{
			for (const rule& r : p.rules)
			{
				bool all = true;
				for (int i = r.first; all && i < r.first + r.count; ++i)
				{
					const answer a = test(p.conditions[i]);
					if (a == ask)
						return ask;
					all = a == yes;
				}
				if (all)
					return r.result;
			}
			return p.otherwise;
		}

		static answer is(bool v) { return v ? yes : no; }

		answer test(const condition& c)
		{
			if (c.what == is_empty || c.what == touches_not)
			{
				const int top = lua_gettop(L);
				const value t = read(c.a, true);
				answer result = ask;
				if (t.type == value::table)
				{
					const int table = lua_gettop(L);
					if (c.what == touches_not)
					{
						if (!t.may_equal) // a metatable may know more keys
							result = is(!facts.touches(L, table));
					}
					else
					{
						lua_pushnil(L);
						result = is(!lua_next(L, table));
					}
				}
				lua_settop(L, top);
				return result;
			}
			// Rows often ask the same field again, and nothing changes while they do
			if (!c.a.again || last != &c - 1)
				left = read(c.a, false);
			last = &c;
			const value& a = left;
			if (a.type == value::unknown)
				return ask;
			if (c.what == holds)
				return is(a.truthy());
			if (c.what == holds_not)
				return is(!a.truthy());
			const value b = read(c.b, false);
			if (b.type == value::unknown)
				return ask;
			if (c.what == at_least || c.what == less)
			{
				// Anything but two numbers is an error or a comparison of strings in Lua
				if (a.type != value::number || b.type != value::number)
					return ask;
				return is(c.what == less ? a.num < b.num : a.num >= b.num);
			}
			if ((a.type == value::table || a.type == value::object) && a.type == b.type && a.address != b.address
				&& (a.may_equal || b.may_equal))
				return ask;
			return is(same(a, b) == (c.what == equal));
		}

		static bool same(const value& a, const value& b)
		{
			const bool a_string = a.type == value::string || a.type == value::text;
			const bool b_string = b.type == value::string || b.type == value::text;
			if (a_string && b_string)
				return a.type == value::string && b.type == value::string ? a.address == b.address : !strcmp(a.chars, b.chars);
			if (a.type != b.type)
				return false;
			switch (a.type)
			{
			case value::nil: return true;
			case value::boolean: return a.flag == b.flag;
			case value::number: return a.num == b.num;
			default: return a.address == b.address;
			}
		}

		// With keep the value stays on the stack, if it is a table
		value read(const operand& o, bool keep)
		{
			if (o.from == operand::literal)
				return o.constant;
			if (o.from == operand::engine)
				return facts.get(o.asked);
			const int top = lua_gettop(L);
			if (o.from == operand::context)
				lua_pushvalue(L, context);
			else if (o.from == operand::globals)
				lua_rawgeti(L, constants, slot_globals);
			else if (!push_storage())
			{
				lua_settop(L, top);
				return value::not_known();
			}
			for (int i = o.first; i < o.first + o.count; ++i)
			{
				const step& s = p.steps[i];
				if (s.by_fact)
				{
					const value key = facts.get(fact(s.index));
					if (key.type == value::number)
						lua_pushnumber(L, key.num);
					else
					{
						lua_settop(L, top);
						return value::not_known();
					}
				}
				else
					lua_rawgeti(L, constants, s.index);
				if (!field())
				{
					lua_settop(L, top);
					return value::not_known();
				}
			}
			const value result = top_value();
			if (!keep || result.type != value::table)
				lua_settop(L, top);
			return result;
		}

		// db.storage[context.id], looked up once
		bool push_storage()
		{
			if (!storage_known)
			{
				if (!find_storage())
					return false;
				lua_replace(L, storage);
				storage_known = true;
			}
			lua_pushvalue(L, storage);
			return true;
		}

		bool find_storage()
		{
			lua_rawgeti(L, constants, slot_db);
			lua_rawgeti(L, constants, slot_storage);
			if (!field())
				return false;
			lua_rawgeti(L, constants, slot_id);
			lua_rawget(L, context);
			return field();
		}

		// table, key -> table[key]; false when that is more than a look into the table
		bool field()
		{
			if (!lua_istable(L, -2))
				return false;
			lua_rawget(L, -2);
			if (lua_isnil(L, -1) && lua_getmetatable(L, -2))
				return false;
			lua_remove(L, -2);
			return true;
		}

		value top_value()
		{
			value r;
			switch (lua_type(L, -1))
			{
			case LUA_TNIL: break;
			case LUA_TBOOLEAN: r = value::of(lua_toboolean(L, -1) != 0); break;
			case LUA_TNUMBER: r = value::of(double(lua_tonumber(L, -1))); break;
			case LUA_TSTRING:
				r.type = value::string;
				r.address = lua_topointer(L, -1);
				r.chars = lua_tostring(L, -1);
				break;
			case LUA_TTABLE:
			case LUA_TUSERDATA:
			case LUA_TFUNCTION:
				r.type = lua_istable(L, -1) ? value::table : value::object;
				r.address = lua_topointer(L, -1);
				if (lua_getmetatable(L, -1))
				{
					lua_pop(L, 1);
					r.may_equal = true;
				}
				break;
			default: r.type = value::unknown; break;
			}
			return r;
		}

		lua_State* L;
		const program& p;
		Facts& facts;
		int constants = 0, context = 0, storage = 0; // places on the stack
		bool storage_known = false;
		const condition* last = nullptr; // whose left side is in "left"
		value left;
	};
}
