#pragma once
// lua_workers auto: how many worker threads, decided once a second from two
// numbers of that second. Knows nothing of the engine (tests/script_workers_auto).
//
//   miss rate   share of the questions that found no usable answer and went to
//               the original script
//   busy share  time the worker threads spent working / (threads x 1 s)
//
// One more thread when answers are missing and the threads are busy; one less
// when the remaining threads would still have room. Adding needs a busy share
// above 80 %, dropping the equivalent of under 60 % after the drop, and dropping
// waits three times longer: both cannot hold around one load, so the number does
// not swing. Misses that more threads cannot cure (pairs seen for the first
// time, a shard that is serial) come with a low busy share and add nothing.

namespace script_workers
{
	class auto_threads
	{
	public:
		static const int add_after_s = 3;
		static const int drop_after_s = 10;
		static const int hold_s = 5;

		auto_threads() : m_threads(1), m_add(0), m_drop(0), m_hold(0)
		{
		}

		// Never more than a quarter of the logical processors: the game's own threads come first
		static int most(int logical_processors)
		{
			const int quarter = logical_processors / 4;
			return (quarter < 1) ? 1 : (quarter > 8 ? 8 : quarter);
		}

		int threads() const
		{
			return m_threads;
		}

		void reset()
		{
			m_threads = 1;
			m_add = m_drop = m_hold = 0;
		}

		// Once a second. Returns the number of threads to use from now on.
		int step(double miss_rate, double busy_share, int logical_processors)
		{
			const int limit = most(logical_processors);
			if (m_threads > limit)
				m_threads = limit;

			const bool wants_more = miss_rate > 0.05 && busy_share > 0.80;
			const bool wants_less = m_threads > 1 && busy_share * m_threads / (m_threads - 1) < 0.60;
			// "in a row": a second that does not ask for it starts the count again
			m_add = wants_more ? m_add + 1 : 0;
			m_drop = wants_less ? m_drop + 1 : 0;

			if (m_hold > 0)
			{
				--m_hold;
				return m_threads;
			}
			if (m_add >= add_after_s && m_threads < limit)
				change(+1);
			else if (m_drop >= drop_after_s)
				change(-1);
			return m_threads;
		}

	private:
		void change(int by)
		{
			m_threads += by;
			m_add = m_drop = 0;
			m_hold = hold_s;
		}

		int m_threads;
		int m_add, m_drop; // seconds in a row
		int m_hold; // seconds without a change still to go
	};
}
