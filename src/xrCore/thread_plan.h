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

struct RankedProcessor // a logical processor the game may use
{
	int index, core, cache; // index 0..63
	int efficiency, scheduling; // as Windows ranks it, higher is faster
};

struct BestCoresPlan
{
	unsigned long long main = 0, game = 0, others = 0;
	bool usable = false; // false: leave everything to Windows
};

// See thread_placement.h. Works for any processor by saying no where there is nothing to gain: no ranking, too few cores,
// a half that is too small for the whole game. Slow cores (E-cores) never get the main or the game thread
inline BestCoresPlan PlanBestCores(const std::vector<RankedProcessor>& processors, int mode, int free = 2)
{
	struct core
	{
		int number, cache, efficiency, scheduling;
		unsigned long long mask;
	};
	BestCoresPlan plan;
	std::vector<core> cores;
	unsigned long long all = 0;
	for (const auto& cpu : processors)
	{
		if (cpu.index < 0 || cpu.index > 63)
			return plan;
		const unsigned long long bit = 1ull << cpu.index;
		all |= bit;
		auto it = std::find_if(cores.begin(), cores.end(), [&](const core& c) { return c.number == cpu.core; });
		if (it == cores.end())
			cores.push_back({cpu.core, cpu.cache, cpu.efficiency, cpu.scheduling, bit});
		else
			it->mask |= bit;
	}
	std::stable_sort(cores.begin(), cores.end(), [](const core& a, const core& b)
	{
		return a.efficiency != b.efficiency ? a.efficiency > b.efficiency : a.scheduling > b.scheduling;
	});
	size_t fast = 0; // cores of the fastest kind, all in front
	while (fast < cores.size() && cores[fast].efficiency == cores[0].efficiency)
		++fast;
	if (mode < 0) // the engine decides: measured with 16 equal cores only, fewer would lose too large a part of them
		mode = cores.size() >= 16 && fast == cores.size() ? 2 : 0;
	if (!mode || cores.size() < 6 || fast < 2)
		return plan;
	if (cores.front().efficiency == cores.back().efficiency && cores.front().scheduling == cores.back().scheduling)
		return plan;

	if (mode == 1)
	{
		// The second one from the same L3 cache: these two threads share the most data
		size_t second = 1;
		while (second < fast && cores[second].cache != cores[0].cache)
			++second;
		if (second == fast)
			return plan;
		plan.main = cores[0].mask;
		plan.game = cores[second].mask;
		plan.others = all & ~(plan.main | plan.game);
	}
	else if (mode == 3)
	{
		size_t count = 0;
		for (const core& c : cores)
			if (c.cache == cores[0].cache)
			{
				plan.others |= c.mask;
				count += c.efficiency == cores[0].efficiency;
			}
		if (count < 8 || plan.others == all)
			return BestCoresPlan();
	}
	else
	{
		if (free < 1 || cores.size() < size_t(free) + 4)
			return plan;
		plan.others = all;
		for (int i = 0; i < free; ++i)
			plan.others &= ~cores[i].mask;
	}
	plan.usable = true;
	return plan;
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
