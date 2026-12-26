#include "stdafx.h"
#pragma hdrstop
#include "rare_costs.h"
#include "load_times.h"
#include <mutex>

namespace rare_costs
{
bool on = false;

namespace
{
	struct cost
	{
		u32 count, items, longest_items;
		u64 ticks, longest;
		u64 record; // longest since the start of the game
		string128 what;
	};

	const LPCSTR names[kind_count] = {
		"destroy queue (objects)", "  of it net_Relcase of all objects", "first use of a sound", "game graph search (points)",
		"  of them 2000 m or more, or no way", "UI file parsed"
	};

	std::mutex guard;
	cost costs[kind_count] = {};

	double ms(u64 ticks) { return double(ticks) * 1000. / double(CPU::qpc_freq); }
}

void add(kind k, u64 ticks, u32 items, LPCSTR what)
{
	if (load_times::running())
		return;
	std::lock_guard<std::mutex> lock(guard);
	cost& C = costs[k];
	++C.count;
	C.items += items;
	C.ticks += ticks;
	if (ticks > C.longest)
	{
		C.longest = ticks;
		C.longest_items = items;
		strncpy_s(C.what, what ? what : "", _TRUNCATE);
	}
	if (ticks > C.record)
		C.record = ticks;
}

void write()
{
	std::lock_guard<std::mutex> lock(guard);
	for (int k = 0; k < kind_count; ++k)
	{
		cost& C = costs[k];
		if (!C.count)
			continue;
		Msg("* mt_frame_log, seldom: %-36s %5u times, %7u in all, %8.3f ms; longest %7.3f ms with %u %s, since the start %.3f",
		    names[k], C.count, C.items, ms(C.ticks), ms(C.longest), C.longest_items, C.what, ms(C.record));
		const u64 record = C.record;
		C = {};
		C.record = record;
	}
}
}
