#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "script_own_ref.h"

// "How much more does this NPC see of that object": visual_memory_manager.get_visible_value of Stealth Overhaul (G.A.M.M.A.),
// asked for every NPC and every object in its view, worked out by the engine. docs/script-help.md, "The visible value".
// The mod keeps the say: the script add-on, which knows the versions of that function, gives the numbers that differ
// between them and a function for what holds for one frame. Everything else is read where the script reads it, at the moment
// of the question: its own local variables, the tables behind them and db.storage. What the script would write is
// written there, too. So either can answer the next question.
// No engine headers: tests/equality/visible.sh of the add-on runs this code against the scripts.

#ifdef _MSC_VER
#pragma float_control(precise, on, push) // 1 / 0 and what comes of it as in Lua
#endif

namespace visible_rules
{
	struct question
	{
		double time_quant, luminocity, velocity_factor, velocity, distance, object_distance;
	};

	enum result
	{
		answered,
		ask, // the script has to be called
		broken // the add-on's functions raised an error, see error(): nothing is answered any more
	};

	// What the comparison with the script's own number comes to, see rules::compare
	enum verdict
	{
		same_number,
		light_changed, // the target's brightness changed between the two, and with the new one the numbers are the same
		different_number
	};

	// The same for all questions of a frame: what spec.frame() returns, in this order
	struct frame_values
	{
		double michiko, night, lights, light_inc, underground, k_memory, k_distance, k_velocity, k_weight, k_luminocity,
			weight, crouch, player_id, player_torch;
	};

	class rules
	{
		enum slot { s_script = 1, s_name, s_replacement, s_original, s_db, s_frame, s_class, s_storage, s_scheme, s_count };
		enum variable { v_memory, v_marked, v_actor_marked, v_shot, v_camo, v_jacket, v_r1, v_count };

		int m_kept = LUA_NOREF; // the table with the slots
		int m_upvalue[v_count];
		double m_divisor = 0, m_night_factor = 0;
		bool m_known = false; // the frame's values are there
		bool m_wanted = false; // ... and the script wants the engine to answer in this frame
		uint32_t m_time = 0;
		frame_values m_frame;
		double m_brightness = -1; // of the target in the last answer, -1: not asked for
		std::vector<std::pair<int, int>> m_classes; // class id: 1 stalker or player, 2 monster, 0 neither
		std::string m_error;

		static double clamped(double v, double low, double high) { return v < low ? low : (v > high ? high : v); }

		static double number_field(lua_State* L, int table, const char* name)
		{
			lua_pushstring(L, name);
			lua_rawget(L, table);
			const double v = lua_tonumber(L, -1);
			lua_pop(L, 1);
			return v;
		}

		bool failed(lua_State* L)
		{
			const char* text = lua_tostring(L, -1);
			m_error = text ? text : "?";
			return false;
		}

		bool read_frame(lua_State* L, int kept)
		{
			m_wanted = false;
			const int top = lua_gettop(L);
			lua_rawgeti(L, kept, s_frame);
			const int count = int(sizeof(m_frame) / sizeof(double));
			if (lua_pcall(L, 0, count, 0))
				return failed(L);
			double* values = &m_frame.michiko;
			bool numbers = true;
			for (int i = 0; i < count; ++i)
			{
				numbers = numbers && (lua_type(L, top + 1 + i) == LUA_TNUMBER);
				values[i] = lua_tonumber(L, top + 1 + i);
			}
			m_wanted = numbers; // nil: not in this frame
			lua_settop(L, top);
			return true;
		}

		// -1: error
		int class_of(lua_State* L, int kept, int class_id)
		{
			for (const auto& known : m_classes)
				if (known.first == class_id)
					return known.second;
			lua_rawgeti(L, kept, s_class);
			lua_pushinteger(L, class_id);
			if (lua_pcall(L, 1, 1, 0))
			{
				failed(L);
				return -1;
			}
			const int found = int(lua_tointeger(L, -1));
			lua_pop(L, 1);
			m_classes.push_back(std::make_pair(class_id, found));
			return found;
		}

		double variable_number(lua_State* L, int function, variable v) const
		{
			lua_getupvalue(L, function, m_upvalue[v]);
			const double number = lua_tonumber(L, -1);
			lua_pop(L, 1);
			return number;
		}

		template <class World>
		result work_out(lua_State* L, int kept, World& world, const question& q, bool write, double& value)
		{
			// Whoever has taken the function's place is asked
			lua_rawgeti(L, kept, s_script);
			lua_rawgeti(L, kept, s_name);
			lua_rawget(L, -2);
			lua_rawgeti(L, kept, s_original);
			const int function = lua_gettop(L);
			if (!lua_rawequal(L, -1, -2))
			{
				lua_rawgeti(L, kept, s_replacement);
				if (!lua_rawequal(L, -1, -3))
					return ask;
			}
			const uint32_t now = world.time();
			if (!m_known || (now != m_time))
			{
				m_known = true;
				m_time = now;
				if (!read_frame(L, kept))
					return broken;
			}
			if (!m_wanted)
				return ask;
			const frame_values& f = m_frame;

			const int observer_class = class_of(L, kept, world.observer_class());
			const int target_class = observer_class < 0 ? -1 : class_of(L, kept, world.target_class());
			if (target_class < 0)
				return broken;
			lua_getupvalue(L, function, m_upvalue[v_memory]);
			const int memory_table = lua_gettop(L);
			lua_getupvalue(L, function, m_upvalue[v_marked]);
			const int marked_table = lua_gettop(L);
			if (!lua_istable(L, memory_table) || !lua_istable(L, marked_table))
				return ask;
			lua_getupvalue(L, function, m_upvalue[v_r1]);
			const bool r1 = !!lua_toboolean(L, -1);

			const uint32_t id = world.observer_id(), target = world.target_id();
			const double object_distance = q.object_distance;
			const double distance = q.distance <= 0 ? 0.00001 : q.distance;

			// light
			m_brightness = -1;
			double luminocity = q.luminocity;
			if (r1)
				luminocity = luminocity <= 0 ? 0.0001 : luminocity;
			else
			{
				const double own = world.target_luminocity();
				m_brightness = own;
				luminocity = (own + std::sqrt(own) + f.lights) / m_divisor;
				if (f.night != 0)
					luminocity = f.michiko != 0 ? clamped(std::pow(luminocity * 7, 3.0), 0.01, 0.99)
						: clamped(std::pow(luminocity * m_night_factor, 1.6), 0.01, 0.99);
			}
			luminocity += f.light_inc;
			if (f.underground != 0)
				luminocity += 0.35;
			if (!r1)
			{
				double lit = luminocity;
				if ((double(target) == f.player_id) && (f.player_torch != 0))
					lit = luminocity + 20 / object_distance;
				if ((object_distance <= 25) && (distance > 90) && (observer_class == 1) && world.observer_torch())
					lit = luminocity + 10 / object_distance;
				luminocity = lit;
			}

			// camouflage and weight
			double camo = 1;
			const double camo_k = variable_number(L, function, v_camo);
			if ((camo_k > 0) && (q.velocity == 0) && (object_distance >= 30))
				camo = clamped(camo_k / 20 * (1 - object_distance * 0.01), 0.02, 1.0);
			const double near_weight = 1.1 - 0.02 * object_distance;
			const double distance_weight = near_weight > 0.01 ? near_weight : 0.01;

			// observer
			double danger = 1, scheme = 1, memory = 0;
			double actor_marked = variable_number(L, function, v_actor_marked);
			if (world.observer_alive())
			{
				if (observer_class == 1)
					danger = q.time_quant * 2;
				else if (observer_class == 2)
					danger = 0.003 / q.time_quant;
				if (on_guard(L, kept, id))
					scheme = 0.5;

				if (target_class && world.target_alive())
				{
					// vision_memory[observer][target]
					bool seen = false;
					lua_rawgeti(L, memory_table, int(id));
					if (lua_istable(L, -1))
					{
						lua_rawgeti(L, -1, int(target));
						seen = !!lua_toboolean(L, -1);
						lua_pop(L, 1);
					}
					lua_pop(L, 1);
					if (world.sees())
					{
						if (!seen && write)
						{
							lua_createtable(L, 0, 1);
							lua_pushboolean(L, 1);
							lua_rawseti(L, -2, int(target));
							lua_rawseti(L, memory_table, int(id));
						}
					}
					else if (seen)
					{
						const double since = (double(now) - world.memory_time()) * 0.001;
						const double one = 1 / since;
						memory = f.k_memory * (7.5 * (one * one)) * world.threshold();
					}
					lua_rawgeti(L, marked_table, int(id));
					const double now_marked = lua_toboolean(L, -1) ? 50000 : 0;
					lua_pop(L, 1);
					if (write && (now_marked != actor_marked))
					{
						lua_pushnumber(L, now_marked);
						lua_setupvalue(L, function, m_upvalue[v_actor_marked]);
					}
					actor_marked = now_marked;
				}
			}
			if (!(memory > 0.01))
				memory = 0;

			const double step_distance = ((distance - object_distance / 1.15) / distance) * f.k_distance;
			const double light_distance = (distance - object_distance / 1.35) / distance;
			const double velocity = (1 + q.velocity_factor * q.velocity) * f.k_velocity;
			const double heavy = f.weight * variable_number(L, function, v_jacket) * distance_weight * f.k_weight;
			const double weight = heavy > 1 ? heavy : 1;
			const double light = (33 * luminocity * light_distance + variable_number(L, function, v_shot)) * f.k_luminocity;
			value = light * velocity * step_distance * weight * f.crouch * danger * camo * scheme + memory + actor_marked;
			return answered;
		}

		// db.storage[id].active_scheme is "guard" or "sniper"
		static bool on_guard(lua_State* L, int kept, uint32_t id)
		{
			const int top = lua_gettop(L);
			bool guard = false;
			lua_rawgeti(L, kept, s_db);
			lua_rawgeti(L, kept, s_storage);
			lua_rawget(L, -2);
			if (lua_istable(L, -1))
			{
				lua_rawgeti(L, -1, int(id));
				if (lua_istable(L, -1))
				{
					lua_rawgeti(L, kept, s_scheme);
					lua_rawget(L, -2);
					if (lua_type(L, -1) == LUA_TSTRING)
					{
						const char* name = lua_tostring(L, -1);
						guard = !strcmp(name, "guard") || !strcmp(name, "sniper");
					}
				}
			}
			lua_settop(L, top);
			return guard;
		}

	public:
		bool there() const { return m_kept != LUA_NOREF; }
		const std::string& error() const { return m_error; }

		// The Lua state goes, and everything kept in it
		void forget()
		{
			m_kept = LUA_NOREF;
			m_known = false;
			m_classes.clear();
		}

		void drop(lua_State* L)
		{
			if (there())
				script_own_ref::remove(L, m_kept);
			forget();
		}

		// The table at "spec", see docs/script-help.md. False: something is missing, see error()
		bool take(lua_State* L, int spec)
		{
			static const char* const names[s_count] = {
				"", "script", "name", "replacement", "original", "db", "frame", "class", "", ""
			};
			static const int types[s_count] = {
				0, LUA_TTABLE, LUA_TSTRING, LUA_TFUNCTION, LUA_TFUNCTION, LUA_TTABLE, LUA_TFUNCTION, LUA_TFUNCTION, 0, 0
			};
			static const char* const variables[v_count] = {
				"vision_memory", "marked", "actor_marked", "pewpewmult", "get_camo_k", "jacketmult", "is_r1"
			};
			drop(L);
			const int top = lua_gettop(L);
			lua_checkstack(L, 40);
			lua_createtable(L, s_count, 0);
			const int kept = lua_gettop(L);
			for (int i = 1; i <= s_class; ++i)
			{
				lua_pushstring(L, names[i]);
				lua_rawget(L, spec);
				if (lua_type(L, -1) != types[i])
				{
					m_error = std::string("field ") + names[i];
					lua_settop(L, top);
					return false;
				}
				lua_rawseti(L, kept, i);
			}
			lua_pushliteral(L, "storage");
			lua_rawseti(L, kept, s_storage);
			lua_pushliteral(L, "active_scheme");
			lua_rawseti(L, kept, s_scheme);

			lua_rawgeti(L, kept, s_original);
			for (int v = 0; v < v_count; ++v)
			{
				m_upvalue[v] = 0;
				for (int i = 1; !m_upvalue[v]; ++i)
				{
					const char* name = lua_getupvalue(L, -1, i);
					if (!name)
						break;
					lua_pop(L, 1);
					if (!strcmp(name, variables[v]))
						m_upvalue[v] = i;
				}
				if (!m_upvalue[v])
				{
					m_error = std::string("variable ") + variables[v];
					lua_settop(L, top);
					return false;
				}
			}
			m_divisor = number_field(L, spec, "divisor");
			m_night_factor = number_field(L, spec, "night_factor");
			if (!(m_divisor > 0) || !(m_night_factor > 0))
			{
				m_error = "divisor, night_factor";
				lua_settop(L, top);
				return false;
			}
			lua_settop(L, kept);
			m_kept = script_own_ref::add(L);
			lua_settop(L, top);
			return true;
		}

		// write false: only the number, the script will be called as well and write itself
		template <class World>
		result answer(lua_State* L, World& world, const question& q, bool write, double& value)
		{
			if (!there())
				return ask;
			const int top = lua_gettop(L);
			if (!lua_checkstack(L, 40))
				return ask;
			script_own_ref::push(L, m_kept);
			const result r = work_out(L, top + 1, world, q, write, value);
			lua_settop(L, top);
			if (r == broken)
				drop(L);
			return r;
		}

		double brightness() const { return m_brightness; }

		// The script has been called right after answer() (write false) gave "first" with the brightness "light". Everything both
		// read belongs to the game thread, but not the target's brightness: drawing, at the same time on another thread, renews
		// it once a frame at most (CROS_impl::update). Then the two have worked with different numbers, and either is right.
		// The proof: the brightness is another one now, and with it the engine comes to the script's number.
		template <class World, class Same>
		verdict compare(lua_State* L, World& world, const question& q, double first, double light, double script, const Same& same, double& again)
		{
			again = first;
			if (same(script, first))
				return same_number;
			double value = 0;
			if (answer(L, world, q, false, value) != answered || m_brightness == light || !same(script, value))
				return different_number;
			again = value;
			return light_changed;
		}
	};
}

#ifdef _MSC_VER
#pragma float_control(pop)
#endif
