#pragma once
// mt_net_update: the order in which several threads hand the state of all online objects to
// their server entities. No engine headers: tests/net_update builds this file alone.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

class net_update_split
{
public:
	static constexpr uint32_t chunk = 16; // objects a thread takes at a time
	static constexpr uint32_t crowd = 768; // online objects, items in bags and on bodies counted in: mt_net_update_crowd
	static constexpr uint32_t crowd_threads = 8;

	// Before the threads start
	void start(uint32_t count)
	{
		m_count = count;
		m_next.store(0, std::memory_order_relaxed);
		m_left.clear();
	}

	// More threads than chunks would find nothing to do
	static uint32_t threads(uint32_t count, uint32_t wanted)
	{
		return (std::max)(1u, (std::min)(wanted, (count + chunk - 1) / chunk));
	}

	// On every thread. one(i) is called once for each object; false = it has to wait for finish()
	template <typename One>
	void work(One&& one)
	{
		for (uint32_t begin; (begin = m_next.fetch_add(chunk, std::memory_order_relaxed)) < m_count;)
			for (uint32_t i = begin, end = (std::min)(begin + chunk, m_count); i < end; ++i)
				if (!one(i))
				{
					std::lock_guard<std::mutex> guard(m_lock);
					m_left.push_back(i);
				}
	}

	// After all threads are done: the objects left over, in their old order
	template <typename One>
	void finish(One&& one)
	{
		std::sort(m_left.begin(), m_left.end());
		for (uint32_t i : m_left)
			one(i);
	}

private:
	uint32_t m_count = 0;
	std::atomic<uint32_t> m_next{0};
	std::mutex m_lock;
	std::vector<uint32_t> m_left;
};
