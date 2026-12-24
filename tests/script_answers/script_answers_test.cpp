// Checks src/xrGame/script_answers.h: eight writers and one reader on one board,
// generation changes, ids with a new owner, age, cells taken over, a full board.
#include "script_answers.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

using namespace script_answers;

// The value says which pair and which time it is for, so a reader can tell a torn or foreign answer
static answer make(uint64_t key, uint32_t time_ms)
{
	answer a;
	a.value = float((uint32_t(key) * 31u + time_ms) % 100000u);
	a.time_ms = time_ms;
	a.spawn_lo[0] = uint16_t(key >> id_bits) ^ 0x5555;
	a.spawn_lo[1] = uint16_t(key) ^ 0x3333;
	return a;
}

static void check(uint64_t key, const answer& a)
{
	CHECK(a.value == float((uint32_t(key) * 31u + a.time_ms) % 100000u));
	CHECK(a.spawn_lo[0] == (uint16_t(key >> id_bits) ^ 0x5555));
	CHECK(a.spawn_lo[1] == (uint16_t(key) ^ 0x3333));
}

int main()
{
	// One thread: write, read, overwrite, generations
	{
		board b;
		answer a;
		const uint64_t key = make_key(100, 7);
		CHECK(!b.read(key, 1, a));
		CHECK(b.write(key, 1, make(key, 1000), 1000));
		CHECK(b.read(key, 1, a));
		check(key, a);
		CHECK(a.time_ms == 1000);
		CHECK(!b.read(make_key(7, 100), 1, a)); // the other direction is another pair
		CHECK(b.write(key, 1, make(key, 1200), 1200));
		CHECK(b.read(key, 1, a) && a.time_ms == 1200);
		CHECK(!b.read(key, 2, a)); // next generation: empty
		CHECK(b.write(key, 2, make(key, 50), 50));
		CHECK(b.read(key, 2, a) && a.time_ms == 50);
		CHECK(!b.read(key, 1, a));
		// A late writer of the old generation changes nothing
		CHECK(!b.write(key, 1, make(key, 60), 60));
		CHECK(b.read(key, 2, a) && a.time_ms == 50);

		// Ids beyond 65535: no other pair with the same low 16 bits
		CHECK(b.write(make_key(65636, 7), 2, make(make_key(65636, 7), 70), 70));
		CHECK(b.write(make_key(1048575, 1048575), 2, make(make_key(1048575, 1048575), 80), 80));
		CHECK(b.read(key, 2, a) && a.time_ms == 50);
		CHECK(b.read(make_key(65636, 7), 2, a) && a.time_ms == 70);
		CHECK(b.read(make_key(1048575, 1048575), 2, a) && a.time_ms == 80);
		CHECK(!b.read(make_key(100, 65543), 2, a) && !b.read(make_key(1048575, 1048574), 2, a));

		// usable: age and owners
		a = make(key, 1000);
		CHECK(usable(a, 1150, 200, 100 ^ 0x5555, 7 ^ 0x3333));
		CHECK(!usable(a, 1201, 200, 100 ^ 0x5555, 7 ^ 0x3333));
		CHECK(!usable(a, 900, 200, 100 ^ 0x5555, 7 ^ 0x3333));
		CHECK(!usable(a, 1150, 200, 1, 7 ^ 0x3333));
		CHECK(!usable(a, 1150, 200, 100 ^ 0x5555, 2));
		CHECK(usable(a, 1150, 200, 0x10000u | (100 ^ 0x5555), 7 ^ 0x3333)); // only the low half is kept
		// However long the caller would wait: after half a minute an answer is none any more
		CHECK(usable(a, 1000 + board::reclaim_ms, 0x7fffffff, 100 ^ 0x5555, 7 ^ 0x3333));
		CHECK(!usable(a, 1001 + board::reclaim_ms, 0x7fffffff, 100 ^ 0x5555, 7 ^ 0x3333));
	}

	// A writer still at an older frame does not take the cell of an answer from a newer one.
	// Many pairs, so that some share a run of cells.
	{
		board b;
		answer a;
		for (uint32_t i = 0; i < 8000; ++i)
			CHECK(b.write(make_key(uint16_t(i / 100), uint16_t(i % 100)), 1, make(make_key(uint16_t(i / 100), uint16_t(i % 100)), 100016), 100016));
		for (uint32_t i = 0; i < 8000; ++i)
		{
			const uint64_t key = make_key(uint16_t(500 + i / 100), uint16_t(i % 100));
			CHECK(b.write(key, 1, make(key, 100000), 100000));
		}
		for (uint32_t i = 0; i < 8000; ++i)
			CHECK(b.read(make_key(uint16_t(i / 100), uint16_t(i % 100)), 1, a) && a.time_ms == 100016);
	}

	// More pairs than cells: writes fail cleanly, what was written reads back right
	{
		board b;
		uint32_t written = 0;
		for (uint32_t i = 0; i < 60000; ++i)
		{
			const uint64_t key = make_key(uint16_t(i / 250), uint16_t(1000 + i % 250));
			if (b.write(key, 1, make(key, 1000), 1000))
				++written;
		}
		CHECK(written > 20000 && written <= uint32_t(board::cell_count));
		CHECK(b.dropped() == 60000 - written);
		uint32_t found = 0;
		answer a;
		for (uint32_t i = 0; i < 60000; ++i)
		{
			const uint64_t key = make_key(uint16_t(i / 250), uint16_t(1000 + i % 250));
			if (b.read(key, 1, a))
			{
				check(key, a);
				++found;
			}
		}
		CHECK(found == written);

		// Half a minute later the old cells may be taken over: new pairs get in, and never under a wrong key
		uint32_t later = 0;
		for (uint32_t i = 0; i < 20000; ++i)
		{
			const uint64_t key = make_key(uint16_t(5000 + i / 250), uint16_t(i % 250));
			if (b.write(key, 1, make(key, 40000), 40000))
				++later;
		}
		CHECK(later > 15000);
		uint32_t still = 0;
		for (uint32_t i = 0; i < 60000; ++i)
		{
			const uint64_t key = make_key(uint16_t(i / 250), uint16_t(1000 + i % 250));
			if (b.read(key, 1, a))
			{
				check(key, a);
				++still;
			}
		}
		CHECK(still < found);
		for (uint32_t i = 0; i < 20000; ++i)
		{
			const uint64_t key = make_key(uint16_t(5000 + i / 250), uint16_t(i % 250));
			if (b.read(key, 1, a))
			{
				check(key, a);
				CHECK(a.time_ms == 40000);
			}
		}
	}

	// Eight writers, one reader. Writers share keys on purpose (two threads at one pair),
	// time moves on so cells are taken over, and the generation changes under the reader.
	{
		board b;
		std::atomic<bool> stop(false);
		std::atomic<uint32_t> clock(1000);
		std::atomic<uint32_t> generation(1);
		std::vector<std::thread> writers;
		for (int w = 0; w < 8; ++w)
			writers.emplace_back([&, w]
			{
				uint32_t state = 99u * uint32_t(w + 1);
				while (!stop.load(std::memory_order_relaxed))
				{
					state = state * 1664525u + 1013904223u;
					const uint64_t key = make_key(uint16_t((state >> 8) % 300), uint16_t((state >> 20) % 200));
					const uint32_t now = clock.load(std::memory_order_relaxed);
					b.write(key, generation.load(std::memory_order_relaxed), make(key, now), now);
				}
			});

		uint32_t state = 7, good = 0;
		answer a;
		for (uint32_t round = 0; round < 400000; ++round)
		{
			state = state * 1664525u + 1013904223u;
			const uint64_t key = make_key(uint16_t((state >> 8) % 300), uint16_t((state >> 20) % 200));
			if (b.read(key, generation.load(std::memory_order_relaxed), a))
			{
				check(key, a);
				++good;
			}
			if (round % 1000 == 0)
				clock.fetch_add(700, std::memory_order_relaxed);
			if (round % 100000 == 99999)
				generation.fetch_add(1, std::memory_order_relaxed);
		}
		stop.store(true);
		for (auto& writer : writers)
			writer.join();
		CHECK(good > 1000);
	}

	// Kinds by name
	{
		boards all;
		CHECK(all.find("enemy") == -1 && !all.get(0));
		CHECK(all.add("enemy") == 0 && all.add("visible") == 1 && all.add("enemy") == 0);
		CHECK(all.find("visible") == 1 && all.get(1) && !all.get(2));
		CHECK(!strcmp(all.name(1), "visible"));
		const uint32_t g = all.generation();
		answer a;
		CHECK(all.get(0)->write(5, g, make(5, 10), 10) && all.get(0)->read(5, g, a));
		CHECK(!all.get(1)->read(5, g, a));
		all.next_generation();
		CHECK(!all.get(0)->read(5, all.generation(), a));
		for (int i = 2; i < boards::max_kinds; ++i)
		{
			char name[16];
			snprintf(name, sizeof(name), "kind%d", i);
			CHECK(all.add(name) == i);
		}
		CHECK(all.add("one_too_many") == -1);
		CHECK(all.add("a_name_that_is_far_too_long_to_be_stored_here") == -1);
	}

	printf("script_answers: ok\n");
	return 0;
}
