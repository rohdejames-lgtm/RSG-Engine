#pragma once
// Things that happen seldom and may take long when they do: a mean over all frames hides them. With mt_frame_log 1 the
// log gets their number, time and longest case every ten seconds. Loads are left out, load_times.h is for these.

namespace rare_costs
{
	enum kind
	{
		destroy_queue, // items: objects removed
		destroy_relcase, // of it: every other object is told about each of them
		sound_first_use, // items: 1
		game_graph_search, // items: points visited
		game_graph_long, // of them: route of 2000 m and more, or none found
		ui_file, // items: 1
		kind_count
	};

	extern XRCORE_API bool on; // mt_frame_log; changes at the start of a frame

	// "what" is shown for the longest case
	XRCORE_API void add(kind k, u64 ticks, u32 items, LPCSTR what = 0);
	XRCORE_API void write(); // the lines, then from the start; the longest case of all is kept
}
