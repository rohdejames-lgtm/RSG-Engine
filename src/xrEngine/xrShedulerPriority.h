#pragma once

// ai_priority: which NPC thinks first when their thinking makes the game stutter.
// Insurance, not a speed-up: without overload nothing in here touches the scheduler.
// Free of engine dependencies, as xrShedulerPolicy.h, so tests/scheduler runs these very rules.
//
// The idea of leaving an expensive update for a later frame on a predicted cost, with a limit on how often, is also in
// the Quark and NextRay engines (forks of the same base). Their code is not used: they count deferrals and do not know
// who matters.
#include <algorithm>
#include <cstddef>
#include <initializer_list>

namespace sheduler_priority
{
enum tier : unsigned char
{
	tier_none = 0, // not a living NPC, or not looked at yet: never put off
	tier_critical, // fights the player, was just hit
	tier_high,     // fights an enemy it sees near the player, was shot at, companion, stands next to the player
	tier_normal,   // has an enemy, on screen, within hearing, story NPC
	tier_low,      // none of these, but near enough to matter soon; wounded and out of the way
	tier_idle,     // far away with nothing to do
	tier_count
};

// ---------------------------------------------------------------- importance

struct facts
{
	float distance = 0.f; // to the camera, m
	bool alive = true;
	bool enemy = false;         // has a selected enemy
	bool enemy_visible = false; // and sees it
	bool enemy_is_player = false;
	bool on_screen = false; // inside the view frustum
	bool wounded = false;   // lies on the ground
	bool companion = false;
	bool story = false;
	unsigned hit_ms = unsigned(-1);        // since the last hit, -1: never
	unsigned player_hit_ms = unsigned(-1); // since the last hit by the player
	unsigned shot_at_ms = unsigned(-1);    // since a bullet or grenade was noticed nearby
	tier pinned = tier_none;               // a script asked for at least this tier
};

struct importance
{
	tier level = tier_none;
	float score = 0.f; // larger is more important; orders the NPCs of one tier
	bool kept = false; // on screen, companion, fights the player, just hit, pinned: gives way last also without a place in a top tier
};

inline tier rule(const facts& f)
{
	if (f.hit_ms < 3000 || f.player_hit_ms < 5000)
		return tier_critical; // also when wounded: the reaction to a hit is never late
	if (f.wounded)
		return f.distance < 15.f ? tier_normal : f.distance < 150.f ? tier_low : tier_idle;
	if (f.enemy && f.enemy_is_player && (f.enemy_visible || f.distance < 50.f))
		return tier_critical;
	if (f.shot_at_ms < 3000 || f.distance < 10.f)
		return tier_high;
	if (f.companion && f.distance < 100.f)
		return tier_high;
	if (f.enemy && (f.enemy_is_player || (f.enemy_visible && (f.distance < 60.f || (f.on_screen && f.distance < 120.f)))))
		return tier_high;
	if (f.enemy || f.companion || f.story || f.distance < 50.f || (f.on_screen && f.distance < 150.f))
		return tier_normal;
	return f.distance < 150.f ? tier_low : tier_idle;
}

inline importance judge(const facts& f)
{
	importance result;
	if (!f.alive)
		return result;
	result.level = rule(f);
	if (f.pinned != tier_none && f.pinned < result.level)
		result.level = f.pinned;

	result.kept = f.on_screen || f.companion || f.pinned != tier_none || result.level == tier_critical;
	result.score = 1000.f * float(tier_count - result.level) - std::min(f.distance, 500.f);
	if (f.pinned != tier_none)
		result.score += 500.f;
	if (f.on_screen)
		result.score += 50.f;
	if (f.enemy_visible)
		result.score += 50.f;
	return result;
}

// Everybody important means nobody is: under overload the two top tiers have a limited number of places,
// the rest of them waits one tier lower
const unsigned places_critical = 12;
const unsigned places_high = 24;

// ---------------------------------------------------------------- longest wait

// Longest time between two updates of one NPC under full overload, ms. Below 1000 on purpose: shedule_Update is told
// at most 1000 ms of elapsed time (see ProcessStep), so a longer wait would lose game time (wounds, timers of scripts).
// A distant NPC waits up to 625 ms without any overload
inline unsigned longest_wait(tier t)
{
	static const unsigned limits[tier_count] = {0, 0, 250, 450, 650, 800};
	return limits[t];
}

// How far the tier has given way, 0..1. Mildest step first: the idle go before the low, the low before the normal, and
// the high last. The critical never wait
inline float give_way(tier t, float level)
{
	if (t <= tier_critical)
		return 0.f;
	return std::min(std::max(level * 4.f - float(tier_idle - t), 0.f), 1.f);
}

// The longest wait now. interval: the NPC's own time between updates without overload
inline unsigned wait_limit(tier t, unsigned interval, float level)
{
	const unsigned longest = longest_wait(t);
	return longest <= interval ? interval : interval + unsigned(float(longest - interval) * give_way(t, level));
}

// If even that is more than the ceiling of a frame lets through, the waits go on growing, one step after the other in
// this order, until it fits. Without it the ceiling alone decided and everybody got late, the important too.
// The first round stays below the second that one update can make up for (see longest_wait), for everybody
enum rank : unsigned char { rank_idle, rank_low, rank_normal, rank_kept, rank_high, rank_critical };
struct squeeze_step { rank who; unsigned wait_ms; };
const squeeze_step squeeze_steps[] = {
	{rank_idle, 900}, {rank_low, 900}, {rank_normal, 900}, {rank_kept, 650}, {rank_high, 350},
	{rank_idle, 2000}, {rank_low, 2000}, {rank_normal, 2000}, {rank_kept, 950}, {rank_high, 450}, {rank_critical, 300},
	{rank_idle, 2700}, {rank_low, 2700}, {rank_normal, 2700}, {rank_kept, 2000}, {rank_high, 900}, {rank_critical, 600},
};
const float squeeze_first_round = 5.f; // the steps below a second
const float squeeze_most = float(sizeof(squeeze_steps) / sizeof(squeeze_steps[0]));

inline rank rank_of(tier t, bool kept)
{
	return t <= tier_critical ? rank_critical : t == tier_high ? rank_high : t == tier_normal ? (kept ? rank_kept : rank_normal)
		: t == tier_low ? rank_low : rank_idle;
}

// The longest wait with the first `squeeze` steps taken; the last of them may be taken in part. 0: wait_limit
inline unsigned squeezed_limit(tier t, bool kept, unsigned interval, float level, float squeeze)
{
	unsigned wait = wait_limit(t, interval, level);
	const rank who = rank_of(t, kept);
	for (const squeeze_step& s : squeeze_steps)
	{
		if (squeeze <= 0.f)
			break;
		if (s.who == who && s.wait_ms > wait)
			wait += unsigned(float(s.wait_ms - wait) * std::min(squeeze, 1.f));
		squeeze -= 1.f;
	}
	return wait;
}

// Optional parts of an update are left out only as the very last step, and only by those who matter least
inline bool may_trim(tier t) { return t >= tier_low; }

// ---------------------------------------------------------------- overload

// 50 fps. With 200 NPCs 14 ms gave no more fps than 20 (37.8 and 37.7; 33 ms: 31.1), but steps in earlier
const float automatic_target_ms = 1000.f / 50.f;

struct overload
{
	float level = 0.f;    // 0 - everything as without ai_priority, 1 - every tier but the critical gives way fully
	bool trim = false;    // leave out optional parts
	float need = 0.f;     // average of the need below
	float squeeze = 0.f;  // steps of squeeze_steps taken: every tier has given way and it is still too much
	float frame_ms = 0.f; // averages over about a quarter of a second
	float think_ms = 0.f;
	float rest_ms = 0.f;  // the frame without NPC thinking; a single frame counts with two targets at most
	float held = 0.f;     // share of frames that waited for the game thread
	float behind = 0.f;   // share of frames in which more was due than the ceiling lets through (see plan)
	float over_s = 0.f;   // how long there has been too much
	unsigned triggers = 0;
	double active_ms = 0.0;

	void reset_averages() { frame_ms = think_ms = rest_ms = held = behind = over_s = level = need = squeeze = 0.f; trim = false; }

	// Once a frame. think: time spent on NPC updates. was_held: the game thread was still busy when the picture was
	// done; if it was not, NPCs thinking less would not make a frame shorter, and they are left alone.
	// was_behind: plan() could not let everyone through who was due. Such a frame is short only because work was left
	// over, so it must not count as the load being gone
	// needed: thinking a frame that would meet every deadline, as a share of the ceiling (see plan)
	void frame(float sample_ms, float think, bool was_held, bool was_behind, float target_ms, float needed = 0.f)
	{
		if (level > 0.f)
			active_ms += sample_ms;
		// One long frame (a save, a level part being loaded) is no overload
		const float sample = std::min(sample_ms, target_ms * 2.f);
		const float share = std::min(sample / 250.f, 1.f);
		if (frame_ms == 0.f)
		{
			frame_ms = std::min(sample, target_ms);
			think_ms = std::min(think, target_ms);
			rest_ms = std::min(std::max(sample_ms - think, 0.f), target_ms);
		}
		frame_ms += (sample - frame_ms) * share;
		think_ms += (std::min(think, target_ms * 2.f) - think_ms) * share;
		rest_ms += (std::min(std::max(sample_ms - think, 0.f), target_ms * 2.f) - rest_ms) * share;
		held += ((was_held ? 1.f : 0.f) - held) * share;
		behind += ((was_behind ? 1.f : 0.f) - behind) * share;

		const float seconds = sample / 1000.f;
		const bool too_much = think_ms > target_ms * 0.2f && ((frame_ms > target_ms && held > 0.6f) || behind > 0.5f);
		over_s = too_much ? over_s + seconds : 0.f;

		if (too_much)
		{
			// Half a second of it before anything happens, then in small steps: 1 to 5 s until the last one
			if (level > 0.f || over_s >= 0.5f)
			{
				if (level == 0.f)
					++triggers;
				level = std::min(level + seconds * std::min(std::max((frame_ms / target_ms - 1.f) * 2.f, 0.2f), 1.f), 1.f);
			}
		}
		// Waits that were squeezed come back first; as long as they are, the load is not gone
		else if (level > 0.f && squeeze == 0.f && behind < 0.05f && (frame_ms < target_ms * 0.85f || held < 0.3f || think_ms < target_ms * 0.05f))
			level = std::max(level - seconds / 3.f, 0.f); // back in 3 s at the fastest
		// Between the two marks nothing moves, so the state does not flicker

		// A tenth too much takes a step in 2.5 s. One long frame moves the average, not the waits
		need += (std::min(needed, 3.f) - need) * share;
		if (level >= 1.f && need > 1.f)
			squeeze = std::min(squeeze + seconds * std::min((need - 1.f) * 4.f, 3.f), squeeze_most);
		else if (squeeze > 0.f && need < 0.97f)
			squeeze = std::max(squeeze - seconds * std::min((0.97f - need) * 4.f, 3.f), 0.f);

		if (level >= 0.9f)
			trim = true;
		else if (level < 0.6f)
			trim = false;
	}
};

// ---------------------------------------------------------------- how much thinking a frame

// What all NPC updates of one frame may take under overload, ms (console variable ai_priority_think_share).
// least_share 1 and more: one whole target frame, whatever else the frame holds. That was the only rule, and with it
// the thinking alone fills the target, so every millisecond saved elsewhere went into more thinking and not into a
// shorter frame.
// Below 1: what the rest of the frame (rest_ms: everything but NPC thinking) leaves free of the target, and never less
// than that share of the target, so that the frame comes back to the target and stays there
inline float think_ceiling_ms(float target_ms, float rest_ms, float least_share)
{
	if (!(least_share < 1.f))
		return target_ms;
	const float least = target_ms * std::max(least_share, 0.f);
	return std::min(std::max(target_ms - std::max(rest_ms, 0.f), least), target_ms);
}

// With a ceiling below the whole target an NPC could wait past the second that one update can make up for
// (see longest_wait). So after this long it runs, whatever the ceiling says
const unsigned hard_wait_ms = 900;

// ---------------------------------------------------------------- whose turn is it

struct request
{
	std::size_t index;    // the caller's item
	unsigned deadline;    // due time + allowed delay
	unsigned cost_us;     // predicted
	tier level;
	bool run;             // set by plan()
	unsigned hard = unsigned(-1); // game time from which it runs whatever the ceiling says; -1: never (the old rule)
};

// Earliest deadline first, and per frame only as much as is needed to meet every deadline: the largest
// (work up to a deadline) / (time left until it) over all deadlines. Ageing is built in: the deadline of a waiting NPC
// comes nearer until it is the first of all, so nobody starves, whatever its tier.
// ceiling_us: no more than this a frame, however late they are (the first one always runs).
// Returns true if more was due than that. need: the work of this frame that meets every deadline, as a share of the ceiling
inline bool plan(request* first, request* last, unsigned now, unsigned frame_time, unsigned ceiling_us, float* need = nullptr)
{
	const auto earlier = [](const request& a, const request& b)
	{
		return a.deadline != b.deadline ? a.deadline < b.deadline : a.level != b.level ? a.level < b.level : a.index < b.index;
	};
	std::sort(first, last, earlier);

	frame_time = std::max(frame_time, 1u);
	unsigned long long sum = 0, must = 0;
	double budget = 0.0;
	for (const request* r = first; r != last; ++r)
	{
		sum += r->cost_us;
		const unsigned left = r->deadline > now + frame_time ? r->deadline - now : frame_time;
		budget = std::max(budget, double(sum) * frame_time / left);
		if (left == frame_time)
			must = sum;
	}

	if (need)
		*need = float(budget / std::max(ceiling_us, 1u));

	request* place = first;
	if (must > ceiling_us)
	{
		// More is due than fits. Up to 40 % of the frame's share goes to the two top tiers first, in order of tier; the rest
		// goes by deadline as before, with a head start of 40 ms a tier. The first of the rest always runs, even if that takes a little more than the
		// ceiling: so there is progress for everybody in every frame
		std::sort(first, last, [&](const request& a, const request& b)
		{
			const unsigned long long x = a.deadline + a.level * 40ull, y = b.deadline + b.level * 40ull;
			return x != y ? x < y : a.index < b.index;
		});
		unsigned long long reserved = 0;
		for (const tier top : {tier_critical, tier_high})
		{
			for (request* r = place; r != last; ++r)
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
	for (request* r = first; r != last; ++r)
	{
		sum += r->cost_us;
		const bool forced = r->deadline <= now + frame_time;
		open = open && (r <= place || sum <= ceiling_us) && (forced || double(sum) <= budget);
		r->run = open || r->hard <= now + frame_time;
	}
	return must > ceiling_us;
}

// ---------------------------------------------------------------- counters

// Since the start of the game or the last reset. Written on the scheduler's thread, read when it does not run
struct counters
{
	unsigned updates[tier_count] = {};      // NPC updates made while ai_priority is on
	unsigned delayed[tier_count] = {};      // of these: put off by ai_priority, for one frame or more
	unsigned longest_wait[tier_count] = {}; // ms between two updates
	unsigned trimmed[tier_count] = {};      // optional parts left out
	unsigned forced[tier_count] = {};       // updates made because the longest wait was over
	unsigned passes = 0, acted = 0;         // scheduler passes, and those in which the priorities decided
};
}
