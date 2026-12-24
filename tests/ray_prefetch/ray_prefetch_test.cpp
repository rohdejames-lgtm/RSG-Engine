// mt_bullets_rays: the scheme around src/xrCDB/ray_prefetch.h, with a stand-in level mesh.
// A pass that takes hits traced ahead must produce what the plain serial pass produces, also when a "script"
// changes bullets in the middle of the pass, and the tracing ahead must be free of races (thread sanitizer).
#include "ray_prefetch.h"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

struct Hit { float range; int id; bool operator==(const Hit& o) const { return range == o.range && id == o.id; } };
typedef std::vector<Hit> Hits;

struct Ray { float start[3], dir[3], range; unsigned flags; };

// The level mesh: a pure function of the ray, bit for bit (so -0 and +0 differ, like a real ray/box test)
static std::atomic<unsigned> g_mesh_queries{0};
static void mesh_query(Hits& out, const Ray& r)
{
	++g_mesh_queries;
	out.clear();
	uint32_t h = 2166136261u;
	const unsigned char* p = reinterpret_cast<const unsigned char*>(&r);
	for (size_t i = 0; i < sizeof(Ray); ++i) h = (h ^ p[i]) * 16777619u;
	for (unsigned i = 0, n = h % 4; i < n; ++i) { h = h * 1664525u + 1013904223u; out.push_back({r.range * float(h % 1000) / 1000.f, int(h >> 8)}); }
}

struct Bullet { float pos[3], vel[3]; int left; };

static bool first_ray(Ray& r, const Bullet& b, float dt)
{
	const float speed = std::sqrt(b.vel[0] * b.vel[0] + b.vel[1] * b.vel[1] + b.vel[2] * b.vel[2]);
	if (speed < 1.f) return false;
	for (int i = 0; i < 3; ++i) { r.start[i] = b.pos[i]; r.dir[i] = b.vel[i] / speed; }
	r.range = speed * dt; r.flags = 7;
	return true;
}

struct Pass
{
	std::vector<Bullet> bullets;
	std::vector<ray_prefetch_slot<Hits>> slots;
	std::vector<Hit> log; // every hit applied, in order: what the game would see
	unsigned taken = 0;

	void trace_ahead(float dt)
	{
		slots.resize(bullets.size());
		std::atomic<size_t> next{0};
		const auto work = [&]
		{
			for (size_t i = next.fetch_add(1); i < bullets.size(); i = next.fetch_add(1))
			{
				ray_prefetch_slot<Hits>& slot = slots[i];
				slot.ready = false;
				Ray r;
				if (!first_ray(r, bullets[i], dt)) continue;
				mesh_query(slot.hits, r);
				slot.key.set(r.start, r.dir, r.range, r.flags);
				slot.ready = true;
			}
		};
		std::vector<std::thread> pool;
		for (int i = 0; i < 3; ++i) pool.emplace_back(work);
		work();
		for (std::thread& t : pool) t.join();
	}

	// The serial pass, in the old order (last bullet first). script: something changes other bullets mid-pass
	void run(float dt, bool ahead, bool script)
	{
		if (ahead) trace_ahead(dt);
		Hits live;
		for (size_t n = bullets.size(); n-- > 0;)
		{
			Bullet& b = bullets[n];
			for (int step = 0; step < 3 && b.left > 0; ++step)
			{
				Ray r;
				if (!first_ray(r, b, dt)) break;
				ray_prefetch_key asked; asked.set(r.start, r.dir, r.range, r.flags);
				Hits* hits = ahead ? slots[n].take(asked) : nullptr;
				if (hits) ++taken; else { mesh_query(live, r); hits = &live; }
				for (const Hit& h : *hits) log.push_back(h);
				// the hit changes the bullet: its next ray depends on this one
				for (int i = 0; i < 3; ++i) { b.pos[i] += r.dir[i] * r.range; b.vel[i] *= hits->empty() ? 1.f : -.75f; }
				--b.left;
			}
			if (script && (n % 5 == 0) && n >= 2)
			{
				bullets[n - 1].vel[0] += 3.f; // a lower bullet, not processed yet: its traced ray is now wrong
				bullets[n - 2].pos[1] = -bullets[n - 2].pos[1]; // sign only: still another ray
			}
		}
	}
};

static std::vector<Bullet> make(unsigned count)
{
	std::vector<Bullet> v;
	uint32_t s = 12345;
	const auto rnd = [&] { s = s * 1664525u + 1013904223u; return float(s >> 8) / float(1 << 24); };
	for (unsigned i = 0; i < count; ++i)
	{
		Bullet b{{rnd() * 100.f, rnd() * 10.f, rnd() * 100.f}, {rnd() * 800.f - 400.f, rnd() * 20.f, rnd() * 800.f - 400.f}, 3};
		if (i % 11 == 0) b.vel[0] = b.vel[1] = b.vel[2] = 0.f; // spent
		if (i % 7 == 0) b.pos[1] = 0.f; // a zero whose sign the script flips
		v.push_back(b);
	}
	return v;
}

int main()
{
	{ // the key: by bits
		ray_prefetch_key a, b; const float s[3] = {1, 0.f, 3}, d[3] = {0, 1, 0}, s2[3] = {1, -0.f, 3};
		a.set(s, d, 5.f, 7); b.set(s, d, 5.f, 7); CHECK(a.same(b));
		b.set(s2, d, 5.f, 7); CHECK(!a.same(b)); // -0 is another ray
		b.set(s, d, 5.f, 6); CHECK(!a.same(b));
		ray_prefetch_slot<Hits> slot; CHECK(!slot.take(a)); // nothing traced
		slot.key = a; slot.ready = true; CHECK(!slot.take(b)); CHECK(slot.take(a) == &slot.hits); CHECK(!slot.take(a)); // once
	}
	for (int script = 0; script < 2; ++script)
	{
		for (int frame_set = 0; frame_set < 20; ++frame_set)
		{
			Pass plain, ahead;
			plain.bullets = ahead.bullets = make(64 + frame_set * 37);
			for (int frame = 0; frame < 3; ++frame)
			{
				plain.run(.016f, false, script != 0);
				ahead.run(.016f, true, script != 0);
			}
			CHECK(plain.log == ahead.log);
			CHECK(ahead.taken > 0);
			if (script) CHECK(ahead.taken < ahead.bullets.size() * 3); // some traced rays were refused
		}
	}
	printf("%u mesh queries\n", g_mesh_queries.load());
	puts(failed ? "FAILED" : "all passed");
	return failed != 0;
}
