// lua_gc_beside: the state is with one thread at a time, whatever the other thread's timing. Runs under ThreadSanitizer.
#include "../../src/xrGame/lua_gc_beside.h"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <vector>

int main()
{
	lua_gc_beside beside;
	std::mutex lock;
	std::vector<std::function<void()>> jobs;
	std::atomic<bool> end{false};
	// Threads that take jobs late, in any order, or at once
	std::vector<std::thread> threads;
	for (int n = 0; n < 3; ++n)
		threads.emplace_back([&, n]
		{
			unsigned rnd = n + 1;
			while (!end)
			{
				std::function<void()> job;
				{
					std::lock_guard<std::mutex> hold(lock);
					if (!jobs.empty())
					{
						const size_t i = (rnd = rnd * 1103515245 + 12345) / 65536 % jobs.size();
						job = jobs[i];
						jobs.erase(jobs.begin() + i);
					}
				}
				if (rnd % 5 == 0)
					std::this_thread::yield();
				if (job)
					job();
			}
		});
	long long state = 0, expected = 0, done = 0; // not atomic: the sanitizer sees two threads in it
	unsigned rnd = 7;
	const int rounds = 100000;
	for (int i = 0; i < rounds; ++i)
	{
		rnd = rnd * 1103515245 + 12345;
		++state, ++expected;
		if (rnd / 65536 % 8)
		{
			beside.offer([&](const auto& job)
			{
				std::lock_guard<std::mutex> hold(lock);
				jobs.push_back(job);
			}, [&](const auto& stop)
			{
				for (int k = 0; k < 20 && !stop(); ++k)
					++state, ++done;
			});
			for (unsigned k = rnd / 65536 % 200; k; --k)
				std::this_thread::yield();
		}
		beside.end([] { return 1ull; }); // also without an offer
		if (state != expected + done)
			return puts("beside: the state was touched by two threads"), 1;
	}
	end = true;
	for (std::thread& t : threads)
		t.join();
	for (const auto& job : jobs)
		job(); // too late: must do nothing
	const bool ok = state == expected + done && beside.stats.taken > 100 && beside.stats.taken < beside.stats.offers;
	printf("beside: %s, %llu of %llu offers taken\n", ok ? "ok" : "FAILED", beside.stats.taken, beside.stats.offers);
	return !ok;
}
