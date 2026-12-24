// Checks src/xrGame/ai_counters_core.h: nothing is lost when several threads count at once.
#include "ai_counters_core.h"
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

int main()
{
	ai_counters::table t;
	ai_counters::totals sum;
	memset(&sum, 0, sizeof(sum));

	std::vector<std::thread> threads;
	for (int i = 0; i < 4; ++i)
		threads.emplace_back([&t, i]
		{
			for (int n = 0; n < 100000; ++n)
				t.add(ai_counters::kind(n % ai_counters::kind_count), uint64_t(i + 1));
		});
	// A reader that takes while the others count
	for (int n = 0; n < 100; ++n)
	{
		ai_counters::totals part;
		t.take(part);
		for (int k = 0; k < ai_counters::kind_count; ++k)
		{
			sum.calls[k] += part.calls[k];
			sum.ticks[k] += part.ticks[k];
		}
	}
	for (auto& th : threads)
		th.join();
	ai_counters::totals part;
	t.take(part);
	uint64_t calls = 0, ticks = 0;
	for (int k = 0; k < ai_counters::kind_count; ++k)
	{
		calls += sum.calls[k] + part.calls[k];
		ticks += sum.ticks[k] + part.ticks[k];
	}
	CHECK(calls == 400000);
	CHECK(ticks == 100000ull * (1 + 2 + 3 + 4));

	t.take(part);
	CHECK(part.calls[0] == 0);

	ai_counters::totals one;
	memset(&one, 0, sizeof(one));
	one.calls[ai_counters::enemy_script] = 2170;
	one.ticks[ai_counters::enemy_script] = 280000; // 280 ms at 1 MHz
	char line[256];
	ai_counters::format(line, sizeof(line), ai_counters::enemy_script, one, 1000000, 10);
	CHECK(strstr(line, "enemy_script"));
	CHECK(strstr(line, "217.0 calls/frame"));
	CHECK(strstr(line, "28.000 ms/frame"));
	printf("ai_counters: ok\n");
	return 0;
}
