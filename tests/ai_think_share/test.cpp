// ai_priority_think_share: plan() and think_ceiling_ms() of xrShedulerPriority.h.
// 1. With the share at 1 (default) the plan is the one of the rule before, for random sets of requests: old_plan below
//    is that function, copied from the tree before the change.
// 2. With a share below 1: the ceiling stays inside its limits, requests past their hard time always run, the others
//    run exactly as the plan without hard times says.
#include "xrShedulerPriority.h"
#include <cstdio>
#include <random>
#include <vector>

using namespace sheduler_priority;

struct old_request { std::size_t index; unsigned deadline; unsigned cost_us; tier level; bool run; };

static bool old_plan(old_request* first, old_request* last, unsigned now, unsigned frame_time, unsigned ceiling_us)
{
	const auto earlier = [](const old_request& a, const old_request& b)
	{
		return a.deadline != b.deadline ? a.deadline < b.deadline : a.level != b.level ? a.level < b.level : a.index < b.index;
	};
	std::sort(first, last, earlier);

	frame_time = std::max(frame_time, 1u);
	unsigned long long sum = 0, must = 0;
	double budget = 0.0;
	for (const old_request* r = first; r != last; ++r)
	{
		sum += r->cost_us;
		const unsigned left = r->deadline > now + frame_time ? r->deadline - now : frame_time;
		budget = std::max(budget, double(sum) * frame_time / left);
		if (left == frame_time)
			must = sum;
	}

	old_request* place = first;
	if (must > ceiling_us)
	{
		std::sort(first, last, [&](const old_request& a, const old_request& b)
		{
			const unsigned long long x = a.deadline + a.level * 40ull, y = b.deadline + b.level * 40ull;
			return x != y ? x < y : a.index < b.index;
		});
		unsigned long long reserved = 0;
		for (const tier top : {tier_critical, tier_high})
		{
			for (old_request* r = place; r != last; ++r)
			{
				if (r->level != top || r->deadline > now + frame_time || (reserved + r->cost_us) * 10 > ceiling_us * 4ull)
					continue;
				reserved += r->cost_us;
				std::rotate(place, r, r + 1);
				++place;
			}
		}
	}

	sum = 0;
	bool open = true;
	for (old_request* r = first; r != last; ++r)
	{
		sum += r->cost_us;
		const bool forced = r->deadline <= now + frame_time;
		open = open && (r <= place || sum <= ceiling_us) && (forced || double(sum) <= budget);
		r->run = open;
	}
	return must > ceiling_us;
}

static int failed = 0;
#define CHECK(x) do { if (!(x)) { if (failed < 20) printf("FAIL line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

int main(int argc, char** argv)
{
	const unsigned rounds = argc > 1 ? unsigned(atoi(argv[1])) : 200000;
	std::mt19937 random(20261224);
	const auto pick = [&](unsigned low, unsigned high) { return std::uniform_int_distribution<unsigned>(low, high)(random); };
	unsigned long long ran_old = 0, ran_hard = 0, over = 0, with_hard = 0;
	for (unsigned round = 0; round < rounds; ++round)
	{
		const unsigned now = pick(1000, 100000), frame = pick(0, 120), ceiling = pick(0, 3) ? pick(500, 40000) : pick(0, 400);
		const unsigned count = pick(0, 3) ? pick(1, 40) : pick(1, 250);
		std::vector<old_request> before;
		std::vector<request> same, hard;
		for (unsigned i = 0; i < count; ++i)
		{
			const unsigned last = now - pick(1, 1500);
			const unsigned deadline = pick(0, 9) ? last + pick(0, 1200) : now + pick(0, 3); // also ties
			const unsigned cost = pick(0, 20) ? pick(50, 4000) : 0;
			const tier level = tier(pick(tier_critical, tier_idle));
			before.push_back({i, deadline, cost, level, false});
			same.push_back({i, deadline, cost, level, false});
			hard.push_back({i, deadline, cost, level, false, last + hard_wait_ms});
		}
		const bool behind_old = old_plan(before.data(), before.data() + count, now, frame, ceiling);
		const bool behind_same = plan(same.data(), same.data() + count, now, frame, ceiling);
		const bool behind_hard = plan(hard.data(), hard.data() + count, now, frame, ceiling);
		CHECK(behind_old == behind_same); CHECK(behind_old == behind_hard);
		over += behind_old;
		for (unsigned i = 0; i < count; ++i)
		{
			// 1: the same order and the same decisions
			CHECK(before[i].index == same[i].index); CHECK(before[i].run == same[i].run);
			// 2: the order is the same; a hard time only adds runs, and adds exactly the ones past it
			CHECK(hard[i].index == same[i].index);
			const bool past = hard[i].hard <= now + std::max(frame, 1u);
			CHECK(hard[i].run == (same[i].run || past));
			ran_old += same[i].run; ran_hard += hard[i].run; with_hard += past;
		}
	}
	for (unsigned round = 0; round < rounds; ++round)
	{
		const float target = pick(50, 1000) / 10.f, rest = pick(0, 3) ? pick(0, 2000) / 10.f : -float(pick(0, 50));
		const float share = pick(0, 120) / 100.f;
		const float c = think_ceiling_ms(target, rest, share);
		if (share >= 1.f) CHECK(c == target); // the old rule
		else
		{
			CHECK(c <= target); CHECK(c >= target * share - 1e-3f);
			if (rest >= 0.f && target - rest >= target * share) CHECK(c == target - rest); // exactly what is left
		}
		// More share or less other work never means a lower ceiling
		CHECK(think_ceiling_ms(target, rest, std::min(share + 0.1f, 0.99f)) >= (share < 0.99f ? c : 0.f) - 1e-3f);
		CHECK(think_ceiling_ms(target, rest + 1.f, share) <= c + 1e-3f);
	}
	printf("%u random plans: %llu over the ceiling, %llu requests run by the old rule, %llu with hard times (%llu past theirs)\n",
		rounds, over, ran_old, ran_hard, with_hard);
	puts(failed ? "FAILED" : "all passed");
	return failed != 0;
}
