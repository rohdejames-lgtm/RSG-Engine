// xrCore/load_batch.h: every item once, never more jobs than allowed, each group is done by itself, cancel calls the
// rest off and leaves no job, items are let go on the thread that asks.
// xrGame/spawn_split.h: what needs no file goes at once, but never ahead of its parent or an older spawn it belongs to.
#include "../../src/xrCore/load_batch.h"
#include "../../src/xrGame/spawn_split.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

typedef std::shared_ptr<int> item; // counted like ref_texture

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static std::vector<std::thread> threads;
static const auto start = [](const auto& job) { threads.emplace_back(job); };
static void join() { for (auto& t : threads) t.join(); threads.clear(); }
static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

struct spawn { unsigned short id, parent; bool waits; };
static void split(std::vector<spawn> events, const std::vector<int>& ready_ids, const std::vector<int>& rest_ids)
{
	std::vector<spawn> ready;
	split_ready_spawns(events, ready, (unsigned short)0xffff, [](const spawn& s) { return s.waits; });
	CHECK(ready.size() == ready_ids.size() && events.size() == rest_ids.size());
	for (size_t i = 0; i < ready.size(); ++i) CHECK(ready[i].id == ready_ids[i]);
	for (size_t i = 0; i < events.size(); ++i) CHECK(events[i].id == rest_ids[i]);
}

int main()
{
	for (int round = 0; round < 300; ++round)
	{
		std::atomic<int> now{0}, most{0};
		auto batch = std::make_shared<load_batch<item>>(3, [&](const item& i)
		{
			const int n = ++now;
			for (int m = most; n > m && !most.compare_exchange_weak(m, n);) {}
			++*i;
			if (round % 3 == 0)
				std::this_thread::yield();
			--now;
		});
		std::vector<item> items;
		for (int i = 0; i < 50; ++i)
		{
			items.push_back(std::make_shared<int>(0));
			batch->add(1 + i % 2, items.back(), start);
		}
		while (!batch->done(1) || !batch->done(2))
			std::this_thread::yield();
		CHECK(most <= 3);
		batch->done(0);
		for (auto& i : items)
			CHECK(*i == 1 && i.use_count() == 1);
		join();
	}
	{ // the first group is done while the second is still being read; without an owner the jobs go on
		std::atomic<int> read{0};
		std::atomic<bool> go{false};
		auto batch = std::make_shared<load_batch<item>>(2, [&](const item& i) { while (*i && !go) nap(1); ++read; });
		for (int i = 0; i < 10; ++i)
			batch->add(1 + i / 5, std::make_shared<int>(i / 5), start);
		while (!batch->done(1))
			nap(1);
		CHECK(!batch->done(2) && batch->done(3));
		batch.reset();
		go = true;
		join();
		CHECK(read == 10);
	}
	{ // cancel: the files begun are finished, no other is begun
		std::atomic<int> read{0};
		auto batch = std::make_shared<load_batch<item>>(2, [&](const item&) { nap(30); ++read; });
		std::vector<item> items;
		for (int i = 0; i < 100; ++i)
		{
			items.push_back(std::make_shared<int>(0));
			batch->add(1, items.back(), start);
		}
		nap(40);
		batch->cancel();
		const int then = read;
		CHECK(then < 20);
		for (auto& i : items)
			CHECK(i.use_count() == 1);
		batch->add(1, std::make_shared<int>(0), start);
		join();
		CHECK(read == then);
	}
	const unsigned short none = 0xffff;
	split({}, {}, {});
	split({{1, none, true}, {2, 1, false}, {50, 40, false}, {3, none, false}}, {50, 3}, {1, 2}); // NPC with item, bolt, another
	split({{1, none, false}, {2, 1, true}, {3, 2, false}}, {}, {1, 2, 3}); // an item waits: its owner too
	split({{5, 0, true}, {6, 0, false}, {7, none, false}}, {7}, {5, 6}); // for the same owner in the old order
	split({{8, none, true}, {8, none, false}}, {}, {8, 8}); // the same object twice
	split({{1, none, false}, {2, none, true}, {3, 1, false}, {4, 3, false}, {4, 2, false}}, {}, {1, 2, 3, 4, 4});
	puts("load_batch: all passed");
}
