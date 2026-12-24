// Checks src/xrGame/script_workers_auto.h: when a thread is added, when one is
// dropped, the limits, and that the number does not swing around one load.
#include "script_workers_auto.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

using script_workers::auto_threads;

// A made-up load: "work" thread-seconds of judging wanted per second. The
// threads are busy with what they can do of it; what they cannot do is missed.
struct load
{
	double work;

	double busy(int threads) const { return (work >= threads) ? 1.0 : work / threads; }
	double miss(int threads) const { return (work > threads) ? (work - threads) / work : 0.0; }
};

static int run(auto_threads& rule, const load& l, int seconds, int logical, int* changes = nullptr)
{
	for (int i = 0; i < seconds; ++i)
	{
		const int before = rule.threads();
		const int after = rule.step(l.miss(before), l.busy(before), logical);
		CHECK(after == rule.threads());
		CHECK(after >= 1 && after <= auto_threads::most(logical));
		CHECK(abs(after - before) <= 1);
		if (changes && after != before)
			++*changes;
	}
	return rule.threads();
}

int main()
{
	CHECK(auto_threads::most(1) == 1 && auto_threads::most(4) == 1 && auto_threads::most(8) == 2);
	CHECK(auto_threads::most(16) == 4 && auto_threads::most(24) == 6 && auto_threads::most(32) == 8 && auto_threads::most(128) == 8);

	// Starts with one thread and stays there when nothing is missed
	{
		auto_threads rule;
		CHECK(rule.threads() == 1);
		CHECK(run(rule, load{0.0}, 100, 32) == 1);
		CHECK(run(rule, load{0.7}, 100, 32) == 1);
	}

	// Three seconds in a row, not two; then five seconds without a change
	{
		auto_threads rule;
		CHECK(rule.step(0.5, 0.9, 32) == 1);
		CHECK(rule.step(0.5, 0.9, 32) == 1);
		CHECK(rule.step(0.0, 0.9, 32) == 1); // interrupted
		CHECK(rule.step(0.5, 0.9, 32) == 1);
		CHECK(rule.step(0.5, 0.9, 32) == 1);
		CHECK(rule.step(0.5, 0.9, 32) == 2);
		for (int i = 0; i < auto_threads::hold_s; ++i)
			CHECK(rule.step(0.5, 0.9, 32) == 2);
		CHECK(rule.step(0.5, 0.9, 32) == 3);
	}

	// Misses without busy threads (first sight, a serial shard) add nothing; busy threads without misses neither
	{
		auto_threads rule;
		for (int i = 0; i < 100; ++i)
			CHECK(rule.step(0.5, 0.5, 32) == 1);
		for (int i = 0; i < 100; ++i)
			CHECK(rule.step(0.01, 1.0, 32) == 1);
	}

	// A load of 3.5 thread-seconds: up to four threads, and it stays there
	{
		auto_threads rule;
		int changes = 0;
		CHECK(run(rule, load{3.5}, 60, 32, &changes) == 4);
		CHECK(changes == 3);
		changes = 0;
		CHECK(run(rule, load{3.5}, 600, 32, &changes) == 4);
		CHECK(changes == 0);
		// the load goes: down again, ten seconds for each step
		changes = 0;
		CHECK(run(rule, load{0.2}, 9, 32, &changes) == 4);
		CHECK(run(rule, load{0.2}, 1, 32, &changes) == 3);
		CHECK(run(rule, load{0.2}, 100, 32, &changes) == 1);
		CHECK(changes == 3);
	}

	// No level of load makes the number go up and down: after settling it never changes again
	for (int logical = 4; logical <= 64; logical += 4)
		for (double work = 0.0; work <= 12.0; work += 0.05)
		{
			auto_threads rule;
			run(rule, load{work}, 200, logical);
			int changes = 0;
			run(rule, load{work}, 400, logical, &changes);
			CHECK(changes == 0);
			// and no thread more than the load needs, none above the limit
			CHECK(rule.threads() <= int(work) + 1);
		}

	// The limit follows the processors; fewer processors later (never in practice) pull it down
	{
		auto_threads rule;
		CHECK(run(rule, load{20.0}, 200, 8) == 2);
		CHECK(run(rule, load{20.0}, 200, 64) == 8);
		CHECK(rule.step(1.0, 1.0, 16) == 4);
		rule.reset();
		CHECK(rule.threads() == 1);
	}

	printf("script_workers_auto: ok\n");
	return 0;
}
