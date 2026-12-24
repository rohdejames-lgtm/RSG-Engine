#pragma once
#include <atomic>
#include <cstddef>

// mt_hearing, second half: before the sounds of a frame are given to their listeners one after the other, every
// listener says what it can find out about its sound without changing anything (Feel::Sound::feel_sound_facts), on
// several cores. The answers do not depend on the number of threads: events are cut into runs of a fixed length,
// a run is worked out by one thread from its first event to its last, and a listener is only told about earlier
// facts of the same pair inside its run.
//
// hearing_jobs: at most "threads" jobs take the numbers 0 .. count - 1 from one counter. The caller is one of them.
// Parallel: (jobs, body) calls body(0 .. jobs - 1) at the same time and returns when all are done.
template <typename Parallel, typename Body>
inline void hearing_jobs(size_t count, unsigned threads, const Parallel& parallel, const Body& body)
{
	if (!count)
		return;
	if (threads < 2 || count < 2)
	{
		for (size_t i = 0; i < count; ++i)
			body(i);
		return;
	}
	std::atomic<size_t> next(0);
	const size_t jobs = count < threads ? count : threads;
	parallel(jobs, [&next, &body, count](size_t)
	{
		for (size_t i; (i = next.fetch_add(1, std::memory_order_relaxed)) < count;)
			body(i);
	});
}

// World: types event, known (the facts); dest(event), who(event) - pointers that name listener and source;
// facts(event, facts&, const facts* same_pair) const.
template <typename World>
class hearing_judge
{
public:
	enum { run_length = 64, memo_size = 64 };

	template <typename Parallel>
	static void run(const World& world, const typename World::event* events, typename World::known* facts, size_t count,
	                unsigned threads, const Parallel& parallel)
	{
		hearing_jobs((count + run_length - 1) / run_length, threads, parallel, [&world, events, facts, count](size_t run)
		{
			const size_t begin = run * run_length;
			const size_t end = begin + run_length < count ? begin + run_length : count;
			// The last event of each pair in this run, by a mix of the two addresses
			size_t memo[memo_size];
			for (size_t i = 0; i < memo_size; ++i)
				memo[i] = count;
			for (size_t i = begin; i < end; ++i)
			{
				const void* const dest = world.dest(events[i]);
				const void* const who = world.who(events[i]);
				size_t& seen = memo[((size_t(dest) >> 4) * 31 + (size_t(who) >> 4)) % memo_size];
				const bool same = seen < count && world.dest(events[seen]) == dest && world.who(events[seen]) == who;
				world.facts(events[i], facts[i], same ? &facts[seen] : nullptr);
				seen = i;
			}
		});
	}
};

// mt_hearing 2: the sounds of a frame by listener. A listener judges all of its sounds, in the order they are given out
// (the last event first), on one thread; listeners are judged at the same time. What a listener finds out may depend on
// its earlier sounds but not on other listeners, so nothing depends on the number of threads.
//
// World: types event, known, listener (a pointer), given; dest(event); give(event, known&, given&); judge(dest, given*, count).
template <typename World>
class hearing_listeners
{
	struct ears
	{
		typename World::listener dest;
		size_t first, count;
	};

	xr_vector<ears> m_listeners;
	xr_vector<unsigned> m_table; // place by address -> number of the listener + 1
	xr_vector<unsigned> m_listener_of; // event -> number of the listener
	xr_vector<unsigned> m_order; // events, listener after listener
	xr_vector<typename World::given> m_given;

	static size_t place(const void* dest, size_t mask)
	{
		const size_t address = size_t(dest) >> 4;
		return (address * 31 + (address >> 9)) & mask;
	}

	void grow(size_t size)
	{
		m_table.assign(size, 0u);
		for (size_t i = 0; i < m_listeners.size(); ++i)
		{
			size_t at = place(m_listeners[i].dest, size - 1);
			while (m_table[at])
				at = (at + 1) & (size - 1);
			m_table[at] = unsigned(i + 1);
		}
	}

	unsigned number(typename World::listener dest)
	{
		const size_t mask = m_table.size() - 1;
		size_t at = place(dest, mask);
		for (; m_table[at]; at = (at + 1) & mask)
			if (m_listeners[m_table[at] - 1].dest == dest)
				return m_table[at] - 1;
		const ears L = {dest, 0, 0};
		m_listeners.push_back(L);
		const unsigned result = unsigned(m_listeners.size() - 1);
		if (m_listeners.size() * 2 > m_table.size())
			grow(m_table.size() * 2);
		else
			m_table[at] = result + 1;
		return result;
	}

public:
	size_t listeners() const { return m_listeners.size(); } // of the last run

	template <typename Parallel>
	void run(const World& world, const typename World::event* events, typename World::known* facts, size_t count,
	         unsigned threads, const Parallel& parallel)
	{
		m_listeners.clear();
		m_table.assign(1024, 0u);
		m_listener_of.resize(count);
		m_order.resize(count);
		if (m_given.size() < count)
			m_given.resize(count);

		for (size_t i = count; i--;)
		{
			// Sounds are collected one after the other, so the same listener rarely follows itself
			const unsigned n = number(world.dest(events[i]));
			m_listener_of[i] = n;
			++m_listeners[n].count;
		}
		size_t first = 0;
		for (size_t n = 0; n < m_listeners.size(); ++n)
		{
			m_listeners[n].first = first;
			first += m_listeners[n].count;
			m_listeners[n].count = 0;
		}
		for (size_t i = count; i--;)
		{
			ears& L = m_listeners[m_listener_of[i]];
			m_order[L.first + L.count++] = unsigned(i);
		}

		const ears* const all = m_listeners.data();
		const unsigned* const order = m_order.data();
		typename World::given* const given = m_given.data();
		hearing_jobs(m_listeners.size(), threads, parallel, [&world, events, facts, all, order, given](size_t n)
		{
			const ears& L = all[n];
			for (size_t i = L.first; i < L.first + L.count; ++i)
				world.give(events[order[i]], facts[order[i]], given[i]);
			world.judge(L.dest, given + L.first, L.count);
		});
	}
};
