#include "xrCore/thread_plan.h"
#include "xrEngine/frame_log_core.h"
#include "xrEngine/job_thread.h"
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <string>
#include <thread>
#undef assert
#define assert(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

using namespace CPU::Detail;
typedef HybridDetect::PROCESSOR_INFO cpu;

static void core(cpu& c, KAFFINITY mask, int kind = 0, WORD group = 0)
{
	HybridDetect::CORE_INFO i;
	i.efficiencyClass = BYTE(kind);
	i.processors.push_back({mask, group});
	c.cores.push_back(i);
}
static void cache(cpu& c, DWORD mb, KAFFINITY mask)
{
	HybridDetect::CACHE_INFO i;
	i.size = mb << 20;
	i.processors.push_back({mask, 0});
	c.l3Caches.push_back(i);
}
// second = distance to the second thread of a core, 0 = none
static void cores(cpu& c, int first, int count, int second, int kind = 0)
{
	for (int i = first; i < first + count; ++i)
		core(c, KAFFINITY(1) << i | (second ? KAFFINITY(1) << (i + second) : 0), kind);
}

static void plans()
{
	const KAFFINITY a = 0x3F03F, b = 0xFC0FC0, all = 0xFFFFFF; // masks from the log of the 5900X
	cpu r9;
	cores(r9, 0, 12, 12);
	cache(r9, 32, a);
	cache(r9, 32, b);
	auto p = PlanThreadPair(r9, all, 1);
	assert(p.main == a && p.game == b && p.separate && p.domains == 2);
	p = PlanThreadPair(r9, all, 2);
	assert(p.main == a && p.game == a && !p.separate);
	p = PlanThreadPair(r9, all, 0);
	assert(!p.main && !p.game);
	// The process was started on some processors only: never leave them
	p = PlanThreadPair(r9, 0x41, 1);
	assert(p.main == 1 && p.game == 0x40 && p.separate);
	p = PlanThreadPair(r9, 0x41, 2);
	assert(!p.main && !p.game); // one processor per cache: both threads on both, which is all there is
	p = PlanThreadPair(r9, 3, 1);
	assert(!p.main && !p.game && !p.separate);
	p = PlanThreadPair(r9, 0, 1);
	assert(!p.main && !p.game);

	cpu one; // one CCD
	cores(one, 0, 8, 8);
	cache(one, 32, 0xFFFF);
	for (int mode = 1; mode <= 2; ++mode)
	{
		p = PlanThreadPair(one, 0xFFFF, mode);
		assert(!p.main && !p.game && !p.separate && p.domains == 1);
	}

	cpu x3d; // 7950X3D with the large cache on the second CCD
	cores(x3d, 0, 16, 16);
	cache(x3d, 32, 0x00FF00FF);
	cache(x3d, 96, 0xFF00FF00);
	p = PlanThreadPair(x3d, 0xFFFFFFFF, 1);
	assert(p.main == 0xFF00FF00 && p.game == 0x00FF00FF);
	p = PlanThreadPair(x3d, 0xFFFFFFFF, 2);
	assert(p.main == 0xFF00FF00 && p.game == p.main);

	cpu intel; // 8 P-cores with two threads, 16 E-cores, one L3; two low-power cores without L3
	cores(intel, 0, 8, 8, 1);
	cores(intel, 16, 16, 0, 0);
	cores(intel, 32, 2, 0, 0);
	cache(intel, 36, 0xFFFFFFFF);
	for (int mode = 1; mode <= 2; ++mode)
	{
		p = PlanThreadPair(intel, 0x3FFFFFFFFull, mode);
		assert(p.main == 0xFFFF && p.game == 0xFFFF && !p.separate);
	}
	// Only E-cores allowed
	p = PlanThreadPair(intel, 0xFF0000, 1);
	assert(!p.main && !p.game);

	cpu zen5c; // 4 fast cores and 8 compact cores, each kind with its own L3
	cores(zen5c, 0, 4, 12, 1);
	cores(zen5c, 4, 8, 12, 0);
	cache(zen5c, 16, 0xF00F);
	cache(zen5c, 8, 0xFF0FF0);
	p = PlanThreadPair(zen5c, 0xFFFFFF, 1);
	assert(p.main == 0xF00F && p.game == 0xF00F && !p.separate);

	cpu no_cache; // Windows names no L3
	cores(no_cache, 0, 4, 0);
	p = PlanThreadPair(no_cache, 0xF, 1);
	assert(!p.main && !p.game);
	cpu groups; // more than 64 processors
	core(groups, 1, 0, 0);
	core(groups, 1, 0, 1);
	p = PlanThreadPair(groups, 1, 1);
	assert(!p.main && !p.game && !p.domains);

	signed char number[64];
	CacheOfProcessors(r9, number);
	assert(number[0] == 0 && number[17] == 0 && number[6] == 1 && number[23] == 1 && number[24] == -1);
}

static frame_log::stamps ramp(int main_cache, int game_cache)
{
	// start 1000, objects 100, FrameMove 3000, prepare 200, render 4000 (End 500), waits 300 + 700; game 5000 from launch + 50
	frame_log::stamps s = {};
	s.start = 1000;
	s.update = 1100;
	s.prepare = 4100;
	s.launch = 4300;
	s.render[0] = 4310;
	s.render[1] = 8310;
	s.present[0] = 7800;
	s.present[1] = 8300;
	s.joined_bones = 8610;
	s.joined = 9310;
	const unsigned long long g[] = {4350, 4400, 7400, 8000, 9000, 9350};
	std::copy(g, g + 6, s.game);
	s.task[frame_log::stamps::bones][0] = 4200;
	s.task[frame_log::stamps::bones][1] = 5200;
	s.main_cache = main_cache;
	s.game_cache = game_cache;
	return s;
}

static bool near_to(float a, double b) { return std::fabs(a - b) < 1e-4; }

static void log_table()
{
	using namespace frame_log;
	table t;
	t.add(ramp(0, 1), 9400, 0.001);
	assert(near_to(t.mean(frame), 8.4) && near_to(t.mean(frame_move), 3.0) && near_to(t.mean(destroy), 0.1));
	assert(near_to(t.mean(render_time), 4.0) && near_to(t.mean(present_time), 0.5) && near_to(t.mean(limit), 0.01));
	assert(near_to(t.mean(wait_bones), 0.3) && near_to(t.mean(wait_game), 0.7) && near_to(t.mean(game_delay), 0.05));
	assert(near_to(t.mean(game_time), 5.0) && near_to(t.mean(game_sched), 3.0) && near_to(t.mean(game_lua_gc), 0.35));
	assert(near_to(t.mean(bones_time), 1.0) && t.mean(particles_time) == 0);
	assert(near_to(t.mean(serial_time), 3.39)); // 8.4 - (9.31 - 4.3)
	assert(near_to(t.mean(pipelined), 8.39)); // the game side is the longer one: a render thread would gain 0.01 ms
	assert(t.mean(reflex_wait) == 0);
	// the wait of Reflex has its own row and is in no other: early (before "update") and late (before "launch")
	{
		table early, late;
		stamps s = ramp(0, 1);
		const float destroy_before = t.mean(destroy), prepare_before = t.mean(prepare_tasks);
		s.reflex[0] = s.start + 10;
		s.reflex[1] = s.start + 60;
		early.add(s, 9400, 0.001);
		assert(near_to(early.mean(reflex_wait), 0.05) && near_to(early.mean(destroy), destroy_before - 0.05));
		assert(near_to(early.mean(prepare_tasks), prepare_before) && near_to(early.mean(frame), 8.4));
		s.reflex[0] = s.prepare + 20;
		s.reflex[1] = s.prepare + 120;
		late.add(s, 9400, 0.001);
		assert(near_to(late.mean(reflex_wait), 0.1) && near_to(late.mean(prepare_tasks), prepare_before - 0.1));
		assert(near_to(late.mean(destroy), destroy_before));
	}
	t.add(ramp(0, 0), 19400, 0.001);
	t.add(ramp(1, 0), 9400, 0.001);
	assert(near_to(t.percentile(frame, 0.95), 18.4) && near_to(t.percentile(frame, 0.5), 8.4));
	std::string text;
	t.write([&](const char* line) { text += line; text += '\n'; });
	assert(text.find("same L3 cache in 33.3% of the frames; the main thread changed its cache in 33.33%") != std::string::npos);
	assert(text.find("waited in 100.0%") != std::string::npos);
	for (int c = 0; c < column_count; ++c)
		assert(name(c) && *name(c));
	t.clear();
	t.write([](const char*) { exit(2); });
	assert(t.percentile(frame, 0.5) == 0);
}

// Plain variables on purpose: the thread sanitizer reports them if run and wait do not order the accesses
static int in = 0, out = 0, placed = 0;
static void job() { out = in + 1; }

static void worker(int rounds)
{
	job_thread* w = new job_thread;
	std::thread t([w] { w->loop([] { ++placed; }); });
	w->wait(); // nothing was given yet
	for (int i = 0; i < rounds; ++i)
	{
		in = i;
		w->run(&job);
		w->wait();
		assert(out == i + 1);
	}
	in = 41;
	w->run(&job);
	w->stop(); // finishes the job first
	assert(out == 42 && placed == rounds + 1);
	t.join();
	delete w;
	placed = 0;
	// Stopped before its thread came up
	w = new job_thread;
	std::thread late([w] { std::this_thread::yield(); w->loop(nullptr); });
	w->stop();
	late.join();
	delete w;
}

int main()
{
	plans();
	log_table();
	worker(20000);
	puts("thread_split: ok");
}
