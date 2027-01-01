#pragma once
#include "frame_log_core.h"

namespace frame_log
{
	extern int enabled; // mt_frame_log
	// Stamps of this frame are taken, for mt_frame_log and for the long frames of a paged world; changes only on the
	// main thread between the joins and the next frame
	extern bool on;
	extern bool tables; // this frame counts for mt_frame_log: its table and the costs the renderer adds
	extern stamps current;

	IC void mark(u64& field)
	{
		if (on)
			field = CPU::QPC();
	}

	struct span
	{
		u64* const stamp;
		span(int task) : stamp(on ? current.task[task] : nullptr) { if (stamp) stamp[0] = CPU::QPC(); }
		~span() { if (stamp) stamp[1] = CPU::QPC(); }
	};

	// Main thread, start of a frame that will be drawn. Writes the table every ten seconds
	void begin();
	// The frame was left before its end
	void drop();
}
