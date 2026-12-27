// The packets are 144 bytes with the key in front, as in the engine. Every packet carries its number, so two
// lists are in the same order only if every place holds the same packet.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
typedef uint64_t u64; typedef uint32_t u32;
template <class T> using xr_vector = std::vector<T>;
struct Key
{
	u64 high, low;
	bool operator<(const Key& o) const noexcept { return high != o.high ? high < o.high : low < o.low; }
};
struct Packet
{
	Key sortKey;
	u32 number;
	char rest[144 - sizeof(Key) - sizeof(u32)];
	bool operator<(const Packet& o) const noexcept { return sortKey < o.sortKey; }
};
#include "sort.inc"

int main()
{
	std::mt19937_64 rng(20261226);
	u32 lists = 0;
	for (u32 round = 0; round < 6000; ++round)
	{
		const u32 count = round < 300 ? round : 64 + u32(rng() % 4032);
		const u32 kinds = 1 + u32(rng() % (round % 3 == 0 ? 4 : round % 3 == 1 ? 60 : 5000)); // few kinds: many equal keys
		std::vector<Packet> a(count);
		for (u32 i = 0; i < count; ++i)
		{
			const u64 kind = rng() % kinds;
			a[i].sortKey = {kind >> 3, (kind & 7) * 0x9E3779B97F4A7C15ull};
			a[i].number = i;
			memset(a[i].rest, int(i), sizeof(a[i].rest));
		}
		if (round % 7 == 0) std::sort(a.begin(), a.end()); // a lamp that stands still: in order already
		if (round % 11 == 0) std::reverse(a.begin(), a.end());
		std::vector<Packet> b(a);
		std::sort(a.begin(), a.end());
		sort_queue_by_keys(b);
		for (u32 i = 0; i < count; ++i)
			if (a[i].number != b[i].number || memcmp(a[i].rest, b[i].rest, sizeof(a[i].rest)))
			{
				printf("FAILED: list %u of %u packets, %u kinds: place %u holds packet %u, std::sort put %u there\n", round, count, kinds, i, b[i].number, a[i].number);
				return 1;
			}
		++lists;
	}
	printf("sort_keys: %u lists in the same order as std::sort\n", lists);
	// The time, each way on lists of its own: the second sort of the same list would be quicker only because the
	// processor has seen its branches
	for (u32 count : {64u, 300u, 600u, 1500u, 4000u})
		for (u32 kinds : {8u, 60u, 100000u})
		{
			double time[2] = {0, 0};
			for (u32 turn = 0; turn < 6; ++turn)
			{
				std::mt19937_64 other(100 + turn);
				std::vector<Packet> a(count);
				for (u32 round = 0; round < 200000 / count; ++round)
				{
					for (u32 i = 0; i < count; ++i)
					{
						const u64 kind = other() % kinds;
						a[i].sortKey = {kind >> 3, (kind & 7) * 0x9E3779B97F4A7C15ull};
					}
					const auto t0 = std::chrono::steady_clock::now();
					if (turn & 1) sort_queue_by_keys(a); else std::sort(a.begin(), a.end());
					time[turn & 1] += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
				}
			}
			printf("  %4u packets, %6u kinds of key: std::sort %6.0f us, keys %6.0f us (%.2f times)\n", count, kinds, time[0], time[1], time[0] / time[1]);
		}
	return 0;
}
