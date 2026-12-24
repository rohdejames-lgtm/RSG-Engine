// Stand-in for src/xrCore/_thread_types.h (copied to xrCore/_thread_types.h by run.sh): the pool is four threads.
#pragma once
#include <atomic>
#include <thread>
#include <vector>

template <class Index, class Body>
inline void xr_parallel_for(Index begin, Index end, Body body)
{
	std::atomic<Index> next{begin};
	const auto work = [&] { for (Index i = next.fetch_add(1); i < end; i = next.fetch_add(1)) body(i); };
	std::vector<std::thread> pool;
	for (int i = 0; i < 3; ++i) pool.emplace_back(work);
	work();
	for (std::thread& t : pool) t.join();
}
