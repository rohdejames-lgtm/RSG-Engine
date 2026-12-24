#pragma once
#include <atomic>
#include <memory>
#include <thread>
#include <emmintrin.h>

// A list of small jobs that workers do ahead of the thread that needs the results. That thread walks the
// same list in its own order and claims every job it finds untouched, so it never waits for a worker that
// has not started, only for the one job a worker is doing at that moment.
// No engine headers: tests/particle_vertices builds this file on its own.
class ClaimedJobs
{
	enum : unsigned char { Idle, Taken, Done };

	std::unique_ptr<std::atomic<unsigned char>[]> states;
	std::atomic<unsigned> cursor{ 0 };
	unsigned capacity = 0;
	unsigned count = 0;

public:
	// Owner only, while no worker is in work()
	void reset(unsigned jobs)
	{
		if (jobs > capacity)
		{
			capacity = jobs + jobs / 2;
			states.reset(new std::atomic<unsigned char>[capacity]);
		}
		count = jobs;
		for (unsigned i = 0; i < jobs; ++i)
			states[i].store(Idle, std::memory_order_relaxed);
		cursor.store(0, std::memory_order_relaxed);
	}

	unsigned size() const { return count; }

	// True: the caller has to do this job, nobody else will
	bool claim(unsigned job)
	{
		unsigned char expected = Idle;
		return states[job].compare_exchange_strong(expected, Taken, std::memory_order_acq_rel, std::memory_order_acquire);
	}

	void finish(unsigned job) { states[job].store(Done, std::memory_order_release); }

	// For a job somebody else claimed
	void wait(unsigned job) const
	{
		for (unsigned spin = 0; states[job].load(std::memory_order_acquire) != Done; ++spin)
		{
			if (spin < 2000)
				_mm_pause();
			else
				std::this_thread::yield();
		}
	}

	template <typename Function>
	void work(Function&& function)
	{
		for (;;)
		{
			const unsigned job = cursor.fetch_add(1, std::memory_order_relaxed);
			if (job >= count)
				return;
			if (claim(job))
			{
				function(job);
				finish(job);
			}
		}
	}

	// Workers stop after the job they are doing. Their task still has to be joined
	void cancel() { cursor.store(count, std::memory_order_relaxed); }
};
