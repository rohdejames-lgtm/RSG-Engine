// ai_priority: the real scheduler (xrSheduler.cpp) and the real rules (xrShedulerPriority.h) on a simulated clock.
// NPC costs are assumed (0.8 to 3.5 ms an update, average about 2.1), not measured in the game.
#include "stdafx.h"
#include "IGame_Level.h"
#include "xrSheduler.h"
#include <cstring>

using namespace sheduler_priority;
IGame_Level* g_pGameLevel = nullptr;
extern BOOL SchedulerBudgetMode, SchedulerLog, SchedulerPriority, SchedulerSenseBatch;
extern float SchedulerPriorityTargetMs, SchedulerPriorityThinkShare, psShedulerCurrent, psShedulerTarget;

ISheduled::ISheduled() { shedule.t_min = 20; shedule.t_max = 1000; shedule.b_RT = 0; shedule.b_locked = 0; }
ISheduled::~ISheduled() {}
void ISheduled::shedule_Update(u32) {}

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

struct Event { u32 time, who, dt; bool operator==(const Event& o) const { return time == o.time && who == o.who && dt == o.dt; } };
static std::vector<Event> trace;
static float cost_factor = 1.f;

struct Thing : ISheduled
{
	u32 id, cost_us, last, worst = 0, late = 0, runs = 0, clipped = 0;
	float scale;
	bool counting = false;
	Thing(u32 i, u32 cost, float s) : id(i), cost_us(cost), last(Device.dwTimeGlobal), scale(s) { shedule.t_min = 100; shedule.t_max = 250; }
	float shedule_Scale() override { return scale; }
	bool shedule_Needed() override { return true; }
	void shedule_Update(u32 dt) override
	{
		trace.push_back({Device.dwTimeGlobal, id, dt});
		g_now_us += u64(cost_us * cost_factor);
		const u32 wait = Device.dwTimeGlobal - last;
		if (counting) { worst = _max(worst, wait); ++runs; const u32 own = 100 + u32(std::floor(525 * _min(scale, 1.f))); late = _max(late, wait > own ? wait - own : 0u); clipped += wait > 1000; }
		last = Device.dwTimeGlobal;
	}
};

struct Scene { u32 npcs; bool fight; float render_ms; float other_ms; float cost = 1.f; };
struct Result
{
	float worst_ms = 0, avg_ms = 0, avg_frame_ms = 0, worst_frame_ms = 0, level = 0; u32 wait[tier_count] = {}, late[tier_count] = {}, count[tier_count] = {}, runs[tier_count] = {};
	u32 clipped = 0, triggers = 0, delayed = 0; float active_s = 0;
	std::vector<Event> trace;
};

static facts describe(u32 i, u32 n, bool fight)
{
	facts f;
	f.distance = 8.f + 192.f * i / n;
	f.on_screen = i % 3 == 0;
	if (fight)
	{
		f.enemy = i % 5 != 4;
		f.enemy_visible = i % 2 == 0;
		f.enemy_is_player = i % 6 == 0;
		if (i % 17 == 3) f.hit_ms = 500;
	}
	return f;
}

// cost(t): factor on the NPCs' cost at second t. Waits are counted after the first 10 s
template <class C>
static Result play(BOOL on, float target, Scene scene, u32 seconds, C cost, BOOL sense = FALSE)
{
	g_now_us = 1000000; Device.dwTimeGlobal = 1000; Device.dwPrecacheFrame = 0; Device.dwFrame = 1;
	psShedulerCurrent = psShedulerTarget = 10.f; SchedulerBudgetMode = FALSE; SchedulerSenseBatch = sense;
	SchedulerPriority = on; SchedulerPriorityTargetMs = target;
	trace.clear();
	CSheduler s; s.Initialize();
	std::vector<std::unique_ptr<Thing>> all;
	std::vector<std::pair<float, Thing*>> critical, high;
	for (u32 i = 0; i < scene.npcs; ++i)
	{
		const facts f = describe(i, scene.npcs, scene.fight);
		const importance found = judge(f);
		all.push_back(std::make_unique<Thing>(i, 800 + (i * 677) % 2700, f.distance / 200.f));
		all.back()->shedule_tier = found.level;
		if (found.level == tier_critical) critical.push_back({-found.score, all.back().get()});
	}
	// The places, as ai_priority.cpp gives them out
	std::sort(critical.begin(), critical.end());
	for (size_t i = places_critical; i < critical.size(); ++i) critical[i].second->shedule_tier = tier_high;
	for (auto& t : all) if (t->shedule_tier == tier_high) high.push_back({float(t->id), t.get()});
	for (size_t i = places_high; i < high.size(); ++i) high[i].second->shedule_tier = tier_normal;
	for (u32 i = 0; i < 60; ++i) all.push_back(std::make_unique<Thing>(1000 + i, 5, (i % 10) / 10.f)); // cheap, not NPCs
	// One by one: requests of one frame are carried out in the order of the objects' addresses, which differs from run to run
	for (auto& t : all) { s.Register(t.get()); s.UpdateInit(); }

	Result r; u64 total = 0; u32 frames = 0; double frame_sum = 0;
	const u64 begin = g_now_us;
	while (g_now_us < begin + u64(seconds) * 1000000)
	{
		const float t = (g_now_us - begin) / 1e6f;
		cost_factor = cost(t);
		const u64 start = g_now_us;
		s.Update();
		const u64 spent = g_now_us - start;
		const u64 game = spent + u64(scene.other_ms * 1000), render = u64(scene.render_ms * 1000);
		s.PriorityHeld(game > render);
		g_now_us = start + _max(game, render);
		if (t > 10.f)
		{
			for (auto& x : all) x->counting = true;
			r.worst_ms = _max(r.worst_ms, spent / 1000.f); total += spent; ++frames;
			r.worst_frame_ms = _max(r.worst_frame_ms, (g_now_us - start) / 1000.f); frame_sum += (g_now_us - start) / 1000.0;
		}
		r.level = _max(r.level, s.priority.level);
		Device.dwTimeGlobal = u32(g_now_us / 1000); ++Device.dwFrame;
	}
	r.avg_ms = total / 1000.f / frames; r.avg_frame_ms = float(frame_sum / frames);
	for (auto& x : all)
	{
		const u32 tier = x->shedule_tier;
		++r.count[tier]; r.runs[tier] += x->runs; r.clipped += x->clipped;
		r.late[tier] = _max(r.late[tier], x->late);
		r.wait[tier] = _max(r.wait[tier], _max(x->worst, Device.dwTimeGlobal - x->last));
	}
	for (u32 i = 1; i < tier_count; ++i) r.delayed += s.priority_counters.delayed[i];
	r.triggers = s.priority.triggers; r.active_s = float(s.priority.active_ms / 1000.0);
	r.trace = trace;
	s.Destroy();
	return r;
}

static u64 hash(const std::vector<Event>& t)
{
	u64 h = 1469598103934665603ull;
	for (const Event& e : t) for (u32 v : {e.time, e.who, e.dt}) h = (h ^ v) * 1099511628211ull;
	return h;
}

static void show(const char* what, const Result& r)
{
	printf("  %-22s frame avg %5.1f worst %5.1f | thinking avg %5.1f worst %5.1f ms | wait", what, r.avg_frame_ms, r.worst_frame_ms, r.avg_ms, r.worst_ms);
	for (u32 i = 1; i < tier_count; ++i) printf(" %u", r.wait[i]);
	printf(" ms, past due");
	for (u32 i = 1; i < tier_count; ++i) printf(" %u", r.late[i]);
	printf(" ms | load %.2f, triggers %u, active %.0f s, delayed %u\n", r.level, r.triggers, r.active_s, r.delayed);
}

int main()
{
	const auto steady = [](float) { return 1.f; };
	{ // the rules
		facts f; f.distance = 300.f;
		CHECK(judge(f).level == tier_idle);
		f.pinned = tier_high; CHECK(judge(f).level == tier_high); f.pinned = tier_none;
		f.hit_ms = 100; CHECK(judge(f).level == tier_critical);
		f.wounded = true; CHECK(judge(f).level == tier_critical); f.hit_ms = 4000; CHECK(judge(f).level == tier_idle);
		f.alive = false; f.pinned = tier_critical; CHECK(judge(f).level == tier_none);
		facts g; g.distance = 80.f; g.enemy = g.enemy_visible = true; CHECK(judge(g).level == tier_normal);
		g.on_screen = true; CHECK(judge(g).level == tier_high);
		g.enemy_is_player = true; CHECK(judge(g).level == tier_critical);
		facts near; near.distance = 5.f; CHECK(judge(near).level == tier_high);
		// Mildest first, the critical never
		CHECK(give_way(tier_idle, 0.25f) == 1.f); CHECK(give_way(tier_low, 0.25f) == 0.f);
		CHECK(give_way(tier_high, 0.75f) == 0.f); CHECK(give_way(tier_high, 1.f) == 1.f); CHECK(give_way(tier_critical, 1.f) == 0.f);
		for (u32 t = 1; t < tier_count; ++t) { CHECK(wait_limit(tier(t), 625, 0.f) == 625); CHECK(wait_limit(tier(t), 100, 1.f) <= 900); }
		// More due than fits: the important first
		request q[] = {{0, 1000, 3000, tier_idle, false}, {1, 1010, 3000, tier_critical, false}, {2, 1012, 3000, tier_idle, false}};
		plan(q, q + 3, 1020, 16, 4000); CHECK(q[0].index == 1 && q[0].run && !q[1].run && !q[2].run);
	}
	{ // without overload: exactly the old order and timing, in every scene, also with the sense batch
		const Scene scenes[] = {{52, false, 13, 2}, {52, true, 13, 2}, {100, false, 13, 2}, {100, true, 25, 2}, {200, true, 40, 2, 0.4f}, {10, true, 7, 1}};
		for (const Scene& c : scenes) for (BOOL sense : {FALSE, TRUE})
		{
			const Result off = play(FALSE, 0.f, c, 40, [&](float) { return c.cost; }, sense), on = play(TRUE, 0.f, c, 40, [&](float) { return c.cost; }, sense);
			CHECK(!off.trace.empty());
			CHECK(play(FALSE, 0.f, c, 40, [&](float) { return c.cost; }, sense).trace == off.trace); // the test itself repeats
			if (!on.triggers) CHECK(on.trace == off.trace);
			if (!sense) printf("same order: %3u NPCs %s, render %2.0f ms: avg frame %4.1f ms, %zu updates, off %016llx on %016llx, triggers %u\n", c.npcs, c.fight ? "fighting" : "calm    ",
				c.render_ms, off.avg_frame_ms, off.trace.size(), (unsigned long long)hash(off.trace), (unsigned long long)hash(on.trace), on.triggers);
			CHECK(on.triggers == 0);
		}
	}
	puts("waits are listed critical/high/normal/low/idle; costs are assumed");
	for (u32 n : {52u, 100u, 200u}) for (bool fight : {false, true}) for (float target : {0.f, 16.7f}) for (float factor : {1.f, 3.f})
	{
		const Scene c{n, fight, 13, 4};
		const auto cost = [=](float) { return factor; };
		const Result off = play(FALSE, target, c, 40, cost), on = play(TRUE, target, c, 40, cost);
		printf("%u NPCs, %s, target %s, cost x%.0f (tiers %u/%u/%u/%u/%u)\n", n, fight ? "fighting" : "calm", target ? "16.7" : "automatic", factor,
			on.count[1], on.count[2], on.count[3], on.count[4], on.count[5]);
		show("ai_priority 0", off); show("ai_priority 1", on);
		if (!on.triggers) CHECK(on.trace == off.trace);
		for (u32 i = 1; i < tier_count; ++i) if (on.count[i]) CHECK(on.runs[i] > 0 && on.wait[i] < 3000); // nobody starves, not even here
	}
	{ // load that comes and goes: it acts, and lets go again; no flicker
		const Scene c{100, true, 13, 4};
		const auto wave = [](float t) { return t > 15.f && t < 35.f ? 3.f : 0.3f; };
		const Result on = play(TRUE, 0.f, c, 60, wave);
		show("a wave of 20 s", on);
		CHECK(on.triggers >= 1 && on.triggers <= 2); CHECK(on.active_s < 30.f); CHECK(on.delayed > 0);
	}
	{ // the picture takes long and NPC thinking still longer: down to the time of the picture, without switching on and off
		const Scene c{200, true, 40, 2};
		const Result off = play(FALSE, 0.f, c, 60, steady), on = play(TRUE, 0.f, c, 60, steady);
		show("slow picture, 0", off); show("slow picture, 1", on);
		CHECK(on.triggers == 1); CHECK(on.avg_frame_ms < off.avg_frame_ms);
	}
	{ // the picture is what takes long: NPCs are left alone
		const Result on = play(TRUE, 0.f, {100, true, 60, 2}, 40, steady);
		CHECK(on.triggers == 0);
	}
	{ // ai_priority_think_share: the rule itself
		CHECK(think_ceiling_ms(14.f, 50.f, 1.f) == 14.f); CHECK(think_ceiling_ms(14.f, 0.f, 1.f) == 14.f); // as before
		CHECK(think_ceiling_ms(14.f, 4.f, 0.3f) == 10.f);   // what the rest leaves
		CHECK(think_ceiling_ms(14.f, 13.f, 0.5f) == 7.f);   // never less than the share
		CHECK(think_ceiling_ms(14.f, 50.f, 0.f) == 0.f); CHECK(think_ceiling_ms(14.f, -3.f, 0.3f) == 14.f);
		// A request past its hard time runs behind a closed ceiling, the others do not
		request q[] = {{0, 1000, 3000, tier_idle, false, 1900}, {1, 1001, 3000, tier_idle, false, 1900}, {2, 1002, 3000, tier_idle, false, 1010}, {3, 1003, 3000, tier_idle, false}};
		plan(q, q + 4, 1020, 16, 4000); CHECK(q[0].run && !q[1].run && q[2].run && !q[3].run);
	}
	puts("ai_priority_think_share: 200 NPCs fighting, picture 13 ms, target 14.3 ms; costs assumed (0.86 ms an update on average)");
	for (float other_ms : {29.f, 10.f, 4.f}) for (float share : {1.f, 0.5f, 0.3f, 0.15f})
	{ // the fight of profile gamma-200f (29 ms of other work on the game thread), and with that work removed
		SchedulerPriorityThinkShare = share;
		const Scene c{200, true, 13, other_ms, 0.41f};
		const u32 seconds = 60;
		const Result on = play(TRUE, 14.3f, c, seconds, [&](float) { return c.cost; });
		u32 runs = 0; for (u32 i = 1; i < tier_count; ++i) runs += on.runs[i];
		char name[64]; snprintf(name, sizeof(name), "other %2.0f ms, share %.2f", other_ms, share);
		show(name, on);
		printf("  %-22s %.2f updates per NPC and second, %u updates were told less time than they waited\n", "", runs / 200.f / (seconds - 10), on.clipped);
		for (u32 i = 1; i < tier_count; ++i) if (on.count[i]) CHECK(on.runs[i] > 0);
		if (share < 1.f) { CHECK(on.clipped == 0); for (u32 i = 1; i < tier_count; ++i) CHECK(on.wait[i] <= hard_wait_ms + 100); }
		static float first_frame; if (share == 1.f) first_frame = on.avg_frame_ms; else CHECK(on.avg_frame_ms <= first_frame + 0.5f);
		SchedulerPriorityThinkShare = 1.f;
	}
	{ // one long frame is no overload
		overload o; for (int i = 0; i < 100; ++i) o.frame(16.f, 8.f, true, false, 33.f);
		o.frame(900.f, 890.f, true, false, 33.f); for (int i = 0; i < 100; ++i) o.frame(16.f, 8.f, true, false, 33.f);
		CHECK(o.triggers == 0);
	}
	puts(failed ? "FAILED" : "all passed");
	return failed != 0;
}
