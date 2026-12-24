#pragma once

// ai_think_ahead: the parallel phase of NPC thinking. Everything in the updates of one scheduler pass that only
// reads the world and writes nothing but the NPC's own buffers runs here, for all NPCs due in the frame, before the
// first of these updates; the scheduler's thread works along and goes on when all of it is done. The updates then run
// one after the other in their old order and find that work done.
// On 2 to 8 threads by itself: as many as the processor has and -max-threads allows, never more than 8 and never
// more than there is work. The answers do not depend on that number: an item's work reads what no item writes and
// writes what no other item reads.
// Free of engine dependencies, as xrShedulerPriority.h: tests/scheduler runs this very code under the thread sanitizer.
#include <atomic>
#include <cstddef>

namespace sheduler_ahead
{
const unsigned max_lanes = 8;

// pool_threads: threads the worker pool may use, the caller included (0: not known, taken as 1)
inline unsigned lanes(unsigned pool_threads, std::size_t items)
{
	unsigned count = pool_threads ? pool_threads : 1;
	if (count > max_lanes)
		count = max_lanes;
	if (count > items)
		count = unsigned(items);
	return count ? count : 1;
}

// body(item) once for every item below count, on that many lanes. parallel(lanes, lane_body) runs lane_body(lane)
// for every lane, one of them on the calling thread, and returns when all are done. Which lane takes which item is
// open; nothing may depend on it
template <class Parallel, class Body>
inline void run(std::size_t count, unsigned lane_count, Parallel&& parallel, Body&& body)
{
	if (lane_count <= 1 || count <= 1)
	{
		for (std::size_t item = 0; item < count; ++item)
			body(item);
		return;
	}
	std::atomic<std::size_t> next{0};
	parallel(lane_count, [&](unsigned)
	{
		for (std::size_t item = next.fetch_add(1, std::memory_order_relaxed); item < count;
		     item = next.fetch_add(1, std::memory_order_relaxed))
			body(item);
	});
}
}
