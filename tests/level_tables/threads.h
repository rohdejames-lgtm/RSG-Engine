// xr_parallel_for of _thread_types.h on plain threads, one for each index
#pragma once
#include <thread>
#include <vector>

template <typename Index, typename Body>
inline void xr_parallel_for(Index begin, Index end, Body body)
{
	std::vector<std::thread> threads;
	for (Index i = begin; i < end; ++i)
		threads.emplace_back([&body, i] { body(i); });
	for (auto& thread : threads)
		thread.join();
}
