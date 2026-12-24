#pragma once
// The threads of the script workers and how a frame's pairs are shared out
// among them. Knows nothing of Lua or the engine: "State" is whatever can judge
// a run of pairs (script_worker_state.h in the game, a stand-in in
// tests/script_workers).
//
// A State needs:
//   bool run(int slot, const npc_frame&, int list, const uint32_t* indices, uint32_t count, out_cell*, std::string& error);
//   bool forget(int slot, uint16_t id, std::string& error);
//   int memory_kb() const;
//   void collect(bool everything);
#include "npc_frame.h"
#include "script_answers.h"
#include "script_worker_state.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace script_workers
{
	enum { max_threads = 8, max_kinds = script_answers::boards::max_kinds, run_size = 128 };

	// One kind of question as the pool sees it
	struct pool_kind
	{
		bool used;
		int list; // which pair list of the frame
		bool stateful;
		std::atomic<bool> with_actor; // set while the threads run; pairs with the player are worked out too
		std::atomic<uint32_t> refresh_ms; // set while the threads run; an answer younger than this is not worked out again
		script_answers::board* board;
		std::atomic<int> errors;
		std::atomic<bool> off; // too many errors: until the scripts are loaded again
		std::atomic<int64_t> last_error_log_ms;

		pool_kind() : used(false), list(0), stateful(false), with_actor(false), refresh_ms(0), board(nullptr),
		              errors(0), off(false), last_error_log_ms(-1000000)
		{
		}
	};

	struct pool_counters
	{
		std::atomic<uint64_t> busy_us; // time threads spent working
		std::atomic<uint64_t> observers; // chunks done
		std::atomic<uint64_t> judged; // pairs given to a judge
		std::atomic<uint64_t> written; // answers put on a board
		std::atomic<uint64_t> frames_posted, frames_overtaken; // overtaken: a newer frame came before the old one was done

		pool_counters() : busy_us(0), observers(0), judged(0), written(0), frames_posted(0), frames_overtaken(0)
		{
		}
	};

	template <typename State>
	class worker_pool
	{
	public:
		typedef std::function<void(int thread_index)> thread_hook; // runs first on every new worker thread
		typedef std::function<void(const char* text)> log_hook;

		worker_pool() : m_serial(0), m_active(0), m_parked(true), m_stop(false), m_broken(false), m_busy(0), m_newest(0)
		{
			for (int i = 0; i < max_threads; ++i)
			{
				m_states[i] = nullptr;
				m_done[i] = 0;
			}
		}

		~worker_pool()
		{
			stop();
		}

		pool_kind kinds[max_kinds];
		pool_counters counters;

		void set_hooks(thread_hook on_thread, log_hook log)
		{
			m_on_thread = on_thread;
			m_log = log;
		}

		// The private state of thread "index". Only while parked or before the first post.
		void set_state(int index, State* state)
		{
			std::lock_guard<std::mutex> guard(m_lock);
			m_states[index] = state;
		}

		// How many threads take work. Threads are started when first needed and
		// stay until stop(); the ones above the count sleep.
		void set_threads(int count)
		{
			if (count < 0)
				count = 0;
			if (count > max_threads)
				count = max_threads;
			std::lock_guard<std::mutex> guard(m_lock);
			if (m_broken)
				return;
			while (int(m_threads.size()) < count)
			{
				const int index = int(m_threads.size());
				m_threads.emplace_back([this, index] { thread_body(index); });
			}
			m_active = count;
			m_wake.notify_all();
		}

		int threads() const
		{
			return m_active;
		}

		// A new frame to work on. The threads leave the old one after the observer they are at.
		void post(std::shared_ptr<const npc_frame> frame, uint32_t generation)
		{
			std::shared_ptr<job> next = std::make_shared<job>();
			next->frame = std::move(frame);
			next->generation = generation;
			{
				std::lock_guard<std::mutex> guard(m_lock);
				if (m_broken)
					return;
				if (m_job && m_job->next_observer.load(std::memory_order_relaxed) < m_job->frame->rows.size())
					counters.frames_overtaken.fetch_add(1, std::memory_order_relaxed);
				next->serial = ++m_serial;
				m_newest.store(next->serial, std::memory_order_release);
				m_job.swap(next);
				m_parked.store(false, std::memory_order_release);
			}
			counters.frames_posted.fetch_add(1, std::memory_order_relaxed);
			m_wake.notify_all();
			// "next" now holds the old job: released here, outside the lock
		}

		// True after a thread had to be left behind: the pool takes no work any more
		bool broken()
		{
			std::lock_guard<std::mutex> guard(m_lock);
			return m_broken;
		}

		// Returns when no thread is inside a state any more and none will enter
		// one before the next post. False: a thread did not come back in time
		// (a worker function that never returns); nothing may be closed then.
		bool park(uint32_t timeout_ms)
		{
			std::unique_lock<std::mutex> guard(m_lock);
			m_parked.store(true, std::memory_order_release);
			m_job.reset();
			return m_idle.wait_for(guard, std::chrono::milliseconds(timeout_ms), [this] { return m_busy == 0; });
		}

		// For tests and for a dump: waits until the posted frame is worked through
		bool wait_finished(uint32_t timeout_ms)
		{
			std::unique_lock<std::mutex> guard(m_lock);
			return m_idle.wait_for(guard, std::chrono::milliseconds(timeout_ms), [this]
			{
				return m_busy == 0 && (!m_job || m_job->next_observer.load(std::memory_order_relaxed) >= m_job->frame->rows.size());
			});
		}

		// Ends the threads. False as for park(); the threads are then left behind.
		bool stop(uint32_t timeout_ms = 5000)
		{
			const bool parked = park(timeout_ms);
			{
				std::lock_guard<std::mutex> guard(m_lock);
				m_stop = true;
			}
			m_wake.notify_all();
			for (std::thread& thread : m_threads)
			{
				if (parked)
					thread.join();
				else
					thread.detach();
			}
			m_threads.clear();
			std::lock_guard<std::mutex> guard(m_lock);
			m_active = 0;
			// A thread left behind must find "stop" whenever it comes back, so the pool stays unusable
			if (parked)
				m_stop = false;
			else
				m_broken = true;
			return parked;
		}

	private:
		struct job
		{
			std::shared_ptr<const npc_frame> frame;
			uint32_t generation;
			uint64_t serial;
			std::atomic<uint32_t> next_observer; // the one counter all threads take their chunks from

			job() : generation(0), serial(0), next_observer(0)
			{
			}
		};

		bool superseded(const job& j) const
		{
			return m_parked.load(std::memory_order_acquire) || m_newest.load(std::memory_order_acquire) != j.serial;
		}

		void thread_body(int index)
		{
			if (m_on_thread)
				m_on_thread(index);

			std::unique_lock<std::mutex> guard(m_lock);
			for (;;)
			{
				bool waited = false;
				while (!m_stop && !(index < m_active && !m_parked.load(std::memory_order_relaxed) && m_job && m_job->serial != m_done[index]))
				{
					if (!waited && m_states[index])
					{
						// Nothing to do: the time for a full clean-up of this thread's own state
						waited = true;
						++m_busy;
						guard.unlock();
						m_states[index]->collect(true);
						guard.lock();
						if (--m_busy == 0)
							m_idle.notify_all();
						continue;
					}
					m_wake.wait(guard);
				}
				if (m_stop)
					return;

				std::shared_ptr<job> mine = m_job;
				++m_busy;
				guard.unlock();

				const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
				work(index, *mine);
				counters.busy_us.fetch_add(uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
					std::chrono::steady_clock::now() - start).count()), std::memory_order_relaxed);
				mine.reset();

				guard.lock();
				m_done[index] = m_job ? m_job->serial : 0;
				// Left early because a newer frame came: that one is not done
				if (m_job && m_job->next_observer.load(std::memory_order_relaxed) < m_job->frame->rows.size())
					m_done[index] = 0;
				if (--m_busy == 0)
					m_idle.notify_all();
			}
		}

		void work(int index, job& j)
		{
			State* state = m_states[index];
			if (!state)
				return;
			const uint32_t rows = uint32_t(j.frame->rows.size());
			while (!superseded(j))
			{
				const uint32_t observer = j.next_observer.fetch_add(1, std::memory_order_relaxed);
				if (observer >= rows)
					break;
				bool worked = false;
				for (int slot = 0; slot < max_kinds; ++slot)
				{
					pool_kind& kind = kinds[slot];
					if (kind.used && !kind.stateful && !kind.off.load(std::memory_order_relaxed))
						worked |= judge_observer(*state, slot, kind, j, observer);
				}
				if (worked)
				{
					counters.observers.fetch_add(1, std::memory_order_relaxed);
					state->collect(false);
				}
			}
		}

		// All pairs of one observer for one kind that need a new answer. True when the judge was called.
		bool judge_observer(State& state, int slot, pool_kind& kind, job& j, uint32_t observer)
		{
			using namespace npc_frame_space;
			const npc_frame& frame = *j.frame;
			const std::vector<pair_row>& pairs = frame.pairs[kind.list];
			const uint32_t end = frame.first_pair[kind.list][observer + 1];
			const npc_row& from = frame.rows[observer];
			const uint32_t now = frame.head.time_ms;
			bool called = false;

			uint32_t indices[run_size];
			out_cell out[run_size];
			uint32_t count = 0;

			for (uint32_t i = frame.first_pair[kind.list][observer]; i <= end; ++i)
			{
				if (i < end)
				{
					const pair_row& pair = pairs[i];
					const npc_row& to = frame.rows[pair.target_slot];
					// Enemy pairs the engine's own tests reject never reach a script
					if (kind.list == list_enemy && !(pair.flags & pair_tests_passed))
						continue;
					if (!kind.with_actor && (from.kind == kind_actor || to.kind == kind_actor))
						continue;
					script_answers::answer old;
					if (kind.board->read(script_answers::make_key(from.id, to.id), j.generation, old) &&
						script_answers::usable(old, now, kind.refresh_ms, from.spawn_serial, to.spawn_serial))
						continue;
					indices[count++] = i;
					if (count < run_size)
						continue;
				}
				if (!count)
					continue;

				std::string error;
				memset(out, 0, sizeof(out_cell) * count);
				called = true;
				counters.judged.fetch_add(count, std::memory_order_relaxed);
				if (!state.run(slot, frame, kind.list, indices, count, out, error))
				{
					failed(slot, kind, error);
					return true;
				}
				for (uint32_t n = 0; n < count; ++n)
				{
					if (!out[n].has)
						continue;
					const pair_row& pair = pairs[indices[n]];
					const npc_row& to = frame.rows[pair.target_slot];
					script_answers::answer a;
					a.value = out[n].value;
					a.time_ms = now;
					a.spawn_lo[0] = uint16_t(from.spawn_serial);
					a.spawn_lo[1] = uint16_t(to.spawn_serial);
					if (kind.board->write(script_answers::make_key(from.id, to.id), j.generation, a, now))
						counters.written.fetch_add(1, std::memory_order_relaxed);
				}
				count = 0;
			}
			return called;
		}

		// A worker function raised an error: to the log at most once a minute per
		// kind, and after three the kind is off until the scripts are loaded again
		void failed(int slot, pool_kind& kind, const std::string& error)
		{
			const int errors = kind.errors.fetch_add(1, std::memory_order_relaxed) + 1;
			const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count();
			int64_t last = kind.last_error_log_ms.load(std::memory_order_relaxed);
			const bool off = errors >= 3;
			if (off)
				kind.off.store(true, std::memory_order_relaxed);
			if ((off && errors == 3) || (now - last >= 60000 && kind.last_error_log_ms.compare_exchange_strong(last, now)))
			{
				if (m_log)
				{
					std::string text = "! lua_workers: kind " + std::to_string(slot) + ": " + error;
					if (off)
						text += " (third error: this kind is off until the scripts are loaded again)";
					m_log(text.c_str());
				}
			}
		}

		std::mutex m_lock;
		std::condition_variable m_wake, m_idle;
		std::vector<std::thread> m_threads;
		std::shared_ptr<job> m_job;
		uint64_t m_serial;
		uint64_t m_done[max_threads]; // per thread: serial of the last job it saw finished
		int m_active;
		std::atomic<bool> m_parked;
		bool m_stop, m_broken;
		int m_busy;
		std::atomic<uint64_t> m_newest;
		State* m_states[max_threads];
		thread_hook m_on_thread;
		log_hook m_log;
	};
}
