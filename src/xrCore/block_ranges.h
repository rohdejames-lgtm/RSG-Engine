#pragma once

// Long arrays in blocks on all cores. The blocks are handed out from first to last, so a mapped file is still read
// nearly from front to back. An array of one block runs on the calling thread.

#include <atomic>
#include <thread>
#include "_thread_types.h"

// body(begin, end) for every block of [0, count)
template <typename Body>
inline void xr_for_blocks(const u32 count, const u32 block, const Body& body)
{
	const u32 blocks = count / block + (count % block ? 1 : 0);
	if (blocks <= 1)
	{
		if (count)
			body(0u, count);
		return;
	}

	const u32 cores = std::thread::hardware_concurrency();
	const u32 workers = cores == 0 ? 1 : (cores < blocks ? cores : blocks);
	std::atomic<u32> next(0);
	xr_parallel_for(0u, workers, [&](u32)
	{
		for (;;)
		{
			const u32 index = next.fetch_add(1, std::memory_order_relaxed);
			if (index >= blocks)
				return;
			const u32 begin = index * block;
			body(begin, count - begin > block ? begin + block : count);
		}
	});
}

// The lowest i of [0, count) with test(i), as a loop from the front finds it; count when there is none
template <typename Test>
inline u32 xr_first_in_blocks(const u32 count, const u32 block, const Test& test)
{
	std::atomic<u32> first(count);
	xr_for_blocks(count, block, [&](const u32 begin, const u32 end)
	{
		if (begin >= first.load(std::memory_order_relaxed))
			return;
		for (u32 i = begin; i < end; ++i)
		{
			if (!test(i))
				continue;
			u32 known = first.load(std::memory_order_relaxed);
			while (i < known && !first.compare_exchange_weak(known, i, std::memory_order_relaxed))
			{
			}
			return;
		}
	});
	return first.load(std::memory_order_relaxed);
}

// change(i) for every i of [0, count); the lowest i it returned false for, count when there is none
template <typename Change>
inline u32 xr_change_in_blocks(const u32 count, const u32 block, const Change& change)
{
	std::atomic<u32> first(count);
	xr_for_blocks(count, block, [&](const u32 begin, const u32 end)
	{
		u32 refused = count;
		for (u32 i = begin; i < end; ++i)
			if (!change(i) && refused == count)
				refused = i;
		u32 known = first.load(std::memory_order_relaxed);
		while (refused < known && !first.compare_exchange_weak(known, refused, std::memory_order_relaxed))
		{
		}
	});
	return first.load(std::memory_order_relaxed);
}
