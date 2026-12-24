#pragma once
// Where the main thread and the game thread should run (mt_ccd). No Windows calls, so tests/thread_split covers it
#include "../3rd party/HybridDetect/HybridDetect.h"
#include <algorithm>
#include <vector>

namespace CPU
{
namespace Detail
{
struct ThreadPairPlan
{
	KAFFINITY main = 0; // 0: leave it to Windows
	KAFFINITY game = 0;
	unsigned domains = 0; // L3 caches with processors we may use
	bool separate = false; // two caches
};

inline unsigned BitCount(KAFFINITY mask)
{
	unsigned count = 0;
	for (; mask; mask &= mask - 1)
		++count;
	return count;
}

// mode 1: two different L3 caches, 2: the same one. "allowed" is the process mask in processor group 0.
// A processor that has only one usable cache gets both threads there
inline ThreadPairPlan PlanThreadPair(const HybridDetect::PROCESSOR_INFO& info, KAFFINITY allowed, int mode)
{
	ThreadPairPlan plan;
	if (mode <= 0 || !allowed || info.cores.empty())
		return plan;

	// Only the fastest kind of core: no E-cores and no compact cores. One group, a mask cannot name more
	KAFFINITY fast = 0;
	BYTE best = 0;
	for (const auto& core : info.cores)
		for (const auto& processors : core.processors)
		{
			if (processors.Group != 0)
				return plan;
			const KAFFINITY mask = processors.Mask & allowed;
			if (!mask || core.efficiencyClass < best)
				continue;
			if (core.efficiencyClass > best)
				fast = 0;
			best = core.efficiencyClass;
			fast |= mask;
		}
	if (!fast)
		return plan;

	struct domain
	{
		KAFFINITY mask;
		DWORD size;
	};
	std::vector<domain> domains;
	KAFFINITY covered = 0;
	for (const auto& cache : info.l3Caches)
	{
		KAFFINITY mask = 0;
		for (const auto& processors : cache.processors)
			if (processors.Group == 0)
				mask |= processors.Mask;
		mask &= fast;
		if (!mask || (mask & covered))
			continue;
		covered |= mask;
		domains.push_back({mask, cache.size});
	}
	if (domains.empty())
		domains.push_back({fast, 0});
	// The larger cache first (X3D), then the one with more processors, then the order of Windows
	std::stable_sort(domains.begin(), domains.end(), [](const domain& a, const domain& b)
	{
		return a.size != b.size ? a.size > b.size : BitCount(a.mask) > BitCount(b.mask);
	});

	plan.domains = unsigned(domains.size());
	plan.separate = mode == 1 && domains.size() > 1;
	plan.main = domains[0].mask;
	plan.game = domains[plan.separate ? 1 : 0].mask;
	if (!plan.separate && BitCount(plan.main) < 2)
		plan.main = plan.game = fast;
	// Nothing to choose between
	if (plan.main == allowed && plan.game == allowed)
		plan.main = plan.game = 0;
	return plan;
}

// Number of the L3 cache of each logical processor of group 0, -1 = unknown
inline void CacheOfProcessors(const HybridDetect::PROCESSOR_INFO& info, signed char (&cache)[64])
{
	std::fill(cache, cache + 64, (signed char)-1);
	for (size_t i = 0; i < info.l3Caches.size() && i < 127; ++i)
		for (const auto& processors : info.l3Caches[i].processors)
			for (int cpu = 0; processors.Group == 0 && cpu < 64; ++cpu)
				if (processors.Mask >> cpu & 1)
					cache[cpu] = (signed char)i;
}
} // namespace Detail
} // namespace CPU
