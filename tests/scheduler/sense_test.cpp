// ai_sense_batch: the real scheduler's sense pass (xrSheduler.cpp) and the NPC's stamp (xrGame/ai_sense_stamp.h).
// Built twice by run.sh, once with the thread sanitizer.
#include "stdafx.h"
#include "IGame_Level.h"
#include "xrSheduler.h"
#include "ai_sense_stamp.h"
#include "xrShedulerAhead.h"
#include "../xrCore/_thread_types.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>

IGame_Level* g_pGameLevel = nullptr;
extern BOOL SchedulerBudgetMode, SchedulerLog, SchedulerSenseBatch;
extern float SchedulerBudgetMs, psShedulerCurrent, psShedulerTarget;
extern int SchedulerHeavyUs, SchedulerMaxHeavy, SchedulerAheadLanes;

ISheduled::ISheduled() { shedule.t_min = 20; shedule.t_max = 1000; shedule.b_RT = 0; shedule.b_locked = 0; }
ISheduled::~ISheduled() {}
void ISheduled::shedule_Update(u32) {}

static std::atomic<int> failed{0};
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static std::atomic<int> g_sensing{0}; // senses running now
static std::atomic<bool> g_updating{false}; // an update of this frame has started
static std::atomic<u32> g_sense_calls{0};
static std::atomic<int> g_peak{0}; // most senses at the same time
static std::mutex g_threads_lock;
static std::set<std::thread::id> g_threads;

// Shared state every sense reads and no sense writes; the updates write it. The sanitizer sees a race if a
// sense ever overlaps an update.
static u32 g_world = 0;

struct Npc : ISheduled
{
	ai_sense_stamp stamp;
	u32 turn = 0, cost_us;
	u32 rays = 0, queries = 0, ahead = 0, inside = 0, updates = 0, seen_world = 0;
	u64 digest = 1469598103934665603ull; // of everything this NPC has seen, in its order
	bool can_query;
	Npc(u32 cost, bool query) : cost_us(cost), can_query(query) { shedule.t_min = 30; shedule.t_max = 60; }
	float shedule_Scale() override { return 0.f; }
	bool shedule_Needed() override { return true; }
	void work() { (ai_sense_stamp::rays(turn) ? rays : queries)++; seen_world = g_world; for (u32 v : {turn, g_world, Device.dwFrame}) digest = (digest ^ v) * 1099511628211ull; }
	void shedule_Sense() override
	{
		{ const int now = ++g_sensing; int seen = g_peak.load(); while (now > seen && !g_peak.compare_exchange_weak(seen, now)) {} } ++g_sense_calls;
		CHECK(!g_updating.load());
		{ std::lock_guard<std::mutex> g(g_threads_lock); g_threads.insert(std::this_thread::get_id()); }
		if (stamp.wanted(turn, Device.dwFrame) && (ai_sense_stamp::rays(turn) || can_query))
		{
			work();
			// busy, not asleep: a sleep that short is none at all with MinGW, and one thread does it all
			const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(300);
			while (std::chrono::steady_clock::now() < end) {}
			stamp.mark(turn, Device.dwFrame);
		}
		--g_sensing;
	}
	void shedule_Update(u32) override
	{
		g_updating = true;
		CHECK(g_sensing.load() == 0); // joined before the first update
		const bool query_turn = !ai_sense_stamp::rays(turn);
		const u32 queries_before = queries;
		if (stamp.take(turn, Device.dwFrame)) ++ahead; else { work(); ++inside; }
		if (query_turn) CHECK(queries > queries_before || stamp.frame == Device.dwFrame); // a query is of this frame
		++turn; ++updates; ++g_world;
		CHECK(rays == turn / 2); // rays exactly once per odd turn, however often the update was put off
		CHECK(queries >= (turn + 1) / 2);
		g_now_us += cost_us;
	}
};

struct Totals { u32 calls, ahead, inside, updates, threads; std::vector<u64> seen; u32 peak = 0; };

static Totals run(BOOL sense, BOOL budget, u32 count, u32 frames)
{
	g_now_us = 1000000; Device.dwTimeGlobal = 1000; Device.dwPrecacheFrame = 0; Device.dwFrame = 1;
	psShedulerCurrent = psShedulerTarget = 10.f; SchedulerBudgetMode = budget; SchedulerLog = FALSE;
	SchedulerBudgetMs = 6.f; SchedulerHeavyUs = 1750; SchedulerMaxHeavy = 3;
	SchedulerSenseBatch = sense; g_sense_calls = 0; g_threads.clear(); g_world = 0; g_peak = 0;
	CSheduler s; s.Initialize();
	std::vector<std::unique_ptr<Npc>> npcs;
	for (u32 i = 0; i < count; ++i)
	{
		npcs.push_back(std::make_unique<Npc>(800 + (i * 677) % 2700, (i % 3) != 0)); // every third: no query ahead
		s.Register(npcs.back().get());
	}
	for (u32 f = 0; f < frames; ++f)
	{
		g_updating = false;
		s.Update();
		g_now_us += 13000; Device.dwTimeGlobal = u32(g_now_us / 1000); ++Device.dwFrame;
	}
	Totals t{g_sense_calls.load(), 0, 0, 0, u32(g_threads.size())};
	for (auto& n : npcs) { t.ahead += n->ahead; t.inside += n->inside; t.updates += n->updates; for (u64 v : {n->digest, u64(n->ahead), u64(n->inside), u64(n->rays), u64(n->queries)}) t.seen.push_back(v); }
	t.peak = u32(g_peak.load());
	s.Destroy();
	return t;
}

int main()
{
	{ // the stamp alone
		ai_sense_stamp st;
		CHECK(st.wanted(0, 5)); CHECK(!st.take(0, 5)); // nothing done ahead: the old path
		st.mark(0, 5); CHECK(!st.wanted(0, 5)); CHECK(st.wanted(0, 6)); // a query is made again in a later frame
		CHECK(!st.take(0, 6)); CHECK(!st.done); // and an old one is not used
		st.mark(0, 6); CHECK(st.take(0, 6)); CHECK(!st.take(0, 6));
		st.mark(1, 6); CHECK(!st.wanted(1, 9)); CHECK(st.take(1, 9)); // rays keep, and are used once
		st.mark(1, 6); CHECK(!st.take(2, 6)); CHECK(st.wanted(2, 6)); // another turn
	}
	const Totals off = run(FALSE, FALSE, 40, 300);
	CHECK(off.calls == 0); CHECK(off.ahead == 0); CHECK(off.inside == off.updates); CHECK(off.updates > 0);
	const Totals on = run(TRUE, FALSE, 40, 300);
	CHECK(on.calls > 0); CHECK(on.ahead > 0); CHECK(on.ahead + on.inside == on.updates); CHECK(on.threads > 1);
	CHECK(on.updates == off.updates); // the same updates in the same simulated time
	const Totals tight = run(TRUE, TRUE, 40, 300); // hard budget: sensed items are skipped and run frames later
	CHECK(tight.ahead > 0); CHECK(tight.ahead + tight.inside == tight.updates);
	const Totals one = run(TRUE, FALSE, 1, 50); // a batch of one is sensed on the scheduler's thread
	CHECK(one.calls > 0); CHECK(one.threads == 1); CHECK(one.ahead > 0);
	{ // ai_think_ahead: 2 to 8 lanes by the processor, and the same answers on every number of them
		using sheduler_ahead::lanes;
		CHECK(lanes(0, 50) == 1); CHECK(lanes(1, 50) == 1); CHECK(lanes(2, 50) == 2); CHECK(lanes(6, 50) == 6);
		CHECK(lanes(8, 50) == 8); CHECK(lanes(32, 50) == 8); CHECK(lanes(32, 3) == 3); CHECK(lanes(32, 0) == 1); CHECK(lanes(4, 1) == 1);
		for (unsigned n : {1u, 2u, 3u, 4u, 6u, 8u}) for (size_t count : {size_t(0), size_t(1), size_t(7), size_t(1000)})
		{ // every item exactly once, on no more threads than lanes
			std::vector<std::atomic<int>> hits(count); std::atomic<int> inside{0}, most{0};
			sheduler_ahead::run(count, lanes(n, count), [](unsigned lane_count, const auto& lane) { g_pool_threads = 8; xr_parallel_for(0u, lane_count, lane); g_pool_threads = 4; },
				[&](size_t item) { const int now = ++inside; int seen = most.load(); while (now > seen && !most.compare_exchange_weak(seen, now)) {} ++hits[item]; --inside; });
			for (auto& h : hits) CHECK(h.load() == 1);
			CHECK(most.load() <= int(n));
		}
		g_pool_threads = 8;
		std::vector<u64> first; u32 most_threads = 0;
		for (int n : {1, 2, 3, 4, 6, 8})
		{
			SchedulerAheadLanes = n;
			const Totals t = run(TRUE, FALSE, 60, 200);
			CHECK(t.peak <= u32(n)); CHECK(t.ahead > 0); CHECK(t.updates == run(FALSE, FALSE, 60, 200).updates);
			if (n == 1) { first = t.seen; CHECK(t.threads == 1); } else CHECK(t.seen == first);
			most_threads = _max(most_threads, t.peak);
			const Totals tight_n = run(TRUE, TRUE, 60, 200);
			static std::vector<u64> first_tight; if (n == 1) first_tight = tight_n.seen; else CHECK(tight_n.seen == first_tight);
		}
		CHECK(most_threads > 2);
		SchedulerAheadLanes = 0; CPU::pool_threads = 32; CHECK(run(TRUE, FALSE, 60, 100).peak <= 8); CPU::pool_threads = 4; // by the processor
		g_pool_threads = 4;
		printf("lanes 1, 2, 3, 4, 6, 8: the same %zu values, up to %u at the same time\n", first.size(), most_threads);
	}
	printf("sense off: %u updates | on: %u calls on %u threads, %u ahead, %u inside | budget: %u ahead, %u inside\n",
		off.updates, on.calls, on.threads, on.ahead, on.inside, tight.ahead, tight.inside);
	puts(failed ? "FAILED" : "all passed");
	return failed != 0;
}
