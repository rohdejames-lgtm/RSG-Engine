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
		uint32_t quiet; // ready ones that were below the threshold: nothing to remember
		uint32_t voices; // ready ones whose voice told the listener something
		uint32_t why[8]; // in full, by reason
		uint32_t by_script, by_relation, by_answers; // doubted, by what had changed
		uint32_t late; // live although no script had run: the listener was not in the state judged from
	};

	// Why a sound went the old way
	enum reason
	{
		why_other = 0, // listener without memories, dead or ignored source
		why_no_facts, // the source is not the one the facts are about
		why_hit, // the hit callback runs for a hit of 0
		why_enemy, // the enemy callback has to be asked
		why_unseen, // loud and out of sight: visibility
		why_note, // the script's table cannot be written directly
		why_waits, // after one of these from the same source; never the last word
		reasons
	};

	inline counts& count()
	{
		static counts all = {};
		return all;
	}

	void report(uint32_t frames);
}
