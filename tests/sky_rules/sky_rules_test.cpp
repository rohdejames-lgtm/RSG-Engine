// Plays days, forced changes and blowouts with loads that take time, and checks what would be drawn
#include "../../src/Layers/xrRender/sky_rules.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <vector>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); failures++; } } while (0)

struct frame { int sky; float time; };

struct player
{
	std::map<int, int> done_at; // sky: time its load ends
	std::map<int, int> used;
	std::pair<int, int> held{-1, -1};
	int now = 0, load_ms = 80, reads = 0, waits = 0, held_frames = 0;

	bool ready(int s) { auto it = done_at.find(s); return it != done_at.end() && it->second <= now; }
	void want(int s) { used[s] = now; if (!done_at.count(s)) { done_at[s] = now + load_ms; reads++; } }
	// returns the pair drawn
	std::pair<int, int> draw(int a, int b, bool covered)
	{
		const bool w = ready(a) && ready(b);
		const bool h = held.first >= 0 && ready(held.first) && ready(held.second);
		want(a); want(b);
		const sky_rules::show s = sky_rules::choose(w, h, covered);
		if (s == sky_rules::show::held)
		{
			held_frames++;
			used[held.first] = used[held.second] = now;
		}
		else
		{
			if (s == sky_rules::show::wait) { waits++; done_at[a] = done_at[b] = now; }
			held = {a, b};
		}
		CHECK(ready(held.first) && ready(held.second)); // never a sky that is not there
		sweep();
		return held;
	}
	void sweep()
	{
		int oldest = -1; unsigned age = 0; unsigned long long bytes = 0;
		for (auto& d : done_at)
		{
			if (d.second > now || used[d.first] >= now) continue;
			bytes += 33ull << 20;
			if (oldest < 0 || unsigned(now - used[d.first]) > age) { oldest = d.first; age = now - used[d.first]; }
		}
		if (oldest >= 0 && sky_rules::unload(age, bytes)) done_at.erase(oldest);
	}
};

int main()
{
	using sky_rules::show;
	CHECK(sky_rules::choose(true, false, true) == show::wanted);
	CHECK(sky_rules::choose(true, true, false) == show::wanted);
	CHECK(sky_rules::choose(false, true, false) == show::held);
	CHECK(sky_rules::choose(false, false, false) == show::wait);
	CHECK(sky_rules::choose(false, true, true) == show::wait); // the sky of the last level never shows behind a load

	const auto time_of = [](const frame* f) { return f->time; };
	std::vector<frame> store_a, store_b;
	for (int i = 0; i < 24; i++) { store_a.push_back({i, i * 3600.f}); store_b.push_back({100 + i, i * 3600.f}); }
	std::vector<frame*> a, b;
	for (frame& f : store_a) a.push_back(&f);
	for (frame& f : store_b) b.push_back(&f);
	const auto next = [&](std::vector<frame*>& l, frame* c) { return sky_rules::next(&l[0], l.size(), c, c->time, time_of); };
	CHECK(next(a, a[3]) == a[4]);
	CHECK(next(a, a[23]) == a[0]); // midnight
	CHECK(next(b, a[3]) == b[4]); // another weather goes on after it
	CHECK(next(b, a[23]) == b[0]);

	// Ten days at a keyframe per 6 minutes, another weather every few hours: never held, never waited for
	{
		player p;
		std::mt19937 rnd(1);
		std::vector<frame*>* weather = &a;
		frame *c0 = a[0], *c1 = a[1];
		p.draw(c0->sky, c1->sky, true);
		for (int key = 0; key < 240; key++)
		{
			if (rnd() % 4 == 0) weather = weather == &a ? &b : &a; // unforced: from the next keyframe on
			for (int t = 0; t < 360000; t += 1000)
			{
				p.now += 1000;
				p.want(next(*weather, c1)->sky);
				const auto shown = p.draw(c0->sky, c1->sky, false);
				CHECK(shown.first == c0->sky && shown.second == c1->sky);
			}
			c0 = c1;
			c1 = next(*weather, c1);
		}
		CHECK(p.waits == 1 && p.held_frames == 0);
		CHECK(p.done_at.size() <= 4);
	}

	// Forced changes at random, 10 ms per frame: the old pair until the new one is there, no wait
	{
		player p;
		std::mt19937 rnd(2);
		int x = 0, y = 1;
		p.draw(x, y, true);
		std::pair<int, int> last{x, y};
		int since = 0;
		for (int i = 0; i < 200000; i++)
		{
			p.now += 10;
			since += 10;
			if (rnd() % 300 == 0) { x = rnd() % 600; y = rnd() % 600; since = 0; }
			const auto shown = p.draw(x, y, false);
			CHECK(shown == std::make_pair(x, y) || shown == last);
			if (since > p.load_ms) CHECK(shown == std::make_pair(x, y));
			last = shown;
		}
		CHECK(p.waits == 1);
		CHECK(p.held_frames > 0);
	}

	// Back and forth between two weathers within a minute reads each file once
	{
		player p;
		p.draw(1, 2, true);
		for (int i = 0; i < 6000; i++)
		{
			p.now += 100;
			(i / 200) % 2 ? p.draw(3, 4, false) : p.draw(1, 2, false);
		}
		CHECK(p.reads == 4);
	}

	// A night slept through: a keyframe per half second. What is unused stays within the limit
	{
		player p;
		size_t most = 0;
		p.draw(0, 1, true);
		for (int i = 0; i < 3000; i++)
		{
			p.now += 100;
			p.draw(i / 5, i / 5 + 1, false);
			if (p.now > 20000 && p.done_at.size() > most) most = p.done_at.size();
		}
		printf("sleep: at most %zu skies loaded\n", most);
		CHECK(most <= 26); // ten seconds of keyframes, the pair and those loading
	}

	CHECK(!sky_rules::unload(10000, 1ull << 40));
	CHECK(sky_rules::unload(10001, 1ull << 40));
	CHECK(!sky_rules::unload(60000, 100));
	CHECK(sky_rules::unload(60001, 0));
	printf(failures ? "%d FAILED\n" : "sky_rules: ok\n", failures);
	return failures != 0;
}
