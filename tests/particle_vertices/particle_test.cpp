// The real sprite code, filled once in draw order as before and once by workers with the "render thread"
// drawing at the same time. Vertices and the smoothed particle state must be the same to the bit.
#include "stubs.h"
#include "ClaimedJobs.h"
// Both in a namespace: the types of the arguments are global, functions there would be found from both
namespace now {
#include "stream.inc"
}
using now::ParticleRenderStream;
namespace old {
#include "stream_old.inc"
}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

struct Effect { CPEDef def; CParticleEffect pe; std::vector<PAPI::Particle> p; };
struct Item { u32 first; u32 visible; };

static std::vector<Effect> make(u32 effects, u32 max_sprites, u32 seed)
{
	std::mt19937 rng(seed);
	auto f = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
	std::vector<Effect> list(effects);
	for (Effect& e : list)
	{
		e.def.m_Flags.f = rng() & 31;
		e.def.m_VelocityScale.set(.1f, .2f, 0);
		e.def.m_APDefaultRotation.set(.3f, .7f, 0);
		e.pe.m_RT_Flags.f = rng() & (4 | 16);
		e.pe.m_XFORM.setXYZ(Fvector{ 0, f(-3, 3), 0 });
		e.pe.m_XFORM.c.set(f(-20, 20), f(-2, 2), f(-20, 20));
		e.p.resize(1 + rng() % max_sprites);
		for (auto& m : e.p)
		{
			memset(&m, 0, sizeof(m));
			m.rot.x = f(-3, 3);
			// now and then a sprite far beyond the fog: it alone is not drawn
			m.pos.set(f(-5, 5), f(-5, 5), rng() % 2000 ? f(-5, 5) : 5000.f);
			m.posI = m.pos;
			m.posI.x += .5f;
			if (rng() % 8) m.vel.set(f(-2, 2), f(-2, 2), f(-2, 2));
			m.size.set(f(.1f, 2), f(.1f, 2), 0);
			m.colorR = f(0, 1); m.colorG = f(0, 1); m.colorB = f(0, 1); m.colorA = f(0, 1);
			m.frame = u16(rng() % 64 * 255);
		}
	}
	for (Effect& e : list) e.pe.m_Def = &e.def;
	return list;
}

using clock_type = std::chrono::steady_clock;
static double us(clock_type::time_point a) { return std::chrono::duration<double, std::micro>(clock_type::now() - a).count(); }

int main(int argc, char** argv)
{
	Device.fTimeDelta = .016f;
	Device.vCameraPosition.set(1, 2, 3);
	Device.vCameraDirection.set(0, 0, 1);
	Device.vCameraTop.set(0, 1, 0);
	Device.vCameraRight.set(1, 0, 0);
	env_desc.fog_distance = 300;

	if (argc > 1)
	{
		// cost of a sprite, and of copying a finished one
		auto list = make(200, 100, 1);
		u32 sprites = 0;
		for (auto& e : list) sprites += u32(e.p.size());
		std::vector<FVF::LIT> out(sprites * 4), copy(sprites * 4);
		double fill = 1e9, mem = 1e9;
		for (int n = 0; n < 200; ++n)
		{
			auto t = clock_type::now();
			u32 at = 0;
			for (auto& e : list) { ParticleRenderStream(&out[at], u32(e.p.size()), e.p.data(), &e.pe, false); at += u32(e.p.size()) * 4; }
			fill = std::min(fill, us(t));
			t = clock_type::now();
			memcpy(copy.data(), out.data(), out.size() * sizeof(FVF::LIT));
			mem = std::min(mem, us(t));
		}
		printf("%u sprites: fill %.0f us (%.1f ns each), copy %.0f us\n", sprites, fill, fill * 1000 / sprites, mem);
		return 0;
	}

	ClaimedJobs jobs;
	u32 by_worker = 0, by_main = 0;
	for (u32 round = 0; round < 60; ++round)
	{
		auto before = make(1 + round * 5, 60, round), after = before;
		for (u32 i = 0; i < after.size(); ++i) { before[i].pe.m_Def = &before[i].def; after[i].pe.m_Def = &after[i].def; }
		u32 total = 0;
		std::vector<Item> items;
		for (auto& e : after) { items.push_back({ total, 0 }); total += u32(e.p.size()) * 4; }
		std::vector<FVF::LIT> expected(total), prepared(total), drawn(total);

		// two draws, as for an effect that is both in the sorted and the distortion list
		for (int draw = 0; draw < 2; ++draw)
			for (u32 i = 0; i < before.size(); ++i)
				if (!ParticleRenderStream(&expected[items[i].first], u32(before[i].p.size()), before[i].p.data(), &before[i].pe, false))
					memset(&expected[items[i].first], 0, before[i].p.size() * 4 * sizeof(FVF::LIT));

		jobs.reset(u32(items.size()));
		std::vector<std::thread> workers;
		const auto start_workers = [&]
		{
			for (u32 w = 0; w < 1 + round % 3; ++w)
				workers.emplace_back([&] { jobs.work([&](u32 i)
				{
					items[i].visible = ParticleRenderStream(&prepared[items[i].first], u32(after[i].p.size()), after[i].p.data(), &after[i].pe, false);
				}); });
		};
		// early, or when a third of the effects is already drawn
		const u32 late = round % 2 ? u32(after.size()) / 3 : 0;
		if (!late) start_workers();
		if (round % 4 == 0) std::this_thread::sleep_for(std::chrono::microseconds(300));
		// r2_particles_direct: a tinted effect is written once more with its state kept, which must give the same sprites
		{
			auto again = make(20, 60, 5000 + round);
			for (Effect& e : again)
			{
				e.pe.m_Def = &e.def;
				std::vector<FVF::LIT> one(e.p.size() * 4), two(e.p.size() * 4);
				const u32 seen = ParticleRenderStream(one.data(), u32(e.p.size()), e.p.data(), &e.pe, false);
				const auto state = e.p;
				CHECK(seen == ParticleRenderStream(two.data(), u32(e.p.size()), e.p.data(), &e.pe, true));
				CHECK(!memcmp(one.data(), two.data(), one.size() * sizeof(FVF::LIT)) && !memcmp(state.data(), e.p.data(), state.size() * sizeof(PAPI::Particle)));
			}
		}
		for (int draw = 0; draw < 2; ++draw)
			for (u32 i = 0; i < after.size(); ++i)
			{
				if (late && !draw && i == late) start_workers();
				FVF::LIT* to = &drawn[items[i].first];
				const u32 count = u32(after[i].p.size());
				u32 visible;
				if (!draw && !jobs.claim(i))
				{
					jobs.wait(i);
					++by_worker;
					visible = items[i].visible;
					memcpy((void*)to, &prepared[items[i].first], count * 4 * sizeof(FVF::LIT));
				}
				else
				{
					by_main += !draw;
					visible = ParticleRenderStream(to, count, after[i].p.data(), &after[i].pe, false);
				}
				if (!visible)
					memset((void*)to, 0, count * 4 * sizeof(FVF::LIT));
			}
		jobs.cancel();
		for (auto& w : workers) w.join();
		CHECK(!memcmp(expected.data(), drawn.data(), total * sizeof(FVF::LIT)));
		for (u32 i = 0; i < after.size(); ++i)
			CHECK(!memcmp(before[i].p.data(), after[i].p.data(), after[i].p.size() * sizeof(PAPI::Particle)));
	}
	CHECK(by_worker && by_main);

	// beside the code before: the same vertices and state while everything is before the fog. With a sprite beyond it the
	// old code drew nothing; now the others are drawn as if the far one were not there
	u32 same = 0, kept = 0;
	for (u32 round = 0; round < 60; ++round)
	{
		auto now = make(100, 60, 1000 + round);
		for (Effect& e : now)
		{
			e.pe.m_Def = &e.def;
			if (!(e.pe.m_RT_Flags.f & 4)) e.pe.m_XFORM.identity();
			auto p = e.p, near_ones = e.p;
			const u32 count = u32(p.size());
			const auto beyond = [&](PAPI::Particle m)
			{
				Fvector w = m.pos;
				if (e.pe.m_RT_Flags.f & 4) e.pe.m_XFORM.transform_tiny(w, m.pos);
				return w.distance_to_sqr(Device.vCameraPosition) > 1000.f * 1000.f; // the smoothed place is far as well
			};
			std::vector<FVF::LIT> a(count * 4), b(count * 4), c(count * 4);
			const u32 visible = ParticleRenderStream(a.data(), count, e.p.data(), &e.pe, false);
			const bool left_out = old::ParticleRenderStream(b.data(), count, p.data(), &e.pe, false);
			if (visible == count)
			{
				CHECK(!left_out && !memcmp(a.data(), b.data(), count * 4 * sizeof(FVF::LIT)));
				CHECK(!memcmp(p.data(), e.p.data(), count * sizeof(PAPI::Particle)));
				++same;
				continue;
			}
			CHECK(left_out);
			near_ones.erase(std::remove_if(near_ones.begin(), near_ones.end(), beyond), near_ones.end());
			CHECK(near_ones.size() == visible);
			CHECK(!old::ParticleRenderStream(c.data(), visible, near_ones.data(), &e.pe, false));
			for (u32 i = 0, k = 0; i < count; ++i)
			{
				const FVF::LIT nothing[4] = {};
				if (memcmp(&a[i * 4], nothing, sizeof(nothing)))
				{
					CHECK(!memcmp(&a[i * 4], &c[k * 4], sizeof(nothing)));
					++k;
				}
				else
					CHECK(beyond(e.p[i]));
				kept += i + 1 == count ? k : 0;
			}
		}
	}
	CHECK(same && kept);
	printf("%u effects before the fog as by the old code; %u sprites drawn that a far one had hidden\n", same, kept);

	// cancelled before the end: nothing runs after the join, every job was done at most once
	for (u32 round = 0; round < 300; ++round)
	{
		std::vector<int> done(100);
		jobs.reset(100);
		std::thread worker([&] { jobs.work([&](u32 i) { ++done[i]; }); });
		for (u32 i = 0; i < 10; ++i)
			if (jobs.claim(i)) { ++done[i]; jobs.finish(i); } else jobs.wait(i);
		jobs.cancel();
		worker.join();
		for (u32 i = 0; i < 100; ++i) CHECK(done[i] <= 1 && (i >= 10 || done[i] == 1));
	}
	printf("particle vertices: same vertices and state, %u effects by workers, %u by the render thread\n", by_worker, by_main);
}
