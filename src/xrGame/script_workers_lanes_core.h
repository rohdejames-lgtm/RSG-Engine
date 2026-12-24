#pragma once
// Script lanes: Lua states of their own in which a copy of a hot script function
// answers the engine's question at the moment it is asked, on whichever thread
// asks. Nothing is worked out ahead and nothing is ever old: a lane function is
// called like the original would be, reads the engine through accessor functions
// and the scripts' own tables through copies kept here (facts, registers), and
// hands back what the original would have written as a list of writes.
//
// Who may do what:
//   owner     the thread that may run the game's Lua state at that moment (main or
//             game thread, never both). Publishes facts, commits answers in the
//             original order, flushes writes into the game's state.
//   asker     any thread, while the owner publishes and commits nothing: the game
//             thread between two script calls, or all threads of a read-only
//             phase. Several askers at once take different lanes.
//   keeper    one thread of this file that collects garbage in lanes nobody uses.
//
// The answer of a lane function depends only on its arguments, the accessors, the
// published copies and the writes committed before it. So it is the same for
// every number of threads, and the lanes run without the JIT, because compiled
// and interpreted code may differ in the last digit of pow().
//
// Knows nothing of the engine. Only lua.hpp and the standard library:
// tests/script_lanes builds this file with the tree's LuaJIT on Linux.
#include "lua.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace script_lanes
{
	enum
	{
		max_lanes = 10, // 8 askers, the owner and the keeper can each hold one
		max_kinds = 8,
		max_arguments = 12,
		max_writes = 4, // per answer
		fact_slots = 8, // numbers per object
		frame_slots = 64,
		max_wanted = 4096, // objects one lane may ask facts for between two syncs
		hook_count = 10000000 // instructions after which a lane call is stopped
	};

	// "The original would have done registers[reg][key] = value (or nil)"
	struct write
	{
		uint32_t reg;
		uint32_t key;
		double value;
		bool has;
	};

	struct answer
	{
		double value;
		bool hit; // false: the lane cannot tell, ask the original
		bool add; // commit() adds what registers[add_reg][add_key] holds at that moment
		uint8_t count;
		int8_t kind;
		uint32_t observer;
		uint32_t add_reg, add_key;
		write writes[max_writes];

		answer() : value(0.0), hit(false), add(false), count(0), kind(-1), observer(0), add_reg(0), add_key(0)
		{
		}
	};

	// The questions of one observer that are answered in a row before any of them is
	// committed (a read-only phase): each sees the writes of those before it.
	struct job
	{
		std::vector<write> writes;
	};

	struct lane;

	// What an accessor function finds through current_call(L)
	struct call
	{
		uint32_t observer, target;
		void* user; // the asker's own pointer
		answer* out;
		job* row;
	};

	struct kind_counters
	{
		std::atomic<uint64_t> asked, hit, no_answer, off_or_busy;

		kind_counters() : asked(0), hit(0), no_answer(0), off_or_busy(0)
		{
		}
	};

	class lanes;

	struct lane
	{
		lua_State* state;
		lanes* owner;
		std::atomic<bool> taken;
		const call* current;
		int judge_ref[max_kinds];
		int traceback_ref;
		std::atomic<int> memory_kb; // after the last call
		std::atomic<int> collected_kb; // after the last collection
		std::vector<uint32_t> wanted;
		kind_counters counters[max_kinds];
		char pad[64]; // lanes of different threads on different cache lines

		lane() : state(nullptr), owner(nullptr), taken(false), current(nullptr), traceback_ref(LUA_NOREF), memory_kb(0), collected_kb(0)
		{
			for (int k = 0; k < max_kinds; ++k)
				judge_ref[k] = LUA_NOREF;
		}
	};

	inline const call* current_call(lua_State* L)
	{
		const lane* l = static_cast<const lane*>(lua_touserdata(L, lua_upvalueindex(1)));
		return l ? l->current : nullptr;
	}

	inline uint64_t reg_key(uint32_t reg, uint32_t key)
	{
		return (uint64_t(reg) << 32) | key;
	}

	class lanes
	{
	public:
		typedef void (*log_function)(const char* text);
		typedef void (*scope_function)(int enter); // around every entry into a lane state (the Windows worker arena)

		struct kind_data
		{
			std::string name;
			std::string file;
			double version;
			bool used;
			std::atomic<bool> on; // the owner's switch: the copies are complete and the original is the known one
			std::atomic<bool> broken; // a lane function raised an error
			std::vector<uint32_t> miss_regs; // registers of the observer the original may write when it runs in the lane's place
			std::vector<uint64_t> miss_keys; // single entries it may write, whoever the observer is

			kind_data() : version(0), used(false), on(false), broken(false)
			{
			}
		};

		lanes() : m_count(0), m_log(nullptr), m_scope(nullptr), m_accessors(nullptr), m_memory_limit_kb(0), m_keeper_stop(false),
		          m_keeper_wake(false), m_keeper_runs(0), m_too_big(false)
		{
			for (int i = 0; i < frame_slots; ++i)
				m_frame_has[i] = false;
		}

		~lanes()
		{
			close();
		}

		lanes(const lanes&) = delete;
		lanes& operator=(const lanes&) = delete;

		// ---- owner, while nobody asks ----

		// accessors: a list ended by {0, 0}; each becomes a function of the table a lane file gets,
		// with the lane as its first upvalue (current_call). memory_limit_kb: per state, 0 = none.
		bool create(int count, const luaL_Reg* accessors, scope_function scope, log_function log, int memory_limit_kb, std::string& error)
		{
			close();
			m_log = log;
			m_scope = scope;
			m_accessors = accessors;
			m_memory_limit_kb = memory_limit_kb;
			m_too_big.store(false);
			if (count < 1)
				count = 1;
			if (count > max_lanes)
				count = max_lanes;
			scope_guard guard(m_scope);
			for (int i = 0; i < count; ++i)
			{
				lane& l = m_lanes[i];
				l.owner = this;
				l.state = luaL_newstate();
				if (!l.state)
				{
					error = "no memory for a script lane";
					m_count = i;
					guard.leave();
					close();
					return false;
				}
				setup_arguments arguments = {this, &l};
				if (lua_cpcall(l.state, &setup, &arguments))
				{
					const char* text = lua_tostring(l.state, -1);
					error = text ? text : "error while a script lane was made";
					m_count = i + 1;
					guard.leave();
					close();
					return false;
				}
				l.memory_kb.store(lua_gc(l.state, LUA_GCCOUNT, 0));
				l.collected_kb.store(l.memory_kb.load());
				l.wanted.reserve(max_wanted);
			}
			m_count = count;
			return true;
		}

		// Runs a lane file in every lane. It gets the table of functions as its argument and returns
		// { kind = name, version = number, judge = function(observer id, target id, ...),
		//   miss_regs = { reg, ... }, miss_keys = { reg, key, reg, key, ... } }
		int load(const char* file_name, const char* text, size_t size, std::string& error)
		{
			if (!m_count)
			{
				error = "no lanes";
				return -1;
			}
			int kind = -1;
			scope_guard guard(m_scope);
			for (int i = 0; i < m_count; ++i)
			{
				lane& l = m_lanes[i];
				lua_State* L = l.state;
				const int top = lua_gettop(L);
				const std::string chunk = std::string("@") + file_name;
				bool ok = !luaL_loadbuffer(L, text, size, chunk.c_str());
				if (ok)
				{
					lua_rawgeti(L, LUA_REGISTRYINDEX, m_api_ref[i]);
					ok = !protected_call(l, 1, 1, error);
				}
				else
					error = text_at(L, -1);
				if (ok && !lua_istable(L, -1))
				{
					error = std::string(file_name) + ": a lane file must return a table";
					ok = false;
				}
				if (ok)
				{
					lua_getfield(L, -1, "kind");
					lua_getfield(L, -2, "judge");
					if (!lua_isstring(L, -2) || !lua_isfunction(L, -1))
					{
						error = std::string(file_name) + ": the table needs kind (a string) and judge (a function)";
						ok = false;
					}
				}
				if (ok && i == 0)
				{
					const std::string name = lua_tostring(L, -2);
					kind = find(name.c_str());
					if (kind >= 0 && m_kinds[kind].used)
					{
						error = "a file loaded before it already answers kind [" + name + "]";
						ok = false;
					}
					if (ok && kind < 0)
					{
						for (int k = 0; k < max_kinds; ++k)
							if (m_kinds[k].name.empty())
							{
								kind = k;
								break;
							}
						if (kind < 0)
						{
							error = "too many kinds";
							ok = false;
						}
					}
					if (ok)
					{
						kind_data& data = m_kinds[kind];
						data.name = name;
						data.file = file_name;
						lua_getfield(L, -3, "version");
						data.version = lua_tonumber(L, -1);
						lua_pop(L, 1);
						data.miss_regs.clear();
						lua_getfield(L, -3, "miss_regs");
						if (lua_istable(L, -1))
						{
							const int n = int(lua_objlen(L, -1));
							for (int r = 1; r <= n; ++r)
							{
								lua_rawgeti(L, -1, r);
								data.miss_regs.push_back(uint32_t(lua_tonumber(L, -1)));
								lua_pop(L, 1);
							}
						}
						lua_pop(L, 1);
						data.miss_keys.clear();
						lua_getfield(L, -3, "miss_keys");
						if (lua_istable(L, -1))
						{
							const int n = int(lua_objlen(L, -1));
							for (int r = 1; r + 1 <= n; r += 2)
							{
								lua_rawgeti(L, -1, r);
								lua_rawgeti(L, -2, r + 1);
								data.miss_keys.push_back(reg_key(uint32_t(lua_tonumber(L, -2)), uint32_t(lua_tonumber(L, -1))));
								lua_pop(L, 2);
							}
						}
						lua_pop(L, 1);
					}
				}
				if (ok)
				{
					// judge is on top
					if (l.judge_ref[kind] != LUA_NOREF)
						luaL_unref(L, LUA_REGISTRYINDEX, l.judge_ref[kind]);
					l.judge_ref[kind] = luaL_ref(L, LUA_REGISTRYINDEX);
				}
				lua_settop(L, top);
				l.memory_kb.store(lua_gc(L, LUA_GCCOUNT, 0));
				l.collected_kb.store(l.memory_kb.load());
				if (!ok)
				{
					// A file that fails in one lane is in none
					if (kind >= 0)
						for (int j = 0; j < i; ++j)
						{
							luaL_unref(m_lanes[j].state, LUA_REGISTRYINDEX, m_lanes[j].judge_ref[kind]);
							m_lanes[j].judge_ref[kind] = LUA_NOREF;
						}
					return -1;
				}
			}
			kind_data& data = m_kinds[kind];
			data.broken.store(false);
			data.on.store(false);
			data.used = true;
			return kind;
		}

		void close()
		{
			stop_keeper();
			{
				scope_guard guard(m_scope);
				for (int i = 0; i < m_count; ++i)
				{
					lane& l = m_lanes[i];
					if (l.state)
						lua_close(l.state);
					l.state = nullptr;
					l.current = nullptr;
					l.wanted.clear();
					l.taken.store(false);
					for (int k = 0; k < max_kinds; ++k)
						l.judge_ref[k] = LUA_NOREF;
				}
			}
			m_count = 0;
			for (int k = 0; k < max_kinds; ++k)
			{
				m_kinds[k].used = false;
				m_kinds[k].on.store(false);
				m_kinds[k].name.clear();
				m_kinds[k].miss_regs.clear();
				m_kinds[k].miss_keys.clear();
			}
			forget_all();
		}

		// Everything published and everything not yet flushed (level change, scripts loaded again)
		void forget_all()
		{
			m_facts.clear();
			for (int i = 0; i < frame_slots; ++i)
				m_frame_has[i] = false;
			m_regs.clear();
			m_unknown.clear();
			++m_epoch;
			m_pending.clear();
			m_pending_index.clear();
			m_blobs.clear();
		}

		int count() const
		{
			return m_count;
		}

		int find(const char* name) const
		{
			for (int k = 0; k < max_kinds; ++k)
				if (!m_kinds[k].name.empty() && m_kinds[k].name == name)
					return k;
			return -1;
		}

		const kind_data* kind(int k) const
		{
			return (k >= 0 && k < max_kinds && m_kinds[k].used) ? &m_kinds[k] : nullptr;
		}

		void set_kind_on(int k, bool on)
		{
			if (k >= 0 && k < max_kinds && m_kinds[k].used)
				m_kinds[k].on.store(on, std::memory_order_relaxed);
		}

		// Any thread
		bool kind_ready(int k) const
		{
			return k >= 0 && k < max_kinds && m_kinds[k].used && m_kinds[k].on.load(std::memory_order_relaxed) &&
				!m_kinds[k].broken.load(std::memory_order_relaxed) && !m_too_big.load(std::memory_order_relaxed);
		}

		// A number about one object that only scripts know; has = false takes it away
		void set_fact(uint32_t id, uint32_t slot, bool has, double value)
		{
			if (slot >= fact_slots)
				return;
			object_facts& f = m_facts[id];
			f.value[slot] = value;
			if (has)
				f.set = uint8_t(f.set | (1u << slot));
			else
				f.set = uint8_t(f.set & ~(1u << slot));
		}

		// The object left the game
		void forget(uint32_t id)
		{
			m_facts.erase(id);
		}

		void set_frame(uint32_t slot, bool has, double value)
		{
			if (slot >= frame_slots)
				return;
			m_frame[slot] = value;
			m_frame_has[slot] = has;
		}

		// A text for the lanes (settings too large for numbers); a lane reads it again when the version changed
		void set_blob(uint32_t index, const char* text, size_t size)
		{
			if (index >= 16)
				return;
			if (m_blobs.size() <= index)
				m_blobs.resize(index + 1);
			m_blobs[index].text.assign(text, size);
			++m_blobs[index].version;
		}

		// The owner read the scripts' tables again: what the original may have written behind the
		// lanes' back is known again, through the set_reg calls that follow for everything that changed
		void begin_sync()
		{
			m_unknown.clear();
		}

		// Counts forget_all(): whoever publishes must tell everything again when it has changed
		uint32_t epoch() const
		{
			return m_epoch;
		}

		// The scripts' table "reg" holds value under key (has = false: nothing)
		void set_reg(uint32_t reg, uint32_t key, bool has, double value)
		{
			const uint64_t k = reg_key(reg, key);
			if (has)
				m_regs[k] = value;
			else
				m_regs.erase(k);
			m_unknown.erase(k);
		}

		// Objects whose facts a lane missed since the last call
		template <typename F>
		void take_wanted(F&& each)
		{
			for (int i = 0; i < m_count; ++i)
			{
				lane& l = m_lanes[i];
				take(l); // the keeper may be in it
				for (uint32_t id : l.wanted)
					each(id);
				l.wanted.clear();
				release(l);
			}
		}

		// ---- asker ----

		// False: no answer, the original has to be asked (and missed() told on the owner's thread).
		// row: see job. user: for the accessors.
		bool ask(int kind, uint32_t observer, uint32_t target, const double* arguments, int argument_count, void* user, answer& out, job* row = nullptr)
		{
			out.hit = false;
			out.add = false;
			out.count = 0;
			out.kind = int8_t(kind);
			out.observer = observer;
			if (!kind_ready(kind) || argument_count > max_arguments)
				return false;
			lane* l = take_any();
			if (!l)
			{
				m_no_lane[kind].fetch_add(1, std::memory_order_relaxed);
				return false;
			}
			kind_counters& counters = l->counters[kind];
			counters.asked.fetch_add(1, std::memory_order_relaxed);
			if (l->judge_ref[kind] == LUA_NOREF)
			{
				counters.off_or_busy.fetch_add(1, std::memory_order_relaxed);
				release(*l);
				return false;
			}

			call here = {observer, target, user, &out, row};
			l->current = &here;
			lua_State* L = l->state;
			const size_t row_size = row ? row->writes.size() : 0;
			std::string error;
			bool ok;
			{
				scope_guard guard(m_scope);
				const int top = lua_gettop(L);
				lua_rawgeti(L, LUA_REGISTRYINDEX, l->judge_ref[kind]);
				lua_pushnumber(L, lua_Number(observer));
				lua_pushnumber(L, lua_Number(target));
				for (int i = 0; i < argument_count; ++i)
					lua_pushnumber(L, arguments[i]);
				ok = !protected_call(*l, 2 + argument_count, 1, error);
				if (ok)
				{
					const int type = lua_type(L, -1);
					if (type == LUA_TNUMBER)
					{
						out.value = lua_tonumber(L, -1);
						out.hit = true;
					}
					else if (type == LUA_TBOOLEAN)
					{
						out.value = lua_toboolean(L, -1) ? 1.0 : 0.0;
						out.hit = true;
					}
				}
				lua_settop(L, top);
				l->memory_kb.store(lua_gc(L, LUA_GCCOUNT, 0), std::memory_order_relaxed);
			}
			l->current = nullptr;

			if (!ok)
			{
				kind_data& data = m_kinds[kind];
				if (!data.broken.exchange(true) && m_log)
					m_log(("! lua_lanes: kind [" + data.name + "] is off until the scripts are loaded again: " + error).c_str());
			}
			if (!out.hit)
			{
				// What it wrote before it gave up does not count
				out.count = 0;
				out.add = false;
				if (row)
					row->writes.resize(row_size);
				counters.no_answer.fetch_add(1, std::memory_order_relaxed);
			}
			else
				counters.hit.fetch_add(1, std::memory_order_relaxed);
			release(*l);
			return out.hit;
		}

		// ---- owner, in the order the original would have been asked ----

		// The answer is used: its writes count from now on. False: the answer needed a register
		// that the original has written since the last sync; ask the original (and tell missed()).
		bool commit(answer& a)
		{
			if (!a.hit)
				return false;
			// The original has answered for this observer since the answer was made (a row of a
			// phase, an earlier answer of which was refused): it was made from tables that are no more
			if (a.kind >= 0 && a.kind < max_kinds)
				for (uint32_t reg : m_kinds[a.kind].miss_regs)
					if (m_unknown.count(reg_key(reg, a.observer)))
					{
						m_refused[a.kind].fetch_add(1, std::memory_order_relaxed);
						a.hit = false;
						return false;
					}
			if (a.add)
			{
				const uint64_t k = reg_key(a.add_reg, a.add_key);
				const auto waiting = m_pending_index.find(k);
				if (waiting != m_pending_index.end())
					a.value += m_pending[waiting->second].has ? m_pending[waiting->second].value : 0.0;
				else if (m_unknown.count(k))
				{
					if (a.kind >= 0 && a.kind < max_kinds)
						m_refused[a.kind].fetch_add(1, std::memory_order_relaxed);
					a.hit = false;
					return false;
				}
				else
				{
					const auto found = m_regs.find(k);
					if (found != m_regs.end())
						a.value += found->second;
				}
				a.add = false;
			}
			for (int i = 0; i < a.count; ++i)
			{
				const write& w = a.writes[i];
				const uint64_t k = reg_key(w.reg, w.key);
				const auto found = m_pending_index.find(k);
				if (found != m_pending_index.end())
					m_pending[found->second] = w;
				else
				{
					m_pending_index[k] = m_pending.size();
					m_pending.push_back(w);
				}
			}
			return true;
		}

		// The original runs in place of this kind's lane function for this observer: what it
		// writes into the observer's registers is not known here until the next sync
		void missed(int kind, uint32_t observer)
		{
			if (kind < 0 || kind >= max_kinds)
				return;
			for (uint32_t reg : m_kinds[kind].miss_regs)
				m_unknown.insert(reg_key(reg, observer));
			for (uint64_t k : m_kinds[kind].miss_keys)
				m_unknown.insert(k);
		}

		bool pending() const
		{
			return !m_pending.empty();
		}

		// Before the game's Lua state runs anything: each(write) puts one write into the scripts' table.
		// A key written several times arrives once, with the last value.
		template <typename F>
		void flush(F&& each)
		{
			// each() may run scripts that ask a lane: work on a copy
			std::vector<write> writes;
			writes.swap(m_pending);
			m_pending_index.clear();
			for (const write& w : writes)
			{
				const uint64_t k = reg_key(w.reg, w.key);
				if (w.has)
					m_regs[k] = w.value;
				else
					m_regs.erase(k);
				m_unknown.erase(k);
			}
			for (const write& w : writes)
				each(w);
		}

		// ---- keeper ----

		void start_keeper()
		{
			if (m_keeper.joinable())
				return;
			m_keeper_stop = false;
			m_keeper_wake = false;
			m_keeper = std::thread([this]() { keeper_loop(); });
		}

		// Owner, once a frame: lets the keeper look
		void tick()
		{
			if (!m_keeper.joinable())
				return;
			bool grown = false;
			for (int i = 0; i < m_count && !grown; ++i)
				grown = needs_collection(m_lanes[i]);
			if (!grown)
				return;
			{
				std::lock_guard<std::mutex> guard(m_keeper_lock);
				m_keeper_wake = true;
			}
			m_keeper_signal.notify_one();
		}

		// One round of the keeper's work; also callable without the thread (tests)
		void collect_idle()
		{
			for (int i = 0; i < m_count; ++i)
			{
				lane& l = m_lanes[i];
				if (!needs_collection(l))
					continue;
				bool expected = false;
				if (!l.taken.compare_exchange_strong(expected, true, std::memory_order_acquire))
					continue; // in use: next round
				if (l.state)
				{
					scope_guard guard(m_scope);
					lua_gc(l.state, LUA_GCCOLLECT, 0);
					// Collection stays switched off for the askers
					lua_gc(l.state, LUA_GCSTOP, 0);
					const int kb = lua_gc(l.state, LUA_GCCOUNT, 0);
					l.collected_kb.store(kb, std::memory_order_relaxed);
					l.memory_kb.store(kb, std::memory_order_relaxed);
					if (m_memory_limit_kb && kb > m_memory_limit_kb && !m_too_big.exchange(true) && m_log)
						m_log("! lua_lanes: a lane holds more memory than allowed after a full collection; lanes are off until the scripts are loaded again");
				}
				l.taken.store(false, std::memory_order_release);
			}
			m_keeper_runs.fetch_add(1, std::memory_order_relaxed);
		}

		uint64_t keeper_runs() const
		{
			return m_keeper_runs.load(std::memory_order_relaxed);
		}

		// ---- numbers for the log; any thread ----

		void totals(int kind, uint64_t& asked, uint64_t& hit, uint64_t& no_answer, uint64_t& off_or_busy) const
		{
			asked = hit = no_answer = off_or_busy = 0;
			if (kind < 0 || kind >= max_kinds)
				return;
			for (int i = 0; i < max_lanes; ++i)
			{
				const kind_counters& c = m_lanes[i].counters[kind];
				asked += c.asked.load(std::memory_order_relaxed);
				hit += c.hit.load(std::memory_order_relaxed);
				no_answer += c.no_answer.load(std::memory_order_relaxed);
				off_or_busy += c.off_or_busy.load(std::memory_order_relaxed);
			}
			asked += m_no_lane[kind].load(std::memory_order_relaxed);
			off_or_busy += m_no_lane[kind].load(std::memory_order_relaxed);
		}

		// Answers a lane gave that commit() could not use
		uint64_t refused(int kind) const
		{
			return (kind >= 0 && kind < max_kinds) ? m_refused[kind].load(std::memory_order_relaxed) : 0;
		}

		int memory_kb() const
		{
			int kb = 0;
			for (int i = 0; i < m_count; ++i)
				kb += m_lanes[i].memory_kb.load(std::memory_order_relaxed);
			return kb;
		}

	private:
		struct object_facts
		{
			double value[fact_slots];
			uint8_t set;

			object_facts() : set(0)
			{
				for (int i = 0; i < fact_slots; ++i)
					value[i] = 0.0;
			}
		};

		struct blob
		{
			std::string text;
			uint32_t version;

			blob() : version(0)
			{
			}
		};

		struct setup_arguments
		{
			lanes* self;
			lane* l;
		};

		struct scope_guard
		{
			scope_function m_scope;

			explicit scope_guard(scope_function scope) : m_scope(scope)
			{
				if (m_scope)
					m_scope(1);
			}

			void leave()
			{
				if (m_scope)
					m_scope(0);
				m_scope = nullptr;
			}

			~scope_guard()
			{
				leave();
			}
		};

		static std::string text_at(lua_State* L, int index)
		{
			const char* text = lua_tostring(L, index);
			return text ? text : "(an error that is not a text)";
		}

		static int traceback(lua_State* L)
		{
			const char* message = lua_tostring(L, 1);
			luaL_traceback(L, L, message ? message : "(an error that is not a text)", 1);
			return 1;
		}

		static void count_hook(lua_State* L, lua_Debug*)
		{
			luaL_error(L, "a lane function ran for %d instructions and was stopped", int(hook_count));
		}

		bool protected_call(lane& l, int arguments, int results, std::string& error)
		{
			lua_State* L = l.state;
			const int base = lua_gettop(L) - arguments;
			lua_rawgeti(L, LUA_REGISTRYINDEX, l.traceback_ref);
			lua_insert(L, base);
			lua_sethook(L, &count_hook, LUA_MASKCOUNT, hook_count);
			const int status = lua_pcall(L, arguments, results, base);
			lua_sethook(L, nullptr, 0, 0);
			lua_remove(L, base);
			if (!status)
				return false;
			error = text_at(L, -1);
			lua_pop(L, 1);
			return true;
		}

		static lane* lane_of(lua_State* L)
		{
			return static_cast<lane*>(lua_touserdata(L, lua_upvalueindex(1)));
		}

		// fact(id, slot) -> number, or nil when the scripts have not published it (the id is then asked for)
		static int api_fact(lua_State* L)
		{
			lane* l = lane_of(L);
			const uint32_t id = uint32_t(lua_tonumber(L, 1));
			const uint32_t slot = uint32_t(lua_tonumber(L, 2));
			const lanes* self = l->owner;
			const auto found = self->m_facts.find(id);
			if (slot < fact_slots && found != self->m_facts.end() && (found->second.set & (1u << slot)))
			{
				lua_pushnumber(L, found->second.value[slot]);
				return 1;
			}
			want(l, id);
			return 0;
		}

		static void want(lane* l, uint32_t id)
		{
			if (l->wanted.size() >= size_t(max_wanted))
				return;
			for (uint32_t have : l->wanted)
				if (have == id)
					return;
			l->wanted.push_back(id);
		}

		// want(id): the scripts shall publish this object's facts and registers
		static int api_want(lua_State* L)
		{
			want(lane_of(L), uint32_t(lua_tonumber(L, 1)));
			return 0;
		}

		// frame(slot) -> number or nil
		static int api_frame(lua_State* L)
		{
			const lanes* self = lane_of(L)->owner;
			const uint32_t slot = uint32_t(lua_tonumber(L, 1));
			if (slot >= frame_slots || !self->m_frame_has[slot])
				return 0;
			lua_pushnumber(L, self->m_frame[slot]);
			return 1;
		}

		// reg(reg, key) -> number; false when the scripts' table holds nothing there; nil when that is
		// not known at the moment (then the lane function has to give up)
		static int api_reg(lua_State* L)
		{
			lane* l = lane_of(L);
			const lanes* self = l->owner;
			const uint32_t reg = uint32_t(lua_tonumber(L, 1));
			const uint32_t key = uint32_t(lua_tonumber(L, 2));
			const call* c = l->current;
			const write* last = nullptr;
			if (c)
			{
				// Newest first: this call, the calls of the same row before it, what is committed and not flushed
				for (int i = c->out->count - 1; i >= 0 && !last; --i)
					if (c->out->writes[i].reg == reg && c->out->writes[i].key == key)
						last = &c->out->writes[i];
				if (!last && c->row)
					for (size_t i = c->row->writes.size(); i-- > 0 && !last;)
						if (c->row->writes[i].reg == reg && c->row->writes[i].key == key)
							last = &c->row->writes[i];
			}
			const uint64_t k = reg_key(reg, key);
			if (!last)
			{
				const auto found = self->m_pending_index.find(k);
				if (found != self->m_pending_index.end())
					last = &self->m_pending[found->second];
			}
			if (last)
			{
				if (last->has)
					lua_pushnumber(L, last->value);
				else
					lua_pushboolean(L, 0);
				return 1;
			}
			if (self->m_unknown.count(k))
				return 0;
			const auto found = self->m_regs.find(k);
			if (found != self->m_regs.end())
				lua_pushnumber(L, found->second);
			else
				lua_pushboolean(L, 0);
			return 1;
		}

		// write(reg, key, number or nil) -> true; false when the answer has no room left (give up then)
		static int api_write(lua_State* L)
		{
			lane* l = lane_of(L);
			const call* c = l->current;
			if (!c || c->out->count >= max_writes)
			{
				lua_pushboolean(L, 0);
				return 1;
			}
			write w;
			w.reg = uint32_t(lua_tonumber(L, 1));
			w.key = uint32_t(lua_tonumber(L, 2));
			w.has = lua_type(L, 3) == LUA_TNUMBER;
			w.value = w.has ? lua_tonumber(L, 3) : 0.0;
			c->out->writes[c->out->count++] = w;
			if (c->row)
				c->row->writes.push_back(w);
			lua_pushboolean(L, 1);
			return 1;
		}

		// add_reg(reg, key): the answer is the returned number plus what the scripts' table holds there
		// when the answer is committed (a variable that other calls of the same function overwrite)
		static int api_add_reg(lua_State* L)
		{
			const call* c = lane_of(L)->current;
			if (c)
			{
				c->out->add = true;
				c->out->add_reg = uint32_t(lua_tonumber(L, 1));
				c->out->add_key = uint32_t(lua_tonumber(L, 2));
			}
			return 0;
		}

		// blob(index) -> text, version; nothing when there is none
		static int api_blob(lua_State* L)
		{
			const lanes* self = lane_of(L)->owner;
			const uint32_t index = uint32_t(lua_tonumber(L, 1));
			if (index >= self->m_blobs.size() || !self->m_blobs[index].version)
				return 0;
			lua_pushlstring(L, self->m_blobs[index].text.data(), self->m_blobs[index].text.size());
			lua_pushnumber(L, self->m_blobs[index].version);
			return 2;
		}

		static int api_log(lua_State* L)
		{
			const lanes* self = lane_of(L)->owner;
			const char* text = lua_tostring(L, 1);
			if (self->m_log && text)
				self->m_log((std::string("* [lua lane] ") + text).c_str());
			return 0;
		}

		static void add_function(lua_State* L, lane* l, const char* name, lua_CFunction function)
		{
			lua_pushlightuserdata(L, l);
			lua_pushcclosure(L, function, 1);
			lua_setfield(L, -2, name);
		}

		static int setup(lua_State* L)
		{
			setup_arguments* arguments = static_cast<setup_arguments*>(lua_touserdata(L, 1));
			lanes* self = arguments->self;
			lane* l = arguments->l;
			// No io, os, package, debug: a lane reaches nothing but what it is given
			static const luaL_Reg libraries[] = {
				{"", luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string},
				{LUA_MATHLIBNAME, luaopen_math}, {LUA_BITLIBNAME, luaopen_bit}, {LUA_JITLIBNAME, luaopen_jit}, {nullptr, nullptr}
			};
			for (const luaL_Reg* library = libraries; library->func; ++library)
			{
				lua_pushcfunction(L, library->func);
				lua_pushstring(L, library->name);
				lua_call(L, 1, 0);
			}
			// The same answer on every thread and in every run: no compiled code
			luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
			// Files and chunks are given by the engine only
			static const char* const removed[] = {"dofile", "loadfile", "load", "jit", nullptr};
			for (const char* const* name = removed; *name; ++name)
			{
				lua_pushnil(L);
				lua_setglobal(L, *name);
			}
			// The keeper collects, on its own thread, while nobody is in the lane
			lua_gc(L, LUA_GCSTOP, 0);

			lua_pushcfunction(L, &traceback);
			l->traceback_ref = luaL_ref(L, LUA_REGISTRYINDEX);

			lua_newtable(L);
			add_function(L, l, "fact", &api_fact);
			add_function(L, l, "want", &api_want);
			add_function(L, l, "frame", &api_frame);
			add_function(L, l, "reg", &api_reg);
			add_function(L, l, "write", &api_write);
			add_function(L, l, "add_reg", &api_add_reg);
			add_function(L, l, "blob", &api_blob);
			add_function(L, l, "log", &api_log);
			for (const luaL_Reg* accessor = self->m_accessors; accessor && accessor->name; ++accessor)
				add_function(L, l, accessor->name, accessor->func);
			self->m_api_ref[l - self->m_lanes] = luaL_ref(L, LUA_REGISTRYINDEX);
			return 0;
		}

		// A free lane: the one this thread had last, or the next free one. Nobody waits for a lane.
		lane* take_any()
		{
			static thread_local int last = 0;
			const int count = m_count;
			for (int step = 0; step < count; ++step)
			{
				const int index = (last + step) % count;
				lane& l = m_lanes[index];
				bool expected = false;
				if (!l.taken.load(std::memory_order_relaxed) &&
					l.taken.compare_exchange_strong(expected, true, std::memory_order_acquire))
				{
					last = index;
					if (l.state)
						return &l;
					l.taken.store(false, std::memory_order_release);
				}
			}
			return nullptr;
		}

		void take(lane& l)
		{
			bool expected = false;
			while (!l.taken.compare_exchange_weak(expected, true, std::memory_order_acquire))
			{
				expected = false;
				std::this_thread::yield();
			}
		}

		void release(lane& l)
		{
			l.taken.store(false, std::memory_order_release);
		}

		bool needs_collection(const lane& l) const
		{
			// A quarter of a megabyte of new garbage is worth a look
			return l.memory_kb.load(std::memory_order_relaxed) > l.collected_kb.load(std::memory_order_relaxed) + 256;
		}

		void keeper_loop()
		{
			for (;;)
			{
				{
					std::unique_lock<std::mutex> guard(m_keeper_lock);
					m_keeper_signal.wait(guard, [this]() { return m_keeper_wake || m_keeper_stop; });
					if (m_keeper_stop)
						return;
					m_keeper_wake = false;
				}
				collect_idle();
			}
		}

		void stop_keeper()
		{
			if (!m_keeper.joinable())
				return;
			{
				std::lock_guard<std::mutex> guard(m_keeper_lock);
				m_keeper_stop = true;
			}
			m_keeper_signal.notify_one();
			m_keeper.join();
		}

		lane m_lanes[max_lanes];
		int m_api_ref[max_lanes];
		int m_count;
		kind_data m_kinds[max_kinds];
		std::atomic<uint64_t> m_no_lane[max_kinds] = {};
		std::atomic<uint64_t> m_refused[max_kinds] = {};
		log_function m_log;
		scope_function m_scope;
		const luaL_Reg* m_accessors;
		int m_memory_limit_kb;

		// Written by the owner while nobody asks, read by the askers
		std::unordered_map<uint32_t, object_facts> m_facts;
		double m_frame[frame_slots];
		bool m_frame_has[frame_slots];
		std::unordered_map<uint64_t, double> m_regs;
		std::unordered_set<uint64_t> m_unknown;
		uint32_t m_epoch = 0;
		std::vector<write> m_pending;
		std::unordered_map<uint64_t, size_t> m_pending_index;
		std::vector<blob> m_blobs;

		std::thread m_keeper;
		std::mutex m_keeper_lock;
		std::condition_variable m_keeper_signal;
		bool m_keeper_stop, m_keeper_wake;
		std::atomic<uint64_t> m_keeper_runs;
		std::atomic<bool> m_too_big;
	};
}
