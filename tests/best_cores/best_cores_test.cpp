// PlanBestCores (src/xrCore/thread_plan.h) with imitated processors. The rankings of processors other than the first are made up
#include <algorithm>
#include <cstdio>
#include <vector>
typedef unsigned long long u64;
#include "plan.inc"

typedef std::vector<RankedProcessor> cpu;
static int bad = 0;
static void check(const char* what, bool ok) { printf("%s %s\n", ok ? "OK " : "BAD", what); bad += !ok; }

// cores with their scheduling rank; threads per core, cores per cache
static cpu make(std::vector<int> ranks, int threads, int per_cache, int efficiency = 0)
{
	cpu r; int lp = 0;
	for (size_t c = 0; c < ranks.size(); ++c)
		for (int t = 0; t < threads; ++t) r.push_back({lp++, int(c), int(c) / per_cache, efficiency, ranks[c]});
	return r;
}
static int bits(u64 m) { int n = 0; for (; m; m &= m - 1) ++n; return n; }

int main()
{
	// Measured: Ryzen 9 5950X, Windows 11
	const cpu r5950 = make({14, 11, 13, 9, 12, 10, 14, 8, 7, 4, 2, 5, 6, 0, 3, 1}, 2, 8);
	auto p = PlanBestCores(r5950, 1);
	check("5950X 1: main on core 0, game on core 6, the rest elsewhere", p.usable && p.main == 0x3 && p.game == 0x3000 && p.others == 0xFFFFCFFCull);
	p = PlanBestCores(r5950, 2, 4);
	check("5950X 2, four free: off cores 0, 2, 4, 6", p.usable && !p.main && !p.game && p.others == (0xFFFFFFFFull & ~0x3333ull));
	p = PlanBestCores(r5950, 3);
	check("5950X 3: first half", p.usable && p.others == 0xFFFF);
	p = PlanBestCores(r5950, -1);
	check("5950X 2, by default two free: off cores 0, 6", PlanBestCores(r5950, 2).others == (0xFFFFFFFFull & ~0x3003ull));
	check("5950X 2, one free: off core 0", PlanBestCores(r5950, 2, 1).others == (0xFFFFFFFFull & ~0x3ull));
	check("5950X 2, three free: off cores 0, 2, 6", PlanBestCores(r5950, 2, 3).others == (0xFFFFFFFFull & ~0x3033ull));
	check("5950X 2, seven free: 9 cores left", bits(PlanBestCores(r5950, 2, 7).others) == 18);
	check("8 cores, five free: says no", !PlanBestCores(make({7, 6, 5, 4, 3, 2, 1, 0}, 2, 8), 2, 5).usable);
	p = PlanBestCores(r5950, -1);
	check("5950X -1: the same as 2", p.usable && p.others == PlanBestCores(r5950, 2).others);
	check("12 cores -1: nothing", !PlanBestCores(make({9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 0}, 2, 6), -1).usable);
	check("8 cores -1: nothing", !PlanBestCores(make({7, 6, 5, 4, 3, 2, 1, 0}, 2, 8), -1).usable);
	check("5950X 0: nothing", !PlanBestCores(r5950, 0).usable);

	// Best core in the second half
	cpu turned = make({1, 2, 3, 4, 5, 6, 7, 8, 14, 9, 10, 11, 12, 13, 14, 9}, 2, 8);
	p = PlanBestCores(turned, 3);
	check("better half is the second one", p.usable && p.others == 0xFFFF0000ull);
	p = PlanBestCores(turned, 1);
	check("both threads in the second half", p.usable && p.main == 0x30000 && p.game == 0x30000000);

	// Two caches of 3 cores each side (Ryzen 9 3900X has four of them): a "half" would be far too small
	const cpu small = make({9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 0}, 2, 3);
	check("caches of 3 cores: 3 says no", !PlanBestCores(small, 3).usable);
	check("caches of 3 cores: 1 works", PlanBestCores(small, 1).usable);
	check("halves of 6 cores (5900X): 3 says no", !PlanBestCores(make({9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 0}, 2, 6), 3).usable);

	// 8 cores, one cache
	const cpu eight = make({7, 6, 5, 4, 3, 2, 1, 0}, 2, 8);
	check("8 cores: 1 works", PlanBestCores(eight, 1).usable);
	check("8 cores, one cache: 3 says no", !PlanBestCores(eight, 3).usable);
	check("no ranking: all say no", !PlanBestCores(make({3, 3, 3, 3, 3, 3, 3, 3}, 2, 8), 1).usable && !PlanBestCores(make({3, 3, 3, 3, 3, 3, 3, 3}, 2, 8), 2).usable);
	check("4 cores: all say no", !PlanBestCores(make({3, 2, 1, 0}, 2, 4), 1).usable && !PlanBestCores(make({3, 2, 1, 0}, 2, 4), 2).usable);
	check("no processors", !PlanBestCores(cpu(), 1).usable);

	// Intel: 8 fast cores with two threads, 16 slow ones with one, one cache; the slow ones first in the list
	cpu intel;
	for (int i = 0; i < 16; ++i) intel.push_back({i, i, 0, 0, 5});
	for (int i = 0; i < 8; ++i) for (int t = 0; t < 2; ++t) intel.push_back({16 + 2 * i + t, 16 + i, 0, 1, i == 4 || i == 5 ? 9 : 7});
	p = PlanBestCores(intel, 1);
	check("Intel: main and game on the two favoured fast cores", p.usable && p.main == (3ull << 24) && p.game == (3ull << 26) && bits(p.others) == 28);
	check("Intel with slow cores -1: nothing", !PlanBestCores(intel, -1).usable);
	cpu one_fast = make({1, 1, 1, 1, 1, 1}, 1, 6); one_fast.push_back({6, 6, 0, 1, 1});
	check("a single fast core: 1 says no", !PlanBestCores(one_fast, 1).usable);

	// The game was restricted to the first half already (X3D, or by the player)
	const cpu half(r5950.begin(), r5950.begin() + 16);
	p = PlanBestCores(half, 1);
	check("restricted to one half: stays inside", p.usable && !((p.main | p.game | p.others) >> 16));
	printf("%s\n", bad ? "FAILED" : "all passed");
	return bad != 0;
}
