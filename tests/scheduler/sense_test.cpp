// ai_sense_batch: the real scheduler's sense pass (xrSheduler.cpp) and the NPC's stamp (xrGame/ai_sense_stamp.h).
// Built twice by run.sh, once with the thread sanitizer.
#include "stdafx.h"
#include "IGame_Level.h"
#include "xrSheduler.h"
#include "ai_sense_stamp.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>

IGame_Level* g_pGameLevel = nullptr;
extern BOOL SchedulerBudgetMode, SchedulerLog, SchedulerSenseBatch;
extern float SchedulerBudgetMs, psShedulerCurrent, psShedulerTarget;
extern int SchedulerHeavyUs, SchedulerMaxHeavy;

ISheduled::ISheduled() { shedule.t_min = 20; shedule.t_max = 1000; shedule.b_RT = 0; shedule.b_locked = 0; }
ISheduled::~ISheduled() {}
void ISheduled::shedule_Update(u32) {}

static std::atomic<int> failed{0};
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static std::atomic<int> g_sensing{0}; // senses running now
static std::atomic<bool> g_updating{false}; // an update of this frame has started
static std::atomic<u32> g_sense_calls{0};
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
	bool can_query;
	Npc(u32 cost, bool query) : cost_us(cost), can_query(query) { shedule.t_min = 30; shedule.t_max = 60; }
	float shedule_Scale() override { return 0.f; }
	bool shedule_Needed() override { return true; }
	void work() { (ai_sense_stamp::rays(turn) ? rays : queries)++; seen_world = g_world; }
	void shedule_Sense() override
	{
		++g_sensing; ++g_sense_calls;
		CHECK(!g_updating.load());
		{ std::lock_guard<std::mutex> g(g_threads_lock); g_threads.insert(std::this_thread::get_id()); }
		if (stamp.wanted(turn, Device.dwFrame) && (ai_sense_stamp::rays(turn) || can_query))
		{
			work();
			std::this_thread::sleep_for(std::chrono::microseconds(50));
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

struct Totals { u32 calls, ahead, inside, updates, threads; };

static Totals run(BOOL sense, BOOL budget, u32 count, u32 frames)
{
	g_now_us = 1000000; Device.dwTimeGlobal = 1000; Device.dwPrecacheFrame = 0; Device.dwFrame = 1;
	psShedulerCurrent = psShedulerTarget = 10.f; SchedulerBudgetMode = budget; SchedulerLog = FALSE;
	SchedulerBudgetMs = 6.f; SchedulerHeavyUs = 1750; SchedulerMaxHeavy = 3;
	SchedulerSenseBatch = sense; g_sense_calls = 0; g_threads.clear(); g_world = 0;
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
	for (auto& n : npcs) { t.ahead += n->ahead; t.inside += n->inside; t.updates += n->updates; }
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
	printf("sense off: %u updates | on: %u calls on %u threads, %u ahead, %u inside | budget: %u ahead, %u inside\n",
		off.updates, on.calls, on.threads, on.ahead, on.inside, tight.ahead, tight.inside);
	puts(failed ? "FAILED" : "all passed");
	return failed != 0;
}
