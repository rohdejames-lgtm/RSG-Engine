// Checks src/xrGame/npc_clear_sphere.h: a sphere it calls clear must be clear by the engine's own
// test (two spheres meet if the distance of their centres is less than the sum of the radii), and
// the filter over a gathered list must give what a direct query gives. Then the gather itself:
// several threads, each writing the list of one NPC, under ThreadSanitizer.
#include "npc_clear_sphere.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

struct sphere { float x, y, z, r; };

static bool meet(const sphere& a, const sphere& b)
{
	const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z, s = a.r + b.r;
	return dx * dx + dy * dy + dz * dz < s * s;
}

static std::vector<int> query(const std::vector<sphere>& world, const sphere& q)
{
	std::vector<int> found;
	for (size_t i = 0; i < world.size(); ++i)
		if (meet(world[i], q))
			found.push_back(int(i));
	return found;
}

int main()
{
	std::mt19937 rnd(7);
	auto real = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rnd); };

	std::vector<sphere> world;
	for (int i = 0; i < 400; ++i)
		world.push_back({ real(-100, 100), real(-2, 2), real(-100, 100), real(.1f, 1.5f) });

	// NPCs walking through it, asking every frame
	int skipped = 0, asked = 0;
	for (int n = 0; n < 200; ++n)
	{
		npc_clear_sphere known;
		sphere q = { real(-90, 90), 0, real(-90, 90), 0 };
		const float vx = real(-5, 5), vz = real(-5, 5);
		uint32_t now = n & 1 ? 4294966000u : 1000u; // the clock may wrap
		for (int frame = 0; frame < 600; ++frame, now += 16)
		{
			q.x += vx * .016f;
			q.z += vz * .016f;
			q.r = real(.5f, 2.6f);
			const uint32_t max_age = 500;
			++asked;
			if (known.covers(q.x, q.y, q.z, q.r, now, max_age))
			{
				CHECK(query(world, q).empty());
				++skipped;
				continue;
			}
			if (!known.worth_trying(now, max_age))
				continue;
			sphere wide = q;
			wide.r += npc_clear_sphere::margin();
			if (query(world, wide).empty())
				known.set_clear(wide.x, wide.y, wide.z, wide.r, now);
			else
				known.set_crowded(now);
		}
	}
	CHECK(skipped > asked / 10);

	// Age, and off
	npc_clear_sphere one;
	CHECK(!one.covers(0, 0, 0, 1, 0, 500) && one.worth_trying(0, 500));
	one.set_clear(0, 0, 0, 3, 100);
	CHECK(one.covers(1, 0, 0, 1, 599, 500) && !one.covers(1, 0, 0, 1, 600, 500));
	CHECK(!one.covers(0, 0, 0, 1, 100, 0));
	CHECK(!one.covers(0, 0, 0, 3.5f, 100, 500) && !one.covers(2.1f, 0, 0, 1, 100, 500));
	one.set_crowded(100);
	CHECK(!one.covers(0, 0, 0, 1, 101, 500) && !one.worth_trying(599, 500) && one.worth_trying(600, 500));
	one.reset();
	CHECK(one.worth_trying(101, 500));

	// The gather: wide lists on four threads, then the exact spheres taken from them
	const float gather_margin = .5f, additional_radius = 2.f;
	struct npc { sphere asked; float wide; std::vector<int> list; };
	std::vector<npc> npcs(60);
	int from_list = 0;
	for (int frame = 0; frame < 50; ++frame)
	{
		for (npc& i : npcs)
			i.asked = { real(-90, 90), 0, real(-90, 90), real(.5f, 2.6f) };
		std::atomic<size_t> next(0);
		std::vector<std::thread> threads;
		for (int t = 0; t < 4; ++t)
			threads.emplace_back([&]
			{
				for (size_t i; (i = next++) < npcs.size();)
				{
					sphere wide = npcs[i].asked;
					wide.r += additional_radius + gather_margin;
					npcs[i].wide = wide.r;
					npcs[i].list = query(world, wide);
				}
			});
		for (std::thread& t : threads)
			t.join();
		for (const npc& i : npcs)
			for (float more : { 0.f, additional_radius })
			{
				sphere q = i.asked;
				q.x += real(-.1f, .1f);
				q.z += real(-.1f, .1f);
				q.r += more;
				if (!npc_clear_sphere::within(q.x - i.asked.x, q.y - i.asked.y, q.z - i.asked.z, q.r, i.wide))
					continue;
				std::vector<int> filtered;
				for (int o : i.list)
					if (meet(world[o], q))
						filtered.push_back(o);
				CHECK(filtered == query(world, q));
				++from_list;
			}
	}
	CHECK(from_list == 50 * 60 * 2);
	printf("npc_update: ok, %d of %d queries known clear, %d lists from the gather\n", skipped, asked, from_list);
	return 0;
}
