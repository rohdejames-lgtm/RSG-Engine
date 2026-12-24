#pragma once

// Decision rules of the hard-budget scheduler mode (scheduler_budget_mode 1).
// Deliberately free of engine dependencies so tests/scheduler/scheduler_test.cpp can run it anywhere.
//
// Fairness: the queue is ordered by due time and a deferred item keeps its original due time,
// so the longest-waiting item is always first in the next frame, and the first item always runs.
// Nothing can starve, whatever its cost.
namespace sheduler_policy
{
struct cost_history
{
	unsigned last_us = 0;
	unsigned average_us = 0;

	void add(unsigned cost_us)
	{
		last_us = cost_us;
		average_us = average_us
			? unsigned((static_cast<unsigned long long>(average_us) * 7 + cost_us) / 8)
			: cost_us;
	}

	// Pessimistic on purpose: starting an item that does not fit costs a frame spike,
	// deferring one that would have fit costs it a single frame of delay
	unsigned predicted_us() const { return last_us > average_us ? last_us : average_us; }
};

enum class decision
{
	run,   // start it now
	skip,  // does not fit, but a cheaper item behind it may
	stop   // budget is spent, leave the rest for the next frame
};

struct frame_budget
{
	unsigned budget_us;
	unsigned heavy_us;  // an item predicted to cost this much or more is heavy
	unsigned max_heavy; // heavy items allowed per frame, 0 - no limit

	unsigned started = 0;
	unsigned heavy_started = 0;

	decision ask(unsigned spent_us, const cost_history& cost) const
	{
		if (!started)
			return decision::run;
		if (spent_us >= budget_us)
			return decision::stop;

		const unsigned predicted = cost.predicted_us();
		if (predicted > budget_us - spent_us)
			return decision::skip;
		if (max_heavy && predicted >= heavy_us && heavy_started >= max_heavy)
			return decision::skip;
		return decision::run;
	}

	// Counts by real cost, so an item with no history that turns out heavy is accounted for at once
	void finished(unsigned cost_us)
	{
		++started;
		if (cost_us >= heavy_us)
			++heavy_started;
	}
};
}
