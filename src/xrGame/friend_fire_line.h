#pragma once
// Geometry of "is a friend in my line of fire", the same steps in the same order as
// evaluator_dont_shoot:check_in_los in rx_ff.script. Works on any vector with the methods of
// Fvector; no engine headers: tests/friend_fire builds this file alone.

namespace friend_fire_line
{
	// hand: where the shooter's bip01_r_finger02 is, enemy and other: bip01_spine of the two
	template <typename V>
	bool blocks(const V& hand, const V& enemy, const V& other)
	{
		const float distance = hand.distance_to(other);
		if (double(distance) <= 2.1) // a Lua number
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
}
