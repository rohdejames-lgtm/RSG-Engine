// ai_priority under lasting overload: in which state do the frames settle, and does every start lead to the same one?
// The real scheduler and the real rules on a simulated clock. Costs measured in the game (profiles q-*, 200 NPCs):
// 0.66 to 0.86 ms an update, the rest of the frame 25 to 38 ms. Of that rest 9.5 ms are outside the game thread.
#include "stdafx.h"
#include "IGame_Level.h"
#include "xrSheduler.h"
#include <cstring>

using namespace sheduler_priority;
IGame_Level* g_pGameLevel = nullptr;
extern BOOL SchedulerPriority;
extern float SchedulerPriorityTargetMs, SchedulerPriorityThinkShare, psShedulerCurrent, psShedulerTarget;

ISheduled::ISheduled() { shedule.t_min = 100; shedule.t_max = 250; shedule.b_RT = 0; shedule.b_locked = 0; }
ISheduled::~ISheduled() {}
void ISheduled::shedule_Update(u32) {}

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static bool counting = false;
struct Npc : ISheduled
{
	u32 cost_us, last = 0, worst = 0, runs = 0;
	float scale;
	Npc(u32 cost, float s) : cost_us(cost), scale(s) {}
	float shedule_Scale() override { return scale; }
	bool shedule_Needed() override { return true; }
	void shedule_Update(u32) override
	{
		g_now_us += cost_us;
		if (counting) { ++runs; worst = _max(worst, Device.dwTimeGlobal - last); }
		last = Device.dwTimeGlobal;
	}
};

const u32 ranks = rank_critical + 1;
enum class start { normal, hitch, overdue };
struct Scene
{
	u32 npcs = 200;
	bool mixed = false;   // false: the benchmark, everybody fights within 45 m. true: all five classes up to 200 m
	float target = 0.f;
	float rest_ms = 25.7f;
	u32 cost_lo = 660, cost_hi = 860;
	start from = start::normal;
	bool flush = false;   // level.scheduler_flush(true) and no script takes it back
	float share = 1.f;
};
struct Result
{
	float fps = 0, think_ms = 0, think_worst = 0, think_dev = 0, updates = 0, level = 0, put_off = 0;
	u32 wait[ranks] = {}, count[ranks] = {}; // by rank: background first
	float rate[ranks] = {}, all_rate = 0, squeeze = 0;
};

// 25 s until it has settled (the push comes after 12), then 30 s measured
static Result play(const Scene& c)
{
	g_now_us = 1000000; Device.dwTimeGlobal = 1000; Device.dwPrecacheFrame = 0; Device.dwFrame = 1;
	psShedulerCurrent = psShedulerTarget = 10.f;
	SchedulerPriority = TRUE; SchedulerPriorityTargetMs = c.target; SchedulerPriorityThinkShare = c.share;
	static IGame_Level level; level = IGame_Level(); level.schedulerFlush = c.flush; g_pGameLevel = &level;
	counting = false;

	CSheduler s; s.Initialize();
	std::vector<std::unique_ptr<Npc>> all;
	const u32 places[] = {0, 12, 24};
	for (u32 i = 0; i < c.npcs; ++i)
	{
		const float distance = c.mixed ? 8.f + 192.f * i / c.npcs : 6.f + 39.f * i / c.npcs;
		all.push_back(std::make_unique<Npc>(c.cost_lo + (i * 677) % (c.cost_hi - c.cost_lo + 1), distance / 200.f));
		// Nearest first: the places of the top tiers (a quarter of them at most in a small fight), then what is left
		const u32 critical = _min(places[1], c.npcs / 8), high = _min(places[2], c.npcs / 6);
		all.back()->shedule_tier = i < critical ? tier_critical : i < critical + high ? tier_high
			: !c.mixed || distance < 100.f ? tier_normal : distance < 150.f ? tier_low : tier_idle;
		all.back()->shedule_kept = all.back()->shedule_tier == tier_critical || i % 3 == 0; // on screen
	}
	for (auto& n : all) { s.Register(n.get()); s.UpdateInit(); }

	Result r; double think_sum = 0, think_sq = 0; u64 frames = 0;
	const u64 begin = g_now_us;
	bool pushed = false; u64 measured_from = 0; u32 updates0 = 0, delayed0 = 0;
	const auto total = [&](const unsigned (&v)[tier_count]) { u32 sum = 0; for (u32 i = 1; i < tier_count; ++i) sum += v[i]; return sum; };
	while (g_now_us < begin + 55000000ull)
	{
		const u64 since = g_now_us - begin;
		if (!pushed && since > 12000000)
		{
			pushed = true;
			if (c.from == start::hitch) g_now_us += 200000;
			if (c.from == start::overdue) g_now_us += 990000; // everybody past the longest wait, not yet "paused"
			Device.dwTimeGlobal = u32(g_now_us / 1000);
		}
		if (!counting && since > 25000000)
		{
			counting = true; measured_from = g_now_us;
			updates0 = total(s.priority_counters.updates); delayed0 = total(s.priority_counters.delayed);
		}
		const u64 frame = g_now_us;
		s.Update();
		const double think = (g_now_us - frame) / 1000.0;
		s.PriorityHeld(true); // the picture is done before the game thread, as in all profiles
		g_now_us += u64(c.rest_ms * 1000);
		if (counting) { ++frames; think_sum += think; think_sq += think * think; r.think_worst = _max(r.think_worst, float(think)); }
		Device.dwTimeGlobal = u32(g_now_us / 1000); ++Device.dwFrame;
	}
	const double seconds = (g_now_us - measured_from) / 1e6;
	r.fps = float(frames / seconds); r.think_ms = float(think_sum / frames);
	r.think_dev = float(std::sqrt(_max(0.0, think_sq / frames - think_sum / frames * (think_sum / frames))));
	const u32 updates = total(s.priority_counters.updates) - updates0;
	r.updates = float(updates) / frames; r.put_off = 100.f * (total(s.priority_counters.delayed) - delayed0) / _max(updates, 1u);
	r.all_rate = float(updates / seconds / c.npcs); r.level = s.priority.level; r.squeeze = s.priority.squeeze;
	for (auto& n : all)
	{
		const u32 t = rank_of(tier(n->shedule_tier), n->shedule_kept);
		++r.count[t]; r.rate[t] += float(n->runs / seconds);
		r.wait[t] = _max(r.wait[t], _max(n->worst, Device.dwTimeGlobal - n->last));
	}
	for (u32 t = 0; t < ranks; ++t) if (r.count[t]) r.rate[t] /= r.count[t];
	s.Destroy(); g_pGameLevel = nullptr;
	return r;
}

static void show(const char* what, const Result& r)
{
	printf("%-30s| %4.1f fps | %4.1f +-%4.1f max %4.1f ms | %4.1f upd %3.0f%% off | %4.2f /s | %4.1f", what, r.fps, r.think_ms, r.think_dev, r.think_worst, r.updates, r.put_off, r.all_rate, r.squeeze);
	for (u32 t = ranks; t--;) if (r.count[t]) printf(" | %.1f/s %u", r.rate[t], r.wait[t]); else printf(" | -");
	puts("");
}

int main()
{
	puts("scene                         | frame    | thinking a frame       | updates a frame    | per NPC | squeeze | updates per second and longest wait, ms: critical | high | normal on screen | normal | low | idle");
	const char* names[] = {"normal", "hitch 200 ms", "all overdue"};
	puts("\n1. The states it settles in (200 NPCs in a fight)");
	for (float rest : {25.7f, 38.f}) for (float target : {0.f, 14.f}) for (bool flush : {false, true}) for (start from : {start::normal, start::hitch, start::overdue})
	{
		Scene c; c.rest_ms = rest; c.target = target; c.from = from; c.flush = flush;
		if (rest > 30.f) { c.cost_lo = 610; c.cost_hi = 710; }
		char name[64]; snprintf(name, sizeof name, "%s rest %.0f, %s%s", target ? "14" : "20", rest, names[int(from)], flush ? ", FLUSH" : "");
		const Result now = play(c);
		show(name, now);
		// One state, whatever it started from, and the time limit holds
		static Result first; if (from == start::normal && !flush) first = now;
		CHECK(std::fabs(now.fps - first.fps) < 0.5f); CHECK(std::fabs(now.all_rate - first.all_rate) < 0.1f);
		CHECK(now.think_worst <= (target ? target : automatic_target_ms) + 1.f); CHECK(now.put_off > 50.f);
	}
	for (bool mixed : {false, true})
	{
		printf("\n%s\n", mixed ? "3. All five classes" : "2. Everybody in the fight");
		for (float rest : {25.7f, 10.f}) for (float target : {0.f, 14.f}) for (u32 n : {52u, 100u, 200u})
		{
			Scene c; c.npcs = n; c.mixed = mixed; c.target = target; c.rest_ms = rest;
			char name[64]; snprintf(name, sizeof name, "%s rest %.0f, %u NPCs", target ? "14" : "20", rest, n);
			show(name, play(c));
		}
	}
	puts("\n4. Far too much: updates cost three times as much, 200 NPCs");
	for (bool mixed : {false, true}) for (float target : {0.f, 14.f}) for (start from : {start::normal, start::overdue})
	{
		Scene c; c.mixed = mixed; c.target = target; c.cost_lo *= 3; c.cost_hi *= 3; c.from = from;
		char name[64]; snprintf(name, sizeof name, "%s, %s, %s", target ? "14" : "20", mixed ? "all classes" : "fight", names[int(from)]);
		const Result now = play(c);
		show(name, now);
		CHECK(now.think_worst <= (target ? target : automatic_target_ms) + 3.f);
		for (u32 t = 0; t < ranks; ++t) if (now.count[t]) CHECK(now.wait[t] < 3000); // nobody is forgotten
		CHECK(now.wait[rank_critical] <= 700 && now.wait[rank_high] <= 1000);
	}
	{ // the order of the steps: background first, the important last; without a squeeze the limits are the old ones
		for (tier t : {tier_critical, tier_high, tier_normal, tier_low, tier_idle}) for (bool kept : {false, true}) for (float level : {0.f, 0.4f, 1.f})
		{
			CHECK(squeezed_limit(t, kept, 150, level, 0.f) == wait_limit(t, 150, level));
			u32 last = 0;
			for (float q = 0.f; q <= squeeze_most; q += 0.25f) { const u32 w = squeezed_limit(t, kept, 150, level, q); CHECK(w >= last); last = w; }
		}
		CHECK(squeezed_limit(tier_idle, false, 150, 1.f, 1.f) == 900 && squeezed_limit(tier_low, false, 150, 1.f, 1.f) == 650);
		CHECK(squeezed_limit(tier_normal, true, 150, 1.f, 3.f) == 450 && squeezed_limit(tier_normal, false, 150, 1.f, 8.f) == 2000);
		CHECK(squeezed_limit(tier_high, false, 150, 1.f, 4.f) == 250 && squeezed_limit(tier_critical, true, 150, 1.f, 10.f) == 150);
	}
	puts(failed ? "FAILED" : "all passed");
	return failed != 0;
}
