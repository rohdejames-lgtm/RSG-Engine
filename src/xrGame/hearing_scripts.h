#pragma once
#include <cstdint>

// mt_hearing 2: every listener judges its sounds of a frame before the first one is given out. A judgement stands while
// nothing it was made from has changed. Only scripts change such things while sounds are given out, so everything that
// calls one from there says so by raising this number, unless the script promised to change nothing (docs/hearing.md).
// Game thread only.
namespace hearing_scripts
{
	inline uint32_t& ran()
	{
		static uint32_t number = 0;
		return number;
	}

	// ai_counters 1
	struct counts
	{
		uint32_t sounds; // given to stalkers
		uint32_t repeated; // of them: the listener had judged the same source in this frame
		uint32_t ready; // taken as judged beforehand
		uint32_t live; // judged again on the game thread
		uint32_t in_full; // the old way: a script had to be asked, voice data, mutants
		uint32_t doubted; // times a script made the judgements of others out of date
	};

	inline counts& count()
	{
		static counts all = {};
		return all;
	}

	void report(uint32_t frames);
}
