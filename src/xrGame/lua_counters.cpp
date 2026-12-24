#include "pch_script.h"
#include "lua_counters_core.h"
#include "lua_counters.h"
#include "ai_space.h"
#include "script_engine.h"
#include "lua_gc_beside.h"

extern lua_gc_beside lua_beside; // Level.cpp

namespace lua_counters
{
	static unsigned long long ticks()
	{
		return CPU::QPC();
	}

	void start()
	{
		lua_beside.stats = lua_gc_beside::statistics();
		lua_counters_core::start(ai().script_engine().lua(), &ticks);
	}

	void stop()
	{
		lua_counters_core::stop();
	}

	// Main thread, before GameThread starts: nobody lends the state now
	void report(u32 frames)
	{
		// The scripts were started again: this state is gone
		if (lua_counters_core::current().lua != ai().script_engine().lua())
		{
			start();
			return;
		}
		lua_counters_core::report([](const char* line) { Msg("*   %s", line); }, frames, double(CPU::qpc_freq));
		// Part of "asked by the engine" above, but not on the game thread; it only waits
		const lua_gc_beside::statistics& b = lua_beside.stats;
		if (b.offers && frames)
			Msg("*     of it on another core: %.1f us/frame; the game thread waited %.1f us/frame for it; %.2f of %.2f offers a frame taken",
			    b.work_ticks * 1000000.0 / CPU::qpc_freq / frames, b.wait_ticks * 1000000.0 / CPU::qpc_freq / frames,
			    double(b.taken) / frames, double(b.offers) / frames);
		lua_beside.stats = lua_gc_beside::statistics();
	}
}
