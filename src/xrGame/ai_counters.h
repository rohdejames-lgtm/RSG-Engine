#pragma once
// ai_counters 1: counts and times the calls listed in ai_counters_core.h and
// writes the averages to the log every ten seconds. Measuring only.
#include "ai_counters_core.h"
#include "../xrCore/_math.h"

namespace ai_counters
{
	extern int enabled; // console variable ai_counters
	extern table counters;

	struct scope
	{
		IC scope(kind k) : m_kind(k), m_start(enabled ? CPU::QPC() : 0) {}

		IC ~scope()
		{
			if (m_start)
				counters.add(m_kind, CPU::QPC() - m_start);
		}

	private:
		kind m_kind;
		u64 m_start;
	};

	// Once a frame, main thread
	void on_frame();
}
