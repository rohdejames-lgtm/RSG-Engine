#pragma once
#include <cstddef>
// The decisions of the skies loaded when the weather needs them (r4_skies_when_needed), without the engine:
// tests/sky_rules tries them. dxEnvironmentRender.cpp does the loading and the drawing.

namespace sky_rules
{
	enum class show
	{
		wanted, // the skies of the two keyframes, as always
		held, // all that was drawn last, with its blend, until the wanted ones are there
		wait // load them now: nothing to hold, or the loading screen hides it
	};

	inline show choose(bool wanted_ready, bool held_ready, bool covered)
	{
		if (wanted_ready)
			return show::wanted;
		return held_ready && !covered ? show::held : show::wait;
	}

	// The keyframe that follows `current` (not in the list: another weather goes on after it) that ends at `time`.
	// The list is sorted by time and goes round at midnight
	template <typename Keyframe, typename TimeOf>
	Keyframe next(const Keyframe* list, size_t count, Keyframe current, float time, TimeOf time_of)
	{
		for (size_t i = 0; i < count; i++)
			if (list[i] == current)
				return list[(i + 1) % count];
		for (size_t i = 0; i < count; i++)
			if (time_of(list[i]) > time)
				return list[i];
		return list[0];
	}

	// Going back and forth between weathers must not read the files again, and a night slept through at many times
	// the speed must not fill a small video card
	const unsigned keep_ms = 60000;
	const unsigned keep_least_ms = 10000;
	const unsigned long long keep_bytes = 512ull << 20;

	// The sky unused for the longest time, and the size of all unused ones
	inline bool unload(unsigned unused_ms, unsigned long long unused_bytes)
	{
		return unused_ms > keep_ms || (unused_ms > keep_least_ms && unused_bytes > keep_bytes);
	}
}
