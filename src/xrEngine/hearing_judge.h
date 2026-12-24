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
