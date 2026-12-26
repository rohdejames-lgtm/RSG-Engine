#include "stdafx.h"
#pragma hdrstop
#include "load_times.h"
#include <algorithm>
#include <atomic>
#include <mutex>

namespace load_times
{
namespace
{
	struct entry
	{
		const char* name;
		u64 start, end;
		u32 depth;
		bool aside; // not on the thread the load began on
	};

	struct total
	{
		const char* name;
		u32 count;
		u64 ticks;
	};

	std::mutex guard; // the lines, the start and the number of the load
	xr_vector<entry> entries;
	xr_vector<total> sums;
	u64 load_start = 0;
	DWORD load_thread = 0;
	u32 loads = 0;
	std::atomic<u32> current{0}; // number of the load that runs, 0: none
	thread_local u32 open_steps = 0;

	double ms(u64 from, u64 to) { return to > from ? double(to - from) * 1000. / double(CPU::qpc_freq) : 0.; }
}

void begin()
{
	std::lock_guard<std::mutex> lock(guard);
	entries.clear();
	sums.clear();
	load_thread = GetCurrentThreadId();
	load_start = CPU::QPC();
	current = ++loads;
}

void end()
{
	std::lock_guard<std::mutex> lock(guard);
	if (!current)
		return;
	const u64 now = CPU::QPC();
	current = 0;

	std::stable_sort(entries.begin(), entries.end(), [](const entry& a, const entry& b)
	{
		return a.start != b.start ? a.start < b.start : a.depth < b.depth;
	});

	double in_steps = 0;
	Msg("* level load, times in ms: begin, duration, step (+ = beside the thread that loads)");
	for (const entry& E : entries)
	{
		if (!E.aside && !E.depth)
			in_steps += ms(E.start, E.end);
		Msg("* level load %9.1f %9.1f  %*s%s%s", ms(load_start, E.start), ms(E.start, E.end), int(E.depth * 2), "",
		    E.aside ? "+ " : "", E.name);
	}
	for (const auto& S : sums)
		Msg("* level load, somewhere in these: %u x %s, %.1f ms", S.count, S.name, ms(0, S.ticks));
	const double total = ms(load_start, now);
	Msg("* level load total %.1f ms, of it %.1f outside of these steps", total, std::max(0., total - in_steps));
	entries.clear();
}

u32 running() { return current; }

void sum(const char* name, u64 ticks)
{
	std::lock_guard<std::mutex> lock(guard);
	if (!current)
		return;
	for (total& S : sums)
	{
		if (S.name != name)
			continue;
		++S.count;
		S.ticks += ticks;
		return;
	}
	sums.push_back({name, 1, ticks});
}

step::step(const char* name) : m_name(name), m_start(CPU::QPC()), m_load(current), m_depth(open_steps++)
{
}

step::~step()
{
	const u64 now = CPU::QPC();
	--open_steps;
	{
		std::lock_guard<std::mutex> lock(guard);
		if (m_load && m_load == current)
		{
			entries.push_back({m_name, m_start, now, m_depth, GetCurrentThreadId() != load_thread});
			return;
		}
	}
	// It began before the load or was over after it, like the collision tree of a large level
	Msg("* level load, outside of a load %9.1f ms  %s", ms(m_start, now), m_name);
}
}
