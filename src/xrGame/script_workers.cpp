#include "pch_script.h"
#include "script_workers.h"
#include "enemy_answer_zones.h"
#include "evaluator_answers.h"
#include "visible_rules.h"
#include "script_workers_lanes.h"
#include "script_workers_core.h"
#include "script_worker_state.h"
#include "script_workers_auto.h"
#include "npc_snapshot.h"
#include "ai_compare.h"
#include "ai_counters.h"
#include "GameObject.h"
#include "Actor.h"
#include "script_game_object.h"
#include "ai_space.h"
#include "script_engine.h"
#include "../xrEngine/device.h"
#include "../xrCore/FS.h"
#include "../xrCore/LocatorAPI.h"
#include <mutex>
#include <unordered_map>

extern "C" void XR_WORKER_THREAD(int on);
extern "C" int XR_WORKER_ARENA_KB(int* used_kb);

namespace script_workers
{
	int setting = 0;
	int actor_pairs = 0;
	int max_age_enemy_ms = 200;
	int max_age_script_ms = 50;
	int use_jit = 1;
	int mem_mb = 3;

	// Everything a worker thread touches. Never destroyed: a thread whose function does not return is
	// left behind and may still be in here while the game's static objects go at exit.
	struct thread_data
	{
		script_answers::boards boards;
		worker_pool<worker_state> pool;
		worker_state thread_states[max_threads]; // one per worker thread, for functions without memory
		worker_state shard_states[shard_count]; // for functions with memory: an observer is always in the same one
	};
	static thread_data& threads_own = *new thread_data();
	static script_answers::boards& the_boards = threads_own.boards;
	static worker_pool<worker_state>& pool = threads_own.pool;
	// Pointers, not references to arrays: MSVC 14.5x took the address of threads_own itself for those and
	// close_states() closed garbage at start
	static worker_state* const thread_states = threads_own.thread_states;
	static worker_state* const shard_states = threads_own.shard_states;
	static const u32 stuck_ms = 2000; // a call that takes this long is taken for one that never returns
	static std::atomic<bool> closing(false); // the game exits: threads left behind write no more to the log
	static bool kind_stateful[max_kinds];
	static bool any_stateful = false;
	static bool loaded = false; // worker files are in the states
	static bool failed = false; // could not start; said so once, tries again after the next script reload
	static bool broken = false; // a worker thread never came back: off for the rest of the session
	static int kind_count = 0;
	static u32 kind_max_age[max_kinds];
	static bool kind_file_age[max_kinds]; // the worker file gives the maximum age itself, not the console variable
	static int enemy_kind = -1;

	// For the miss rate: questions an answer could have served, and those it did not
	static std::atomic<u64> asked(0), missed(0);

	// lua_workers auto
	static auto_threads auto_rule;
	static u32 auto_time_ms = 0;
	static u64 auto_asked = 0, auto_missed = 0, auto_busy_us = 0;

	// Once a second: one thread more or less, from what that second showed
	static int auto_thread_count()
	{
		const u32 now = Device.dwTimeContinual; // real time: the threads' work is measured in it too
		const u64 asked_now = asked.load(std::memory_order_relaxed);
		const u64 missed_now = missed.load(std::memory_order_relaxed);
		const u64 busy_now = pool.counters.busy_us.load(std::memory_order_relaxed);
		const u32 elapsed_ms = now - auto_time_ms;
		if (auto_time_ms && elapsed_ms < 1000)
			return auto_rule.threads();

		// The first time, and after a pause of any kind, there is no second to judge
		if (auto_time_ms && elapsed_ms < 3000 && asked_now >= auto_asked && busy_now >= auto_busy_us)
		{
			const u64 questions = asked_now - auto_asked;
			const double miss_rate = questions ? double(missed_now - auto_missed) / double(questions) : 0.0;
			const double busy_share = double(busy_now - auto_busy_us) / (double(elapsed_ms) * 1000.0 * auto_rule.threads());
			const int before = auto_rule.threads();
			const int after = auto_rule.step(miss_rate, busy_share, int(CPU::ID.n_threads));
			if (after != before)
				Msg("* lua_workers auto: %d -> %d threads (%.0f%% of the questions without an answer, threads %.0f%% busy)",
				    before, after, miss_rate * 100.0, busy_share * 100.0);
		}
		auto_time_ms = now ? now : 1;
		auto_asked = asked_now;
		auto_missed = missed_now;
		auto_busy_us = busy_now;
		return auto_rule.threads();
	}

	// Facts from the game's scripts. Written by scripts (main or game thread, never both at
	// once), read by the snapshot builder between them; the lock is for the rule, not for a known race
	struct facts
	{
		u32 spawn_serial;
		u16 set;
		float value[16];
	};
	static std::mutex facts_lock;
	static std::unordered_map<u32, facts> object_facts;
	static float frame_facts[16];

	// The game's finish functions, by kind. They belong to the game's Lua state.
	struct finish_function
	{
		::luabind::functor<bool> function;
		bool pure;

		finish_function(const ::luabind::functor<bool>& f, bool p) : function(f), pure(p)
		{
		}
	};
	static finish_function* finish[max_kinds];

	script_answers::boards& boards()
	{
		return the_boards;
	}

	static void log_line(const char* text)
	{
		if (!closing.load(std::memory_order_relaxed))
			Msg("%s", text);
	}

	static void worker_print(const char* text)
	{
		if (!closing.load(std::memory_order_relaxed))
			Msg("* [lua worker] %s", text);
	}

	bool running()
	{
		return setting != 0 && loaded && !broken;
	}

	bool kind_loaded(int kind)
	{
		return running() && kind >= 0 && kind < max_kinds && pool.kinds[kind].used &&
			!pool.kinds[kind].off.load(std::memory_order_relaxed);
	}

	static bool with_actor(const CGameObject* observer, const CGameObject* target)
	{
		return smart_cast<const CActor*>(observer) || smart_cast<const CActor*>(target);
	}

	bool answer(int kind, const CGameObject* observer, const CGameObject* target, u32 max_age_ms, float& value, u32& age_ms)
	{
		const script_answers::board* board = the_boards.get(kind);
		if (!board || !observer || !target)
			return false;

		script_answers::answer found;
		if (!board->read(script_answers::make_key(observer->ID(), target->ID()), the_boards.generation(), found))
			return false;
		const u32 now = Device.dwTimeGlobal;
		if (!script_answers::usable(found, now, max_age_ms, observer->spawn_time(), target->spawn_time()))
			return false;

		value = found.value;
		age_ms = now - found.time_ms;
		return true;
	}

	bool script_answer(const char* kind_name, const CGameObject* observer, const CGameObject* target, u32 max_age_ms, float& value, u32& age_ms)
	{
		const int kind = the_boards.find(kind_name);
		if (!kind_loaded(kind) || !observer || !target)
			return false;
		if (!actor_pairs && with_actor(observer, target))
			return false;

		asked.fetch_add(1, std::memory_order_relaxed);
		// A function with memory: the last answer of any age rather than the original, which would go on
		// from its own memory, not from the worker's; script_answers::usable ends that after 30 s.
		if (kind_stateful[kind])
			max_age_ms = 0x7fffffff;
		else if (!max_age_ms)
			max_age_ms = kind_max_age[kind];
		if (answer(kind, observer, target, max_age_ms, value, age_ms))
			return true;
		missed.fetch_add(1, std::memory_order_relaxed);
		return false;
	}

	bool enemy_answer(const CGameObject* observer, const CGameObject* target, bool& result)
	{
		if (!kind_loaded(enemy_kind))
			return false;
		if (!actor_pairs && with_actor(observer, target))
			return false;

		asked.fetch_add(1, std::memory_order_relaxed);
		float value = 0.f;
		u32 age = 0;
		if (!answer(enemy_kind, observer, target, kind_stateful[enemy_kind] ? 0x7fffffff : kind_max_age[enemy_kind], value, age))
		{
			missed.fetch_add(1, std::memory_order_relaxed);
			return false;
		}

		result = (value != 0.f);
		// What the original did besides deciding (callbacks to other mods) stays on the game's state
		if (finish[enemy_kind])
		{
			const bool final_verdict = finish[enemy_kind]->function(observer->lua_game_object(), target->lua_game_object(), result);
			result = final_verdict;
		}
		return true;
	}

	void compare_enemy(const CGameObject* observer, const CGameObject* target, bool script_result)
	{
		if (!kind_loaded(enemy_kind))
			return; // no worker function for it: nothing to compare with
		if (!actor_pairs && with_actor(observer, target))
			return; // these would not use an answer either

		float value = 0.f;
		u32 age = 0;
		const bool has = answer(enemy_kind, observer, target, kind_max_age[enemy_kind], value, age);
		// A finish function that fires callbacks must not run a second time: then the
		// worker's own value is compared, which is only right when finish changes nothing
		if (has && finish[enemy_kind] && finish[enemy_kind]->pure)
		{
			const bool final_verdict = finish[enemy_kind]->function(observer->lua_game_object(), target->lua_game_object(), value != 0.f);
			value = final_verdict ? 1.f : 0.f;
		}
		const float old_value = script_result ? 1.f : 0.f;
		ai_compare::add(ai_compare::kind_enemy, nullptr, observer, target, old_value, value, has,
		                !has || ai_compare::same(ai_compare::kind_enemy, old_value, value), age,
		                observer->Position().distance_to(target->Position()), 0, 0);
	}

	void set_finish(const char* kind_name, const ::luabind::functor<bool>& function, bool pure)
	{
		// The kind may be named before its worker file is loaded
		const int kind = the_boards.add(kind_name);
		if (kind < 0)
		{
			Msg("! lua_workers.finish: too many kinds, [%s] ignored", kind_name);
			return;
		}
		xr_delete(finish[kind]);
		finish[kind] = xr_new<finish_function>(function, pure);
	}

	// ---- facts from scripts ----

	void publish(u32 id, u32 spawn_serial, u32 slot, float value)
	{
		if (slot >= 16)
			return;
		std::lock_guard<std::mutex> guard(facts_lock);
		facts& f = object_facts[id];
		if (f.spawn_serial != spawn_serial)
		{
			// The id has a new owner: the old one's facts are not this one's
			memset(&f, 0, sizeof(f));
			f.spawn_serial = spawn_serial;
		}
		f.value[slot] = value;
		f.set |= u16(1u << slot);
	}

	void publish_frame(u32 slot, float value)
	{
		if (slot >= 16)
			return;
		std::lock_guard<std::mutex> guard(facts_lock);
		frame_facts[slot] = value;
	}

	void fill_facts(npc_row* rows, size_t count)
	{
		std::lock_guard<std::mutex> guard(facts_lock);
		if (object_facts.empty())
			return;
		for (size_t i = 0; i < count; ++i)
		{
			npc_row& row = rows[i];
			const auto found = object_facts.find(row.id);
			if (found == object_facts.end())
				continue;
			if (found->second.spawn_serial != row.spawn_serial)
			{
				object_facts.erase(found);
				continue;
			}
			row.script_set = found->second.set;
			memcpy(row.script, found->second.value, sizeof(row.script));
		}
	}

	void fill_frame_facts(npc_frame_head& head)
	{
		std::lock_guard<std::mutex> guard(facts_lock);
		memcpy(head.script, frame_facts, sizeof(head.script));
	}

	// ---- states and files ----

	// The states' memory is in the worker arena only when the thread that fills it says so
	struct arena_scope
	{
		arena_scope() { XR_WORKER_THREAD(1); }
		~arena_scope() { XR_WORKER_THREAD(0); }
	};

	static void close_states()
	{
		arena_scope arena;
		for (int i = 0; i < max_threads; ++i)
		{
			pool.set_state(i, nullptr);
			thread_states[i].close();
		}
		for (int i = 0; i < shard_count; ++i)
		{
			pool.set_shard_state(i, nullptr);
			shard_states[i].close();
		}
		for (int k = 0; k < max_kinds; ++k)
		{
			pool.kinds[k].used = false;
			kind_stateful[k] = false;
		}
		any_stateful = false;
		kind_count = 0;
		enemy_kind = -1;
		loaded = false;
	}

	static u32 console_max_age(int kind)
	{
		return u32((kind == enemy_kind) ? max_age_enemy_ms : max_age_script_ms);
	}

	// Only while the threads are parked
	static bool load()
	{
		if (!XR_WORKER_ARENA_KB(nullptr))
		{
			Msg("! lua_workers: no memory below 2 GB could be reserved for script workers at start; they stay off");
			return false;
		}

		// As MainMenu.cpp lists ui\textures_descr: names come back with the folder in front
		FS_FileSet files;
		FS.file_list(files, "$game_data$", FS_ListFiles, "scripts_worker\\*.lua");
		if (files.empty())
		{
			Msg("* lua_workers: no worker files (gamedata\\scripts_worker\\*.lua), nothing to do");
			return false;
		}

		arena_scope arena;
		std::string error;
		for (int i = 0; i < max_threads + shard_count; ++i)
		{
			worker_state& state = (i < max_threads) ? thread_states[i] : shard_states[i - max_threads];
			if (!state.create(!!use_jit, 128, 10000000, &worker_print, error))
			{
				Msg("! lua_workers: cannot make a worker state: %s", error.c_str());
				return false;
			}
		}

		for (const FS_File& file : files)
		{
			// The mask's star also takes folders below: only files of the folder itself are worker files
			if (file.name.find('\\', xr_strlen("scripts_worker\\")) != xr_string::npos)
				continue;
			IReader* reader = FS.r_open("$game_data$", file.name.c_str());
			if (!reader)
				continue;

			const char* text = (const char*)reader->pointer();
			const size_t size = size_t(reader->length());
			kind_info info;
			int kind = -1;
			bool ok;
			{
				// A state of its own tells the kind's name; the file is then loaded under that kind's number everywhere
				worker_state probe;
				ok = probe.create(false, 0, 10000000, &worker_print, error) &&
					probe.load(0, file.name.c_str(), text, size, info, error);
			}
			if (ok)
			{
				kind = the_boards.add(info.name.c_str());
				if (kind < 0)
				{
					error = "too many kinds, or the kind's name is longer than 31 characters";
					ok = false;
				}
				else if (pool.kinds[kind].used)
				{
					error = "a file loaded before it already answers kind [" + info.name + "]";
					ok = false;
				}
			}
			// A function without memory is in every thread's state, one with memory in every shard
			for (int i = 0; i < (info.stateful ? shard_count : max_threads) && ok; ++i)
			{
				kind_info here;
				worker_state& state = info.stateful ? shard_states[i] : thread_states[i];
				ok = state.load(kind, file.name.c_str(), text, size, here, error);
			}
			FS.r_close(reader);

			if (!ok)
			{
				Msg("! lua_workers: %s not used: %s", file.name.c_str(), error.c_str());
				continue;
			}

			pool_kind& slot = pool.kinds[kind];
			slot.list = info.list;
			slot.stateful = info.stateful;
			slot.board = the_boards.get(kind);
			slot.errors.store(0);
			slot.off.store(false);
			slot.used = true;
			kind_stateful[kind] = info.stateful;
			any_stateful |= info.stateful;
			if (info.name == "enemy")
				enemy_kind = kind;
			kind_file_age[kind] = info.max_age_ms >= 1.0;
			kind_max_age[kind] = kind_file_age[kind] ? u32(info.max_age_ms) : console_max_age(kind);
			++kind_count;
			Msg("* lua_workers: %s answers kind [%s] (version %g, %s pairs, %s, answers usable for %u ms)", file.name.c_str(),
			    info.name.c_str(), info.version, info.list == npc_frame_space::list_vision ? "vision" : "enemy",
			    info.stateful ? "with memory" : "without memory", kind_max_age[kind]);
		}

		if (!kind_count)
			return false;

		for (int i = 0; i < max_threads; ++i)
			pool.set_state(i, &thread_states[i]);
		for (int i = 0; i < shard_count; ++i)
			pool.set_shard_state(i, &shard_states[i]);
		return true;
	}

	// A worker function that never returns. Its thread and state are left alone for good;
	// nothing it holds points into the engine.
	static void give_up()
	{
		broken = true;
		pool.park(0); // the other threads sleep from now on
		npc_snapshot::wanted_by_workers = npc_snapshot::worker_wish();
		Msg("! lua_workers: a worker function did not return within %u s; script workers are off until the game is restarted", stuck_ms / 1000);
	}

	static bool park()
	{
		if (broken)
			return false;
		if (pool.park(stuck_ms))
			return true;
		give_up();
		return false;
	}

	static void on_thread(int index)
	{
		XR_WORKER_THREAD(1);
		// Never in the way of rendering or the game's own threads
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		string64 name;
		xr_sprintf(name, "Lua worker %d", index);
		thread_name(name);
	}

	void on_frame_moved()
	{
		lanes::on_frame_moved();
		if (broken)
			return;
		// Found here, without waiting, so that a level change, a load or the exit does not have to wait for it
		if (loaded && pool.stuck(Device.dwTimeDelta, stuck_ms))
		{
			give_up();
			return;
		}

		if (!setting)
		{
			if (loaded || pool.threads())
			{
				// Switched off: the answers on the board age out by themselves
				if (park())
				{
					close_states();
					pool.set_threads(0);
				}
				npc_snapshot::wanted_by_workers = npc_snapshot::worker_wish();
			}
			failed = false;
			return;
		}

		if (!loaded)
		{
			if (failed)
				return;
			if (!park())
				return;
			pool.set_hooks(&on_thread, &log_line);
			loaded = load();
			if (!loaded)
			{
				close_states();
				failed = true;
				return;
			}
		}

		// Answers follow the console variables at once. The snapshot is built for the kinds that work,
		// and only with what they ask for.
		npc_snapshot::worker_wish wish;
		wish.with_actor = !!actor_pairs;
		for (int k = 0; k < max_kinds; ++k)
		{
			pool_kind& kind = pool.kinds[k];
			if (!kind.used)
				continue;
			kind.with_actor = !!actor_pairs;
			if (!kind_file_age[k])
				kind_max_age[k] = console_max_age(k);
			// Worked out again when half its time is over, so that NPCs never have to wait for it
			const u32 refresh = kind_max_age[k] / 2;
			kind.refresh_ms = refresh;
			if (kind.off.load(std::memory_order_relaxed))
				continue;
			// A pair an NPC has only just got is seen by the workers after a quarter of the maximum age at the latest
			const u32 interval = _max(refresh / 2, u32(1));
			uint32_t& wanted = wish.interval_ms[kind.list];
			wanted = wanted ? _min(wanted, interval) : interval;
		}
		npc_snapshot::wanted_by_workers = wish;
		pool.memory_limit_kb.store(state_limit_kb(mem_mb, XR_WORKER_ARENA_KB(nullptr)), std::memory_order_relaxed);
		pool.set_threads(setting < 0 ? auto_thread_count() : setting);

		std::shared_ptr<const npc_frame> frame = npc_snapshot::current();
		if (wish.any() && frame && frame->head.frame == Device.dwFrame)
		{
			ai_counters::scope counter(ai_counters::workers_post);
			pool.post(frame, the_boards.generation());
		}
	}

	void on_level_unload()
	{
		lanes::on_level_unload();
		// What the functions with memory remember belongs to the level that ends: the states
		// are made again with the first frame of the next one
		if (park())
			close_states();
		the_boards.next_generation();
		std::lock_guard<std::mutex> guard(facts_lock);
		object_facts.clear();
		memset(frame_facts, 0, sizeof(frame_facts));
	}

	void before_script_reload()
	{
		enemy_zones::scripts_closing();
		evaluator_answers::scripts_closing();
		visible_rules::scripts_closing();
		lanes::before_script_reload();
		for (int k = 0; k < max_kinds; ++k)
			xr_delete(finish[k]);
	}

	void on_script_reload()
	{
		lanes::on_script_reload();
		if (park())
			close_states();
		failed = false;
		the_boards.next_generation();
		std::lock_guard<std::mutex> guard(facts_lock);
		object_facts.clear();
		memset(frame_facts, 0, sizeof(frame_facts));
	}

	void shutdown()
	{
		lanes::shutdown();
		before_script_reload();
		closing.store(true);
		if (broken)
			return;
		if (!pool.stop(stuck_ms))
		{
			broken = true;
			return;
		}
		close_states();
	}

	void dump()
	{
		lanes::dump();
		int used_kb = 0;
		const int arena_kb = XR_WORKER_ARENA_KB(&used_kb);
		Msg("* lua_workers %s: %s, %d threads, %d kinds, worker arena %d of %d KB used",
		    setting < 0 ? "auto" : (setting ? "on" : "off"),
		    broken ? "broken" : (loaded ? "running" : "not loaded"), pool.threads(), kind_count, used_kb, arena_kb);
		Msg("*   frames posted %llu, overtaken %llu, observers %llu, pairs judged %llu, answers written %llu, busy %llu ms",
		    pool.counters.frames_posted.load(), pool.counters.frames_overtaken.load(), pool.counters.observers.load(),
		    pool.counters.judged.load(), pool.counters.written.load(), pool.counters.busy_us.load() / 1000);
		Msg("*   questions %llu, of them without a usable answer %llu", asked.load(), missed.load());
		if (any_stateful)
		{
			// How evenly the observers of functions with memory spread: a shard is serial
			Msg("*   shards: %llu %llu %llu %llu %llu %llu %llu %llu observers, %llu objects forgotten",
			    pool.counters.shard_observers[0].load(), pool.counters.shard_observers[1].load(),
			    pool.counters.shard_observers[2].load(), pool.counters.shard_observers[3].load(),
			    pool.counters.shard_observers[4].load(), pool.counters.shard_observers[5].load(),
			    pool.counters.shard_observers[6].load(), pool.counters.shard_observers[7].load(),
			    pool.counters.forgotten.load());
		}
		for (int k = 0; k < max_kinds; ++k)
		{
			const pool_kind& kind = pool.kinds[k];
			if (!kind.used)
				continue;
			Msg("*   kind [%s]: usable %u ms, errors %d%s, answers lost to a full board %llu%s", the_boards.name(k),
			    kind_max_age[k], kind.errors.load(), kind.off.load() ? " (off)" : "", kind.board->dropped(),
			    finish[k] ? ", has a finish function" : "");
		}
	}
}
