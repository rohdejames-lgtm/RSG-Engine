#pragma once
#include <cmath>
// Geometry of "is a friend in my line of fire", the same steps in the same order as
// evaluator_dont_shoot:check_in_los in rx_ff.script. Works on any vector with the methods of
// Fvector; no engine headers: tests/friend_fire builds this file alone.

namespace friend_fire_line
{
	// Closer than this to the hand: in the way, whatever the direction. A Lua number. Anomaly has distance <= 2.1, the
	// companions mod "Idiots" distance < 0.8
	struct closeness
	{
		double distance = 2.1;
		bool strictly = false;
		bool operator()(double d) const { return d < distance || (d == distance && !strictly); }
	};

	// hand: where the shooter's bip01_r_finger02 is, enemy and other: bip01_spine of the two
	template <typename V>
	bool blocks(const V& hand, const V& enemy, const V& other, const closeness& close = closeness())
	{
		const float distance = hand.distance_to(other);
		if (close(distance))
			return true;

		V aim = enemy;
		aim.sub(hand);
		aim.normalize_safe();
		aim.set_length(distance);

		V to_other = other;
		to_other.sub(hand);
		to_other.normalize_safe();
		to_other.set_length(distance);

		// The script also asks with a tolerance of 0, which is never true
		return !!to_other.similar(aim, 1.f);
	}

	enum { nobody = -1, ask_script = -2 };

	// The loop of the script add-on's check_all_in_los (gamma_perf_friend.script): who stands so far from the line that his
	// spine bone cannot be in the way, with "slack" metres of margin, is ruled out by numbers. World:
	//   int id(int i): the i-th one, below 0 to skip him
	//   int place(int id, V& position): 1, 0 to skip him or ask_script
	//   int spine(int id, V& bone): 1, 0 if he is dead, an enemy, unseen or no stalker, or ask_script
	template <typename V, typename World>
	int first_in_line(const V& hand, const V& enemy, const closeness& close, double slack, int count, World& world)
	{
		V direction = enemy;
		direction.sub(hand);
		direction.normalize_safe();
		const double x = hand.x, y = hand.y, z = hand.z, dx = direction.x, dy = direction.y, dz = direction.z;
		const double near_by = close.distance + slack, off = 1 + 2 * slack;
		for (int i = 0; i < count; ++i)
		{
			const int id = world.id(i);
			V at;
			if (id < 0)
				continue;
			int known = world.place(id, at);
			if (known == ask_script)
				return ask_script;
			if (!known)
				continue;
			const double fx = double(at.x) - x, fy = double(at.y) + 0.9 - y, fz = double(at.z) - z;
			const double d = sqrt(fx * fx + fy * fy + fz * fz);
			if (!(d <= near_by || (fabs(fx - dx * d) <= off && fabs(fy - dy * d) <= off && fabs(fz - dz * d) <= off)))
				continue;
			known = world.spine(id, at);
			if (known == ask_script)
				return ask_script;
			if (known && blocks(hand, enemy, at, close))
				return id;
		}
		return nobody;
	}
}
