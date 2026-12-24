#pragma once
// lua_gc_pace 2: the collector on another thread, while the thread that owns the Lua state is busy with something
// that cannot enter Lua. Engine-free: tests/luabind_gc.
//
// The owner offers the state, does its work and takes the state back. A pool thread that comes in between works on
// it in small slices. If none came in time the offer is withdrawn, so a busy pool costs nothing; if one is at work
// it stops after its slice. A job that starts too late finds another number and leaves the state alone.
#include <atomic>
#include <thread>

class lua_gc_beside
{
public:
	// Of the owner's thread, or written while the state is lent
	struct statistics
	{
		unsigned long long offers = 0, taken = 0, work_ticks = 0, wait_ticks = 0;
	};

	// run(job): job() on some other thread, now, later or never. work(stop): until it is done or stop() is true
	template <class Run, class Work>
	void offer(const Run& run, const Work& work)
	{
		m_offer += states;
		m_stop.store(false, std::memory_order_relaxed);
		m_state.store(m_offer | offered, std::memory_order_release);
		++stats.offers;
		const unsigned number = m_offer;
		run([this, number, work] { take(number, work); });
	}

	// The state belongs to the caller again
	template <class Clock>
	void end(const Clock& clock)
	{
		unsigned expected = m_offer | offered;
		if (m_state.compare_exchange_strong(expected, m_offer, std::memory_order_acquire))
			return; // nobody came
		if (expected == m_offer)
			return; // done, or nothing was offered
		m_stop.store(true, std::memory_order_relaxed);
		const unsigned long long start = clock();
		while (m_state.load(std::memory_order_acquire) != m_offer)
			std::this_thread::yield();
		stats.wait_ticks += clock() - start;
	}

	statistics stats;

private:
	enum : unsigned { offered = 1, taken = 2, states = 4 };

	template <class Work>
	void take(unsigned number, const Work& work)
	{
		unsigned expected = number | offered;
		if (!m_state.compare_exchange_strong(expected, number | taken, std::memory_order_acquire))
			return;
		++stats.taken;
		work([this] { return m_stop.load(std::memory_order_relaxed); });
		m_state.store(number, std::memory_order_release);
	}

	std::atomic<unsigned> m_state{0};
	std::atomic<bool> m_stop{false};
	unsigned m_offer = 0;
};
