// Checks src/xrGame/friend_fire_line.h against a line by line port of
// evaluator_dont_shoot:check_in_los in rx_ff.script, and the engine's order of the tests
// (geometry first) against the script's (alive, relation, seen, then geometry).
#include "friend_fire_line.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

// The methods of Fvector that are used, as in src/xrCore/_vector3d.h
struct vec
{
	float x, y, z;
	vec& sub(const vec& p) { x -= p.x; y -= p.y; z -= p.z; return *this; }
	vec& mul(float s) { x *= s; y *= s; z *= s; return *this; }
	float magnitude() const { return sqrtf(x * x + y * y + z * z); }
	vec& set_length(float l) { return mul(l / magnitude()); }
	float distance_to(const vec& v) const
	{
		return sqrtf((x - v.x) * (x - v.x) + (y - v.y) * (y - v.y) + (z - v.z) * (z - v.z));
	}
	int similar(const vec& v, float e) const
	{
		return fabsf(x - v.x) < e && fabsf(y - v.y) < e && fabsf(z - v.z) < e;
	}
	vec& normalize_safe()
	{
		float m = x * x + y * y + z * z;
		if (m > std::numeric_limits<float>::min())
		{
			m = sqrtf(1 / m);
			x *= m; y *= m; z *= m;
		}
		return *this;
	}
};

struct npc
{
	vec spine;
	bool alive, seen;
	int relation;
};

// The script. Lua's vec_sub makes a new vector; numbers are doubles; similar gives 0 or 1
static vec vec_sub(vec a, const vec& b) { return a.sub(b); }

static bool script_geometry(const vec& pos, const vec& be_pos, const vec& friend_pos)
{
	const double friend_dist = pos.distance_to(friend_pos);
	if (friend_dist <= 2.1)
		return true;
	vec dir_aim = vec_sub(be_pos, pos).normalize_safe();
	vec dir_friend = vec_sub(friend_pos, pos).normalize_safe();
	vec vec_be = dir_aim;
	vec_be.set_length(float(friend_dist));
	vec& vec_who = dir_friend.set_length(float(friend_dist));
	if (vec_who.similar(vec_be, 0) == 1)
		return true;
	if (vec_who.similar(vec_be, 1) == 1)
		return true;
	return false;
}

static int script_loop(const std::vector<npc>& all, size_t self, const vec& pos, const vec& be_pos)
{
	for (size_t i = 0; i < all.size(); ++i)
		if (i != self && all[i].alive && all[i].relation < 2 && all[i].seen && script_geometry(pos, be_pos, all[i].spine))
			return int(i);
	return -1;
}

static int engine_loop(const std::vector<npc>& all, size_t self, const vec& pos, const vec& be_pos)
{
	for (size_t i = 0; i < all.size(); ++i)
		if (i != self && friend_fire_line::blocks(pos, be_pos, all[i].spine) && all[i].alive && all[i].relation < 2 && all[i].seen)
			return int(i);
	return -1;
}

int main()
{
	std::mt19937 rnd(1);
	auto real = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rnd); };

	int hits = 0, misses = 0;
	for (int n = 0; n < 2000000; ++n)
	{
		const vec hand = { real(-500, 500), real(-20, 20), real(-500, 500) };
		const vec enemy = { hand.x + real(-60, 60), hand.y + real(-5, 5), hand.z + real(-60, 60) };
		vec other;
		if (n & 1)
		{
			// near the line, where the answer is decided by little
			const float t = real(-.2f, 1.5f);
			other = { hand.x + (enemy.x - hand.x) * t + real(-1.5f, 1.5f), hand.y + (enemy.y - hand.y) * t + real(-1.5f, 1.5f),
			          hand.z + (enemy.z - hand.z) * t + real(-1.5f, 1.5f) };
		}
		else
			other = { hand.x + real(-40, 40), hand.y + real(-5, 5), hand.z + real(-40, 40) };

		const bool a = script_geometry(hand, enemy, other), b = friend_fire_line::blocks(hand, enemy, other);
		CHECK(a == b);
		++(a ? hits : misses);
	}
	CHECK(hits > 100000 && misses > 100000);

	// Known cases
	const vec o = { 0, 0, 0 }, e = { 0, 0, 20 };
	CHECK(friend_fire_line::blocks(o, e, vec{ 0, 0, 10 })); // in between
	CHECK(friend_fire_line::blocks(o, e, vec{ 0, 0, 30 })); // behind the enemy: the script says yes too
	CHECK(!friend_fire_line::blocks(o, e, vec{ 0, 0, -10 })); // behind the shooter
	CHECK(friend_fire_line::blocks(o, e, vec{ 0, 0, -2 })); // but closer than 2.1 m
	CHECK(!friend_fire_line::blocks(o, e, vec{ 3, 0, 10 }));
	// The enemy at the hand: no direction, not a number, no
	CHECK(friend_fire_line::blocks(o, o, vec{ 0, 0, 10 }) == script_geometry(o, o, vec{ 0, 0, 10 }));
	CHECK(!friend_fire_line::blocks(o, o, vec{ 0, 0, 10 }));

	// Whole loops: the same first one
	int found = 0;
	for (int n = 0; n < 20000; ++n)
	{
		std::vector<npc> all(40);
		for (npc& i : all)
			i = { { real(-30, 30), real(-2, 2), real(-30, 30) }, real(0, 1) < .8f, real(0, 1) < .6f, int(rnd() % 5) - 1 };
		const size_t self = rnd() % all.size();
		const vec be = all[rnd() % all.size()].spine;
		const int a = script_loop(all, self, all[self].spine, be);
		CHECK(a == engine_loop(all, self, all[self].spine, be));
		found += a >= 0;
	}
	CHECK(found > 1000 && found < 20000);
	printf("friend_fire: ok, %d in line, %d not, %d of 20000 loops found one\n", hits, misses, found);
	return 0;
}
