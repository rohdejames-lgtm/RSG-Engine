#pragma once
// ai_sense_batch: which turn of an NPC's two-turn vision cycle was already done ahead of its update.
// Even turns make the frustum query, which can be repeated; odd turns trace the rays, which move the
// visibility values on by the time passed and so count once per turn. No engine types: tests/scheduler.

struct ai_sense_stamp
{
	unsigned stage = 0;
	unsigned frame = 0;
	bool done = false;

	static bool rays(unsigned turn) { return (turn % 2) != 0; }

	// Before the updates: is there work to do ahead for this turn?
	bool wanted(unsigned turn, unsigned now) const
	{
		if (!done || (stage != turn))
			return true;
		return !rays(turn) && (frame != now);
	}

	void mark(unsigned turn, unsigned now)
	{
		stage = turn;
		frame = now;
		done = true;
	}

	// In the update: true when the turn's work is done and must not be repeated. A query from an earlier
	// frame (the update was put off) is not used; rays are, whenever they were traced
	bool take(unsigned turn, unsigned now)
	{
		if (!done || (stage != turn))
			return false;
		done = false;
		return rays(turn) || (frame == now);
	}
};
