// Stand-in for src/xrCore/_thread_types.h (copied to xrCore/_thread_types.h by run.sh): the pool is g_pool_threads threads (4).
#pragma once
#include <atomic>
#include <thread>
#include <vector>

inline int g_pool_threads = 4;

template <class Index, class Body>
inline void xr_parallel_for(Index begin, Index end, Body body)
{
	std::atomic<Index> next{begin};
	const auto work = [&] { for (Index i = next.fetch_add(1); i < end; i = next.fetch_add(1)) body(i); };
	std::vector<std::thread> pool;
	for (int i = 1; i < g_pool_threads; ++i) pool.emplace_back(work);
	work();
	for (std::thread& t : pool) t.join();
}
