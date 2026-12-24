#pragma once
// ai_compare 1: see ai_compare_core.h. Differences go to
// appdata/logs/ai_compare_<date>.csv, counters to the log every ten seconds.
#include "ai_compare_core.h"

class CObject;

namespace ai_compare
{
	extern int enabled; // console variable ai_compare
	extern int log_max; // console variable ai_compare_log_max: lines a second

	// Any thread that runs NPC updates. "equal" as for journal::add.
	void add(int kind, const char* kind_name, const CObject* observer, const CObject* target, float old_value,
	         float new_value, bool has_new, bool equal, u32 age_ms, float distance, int relation, u32 flags);
	// Once a frame, main thread
	void on_frame();
	// Level unload, scripts loaded again
	void reset();
}
