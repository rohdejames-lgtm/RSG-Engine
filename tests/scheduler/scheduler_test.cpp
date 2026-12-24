#include "stdafx.h"
#include "IGame_Level.h"
#include "xrSheduler.h"

IGame_Level* g_pGameLevel = nullptr;
extern BOOL SchedulerBudgetMode, SchedulerLog;
extern float SchedulerBudgetMs, psShedulerCurrent, psShedulerTarget, psShedulerTargetMin, psShedulerTargetMax;
extern int SchedulerHeavyUs, SchedulerMaxHeavy;

ISheduled::ISheduled() { shedule.t_min = 20; shedule.t_max = 1000; shedule.b_RT = 0; shedule.b_locked = 0; }
ISheduled::~ISheduled() {}
void ISheduled::shedule_Update(u32) {}

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

struct Npc : ISheduled
{
	u32 cost_us, runs = 0, last_run = 1000, worst_gap = 0;
	CSheduler* owner = nullptr; ISheduled* removes = nullptr;
	Npc(u32 cost, u32 t_min, u32 t_max) : cost_us(cost) { shedule.t_min = t_min; shedule.t_max = t_max; }
	float shedule_Scale() override { return 0.f; }
	bool shedule_Needed() override { return true; }
	void shedule_Update(u32) override
	{
		g_now_us += cost_us;
		++runs;
		worst_gap = _max(worst_gap, Device.dwTimeGlobal - last_run);
		last_run = Device.dwTimeGlobal;
		if (removes) { owner->Unregister(removes); removes = nullptr; }
	}
};

struct Result { float avg_ms, worst_ms; u32 min_runs, worst_gap; float fps; };

static void reset(BOOL mode)
{
	g_now_us = 1000000; Device.dwTimeGlobal = 1000; Device.dwPrecacheFrame = 0;
	psShedulerCurrent = psShedulerTarget = 10.f; SchedulerBudgetMode = mode; SchedulerLog = FALSE;
	SchedulerBudgetMs = 6.f; SchedulerHeavyUs = 1750; SchedulerMaxHeavy = 3;
}

// other_ms: the rest of the frame (render). The frame lasts as long as the slower of the two threads.
static Result fight(BOOL mode, const std::vector<u32>& costs, u32 seconds, u32 other_ms = 13)
{
	reset(mode);
	CSheduler s; s.Initialize();
	std::vector<std::unique_ptr<Npc>> npcs;
	for (u32 c : costs) { npcs.push_back(std::make_unique<Npc>(c, 100, 250)); s.Register(npcs.back().get()); }
	u64 total = 0, worst = 0; u32 frames = 0; const u64 begin = g_now_us;
	while (g_now_us < begin + u64(seconds) * 1000000)
	{
		const u64 t = g_now_us; s.Update(); const u64 spent = g_now_us - t;
		total += spent; worst = _max(worst, spent); ++frames;
		g_now_us = t + _max<u64>(spent, other_ms * 1000);
		Device.dwTimeGlobal = u32(g_now_us / 1000); ++Device.dwFrame;
	}
	Result r{total / 1000.f / frames, worst / 1000.f, u32(-1), 0, frames / float(seconds)};
	for (auto& n : npcs)
	{
		r.min_runs = _min(r.min_runs, n->runs);
		r.worst_gap = _max(r.worst_gap, _max(n->worst_gap, Device.dwTimeGlobal - n->last_run));
	}
	s.Destroy();
	return r;
}

int main()
{
	using namespace sheduler_policy;
	{ // rules
		cost_history unknown, small, heavy; small.add(500); heavy.add(3000);
		frame_budget b{6000, 1750, 1};
		CHECK(b.ask(9999, heavy) == decision::run); // the first item always runs
		b.finished(3000);
		CHECK(b.ask(3000, heavy) == decision::skip); // heavy limit
		CHECK(b.ask(3000, small) == decision::run);
		CHECK(b.ask(5600, small) == decision::skip); // would not fit
		CHECK(b.ask(5600, unknown) == decision::run);
		CHECK(b.ask(6000, unknown) == decision::stop);
		frame_budget unlimited{6000, 1750, 0}; unlimited.finished(2000);
		CHECK(unlimited.ask(2000, heavy) == decision::run);
	}
	std::vector<u32> crowd; // assumed costs, 0.8 to 3.5 ms per update
	for (u32 i = 0; i < 52; ++i) crowd.push_back(800 + (i * 677) % 2700);
	{ // a crowd that does not fit
		const Result a = fight(FALSE, crowd, 30), b = fight(TRUE, crowd, 30);
		printf("52 NPCs    adaptive: avg %.1f worst %.1f ms, %.0f fps, longest wait %u ms | budget: avg %.1f worst %.1f ms, %.0f fps, longest wait %u ms\n",
			a.avg_ms, a.worst_ms, a.fps, a.worst_gap, b.avg_ms, b.worst_ms, b.fps, b.worst_gap);
		CHECK(b.worst_ms <= 6.f + 3.5f); // only an item without history may overshoot
		CHECK(b.worst_ms < a.worst_ms);
		CHECK(b.min_runs > 0);
	}
	{ // no starvation: items larger than the whole budget among cheap ones
		std::vector<u32> mix(60, 700); mix[7] = 9000; mix[31] = 12000;
		const Result r = fight(TRUE, mix, 30);
		printf("oversized  budget: worst %.1f ms, longest wait %u ms\n", r.worst_ms, r.worst_gap);
		CHECK(r.worst_gap < 1500);
	}
	{ // a small fight must not be slowed down
		const std::vector<u32> ten(10, 600);
		const Result a = fight(FALSE, ten, 30), b = fight(TRUE, ten, 30);
		printf("10 NPCs    adaptive: longest wait %u ms | budget: longest wait %u ms\n", a.worst_gap, b.worst_gap);
		CHECK(b.worst_gap <= a.worst_gap + 26);
	}
	{ // unregistering, between frames and from another item's update, with skipped items around.
	  // An item must not unregister itself in its own update: CSheduler::Unregister waits for that update to end
		reset(TRUE);
		CSheduler s; s.Initialize(); SchedulerLog = TRUE; g_log_lines = 0;
		std::vector<std::unique_ptr<Npc>> n;
		for (int i = 0; i < 20; ++i) { n.push_back(std::make_unique<Npc>(2500, 30, 60)); n.back()->owner = &s; s.Register(n.back().get()); }
		const auto frame = [&] { s.Update(); Device.dwTimeGlobal += 16; };
		for (int i = 0; i < 40; ++i) frame();
		s.Unregister(n[3].get()); n[4]->removes = n[5].get();
		const u32 runs3 = n[3]->runs;
		for (int i = 0; i < 200; ++i) frame();
		const u32 runs5 = n[5]->runs;
		for (int i = 0; i < 200; ++i) frame();
		CHECK(n[3]->runs == runs3); CHECK(!n[4]->removes); CHECK(n[5]->runs == runs5);
		for (int i = 0; i < 20; ++i) if (i != 3 && i != 5) CHECK(n[i]->runs > 5);
		CHECK(g_log_lines > 0);
		s.Destroy();
	}
	puts(failed ? "FAILED" : "all passed");
	return failed != 0;
}
