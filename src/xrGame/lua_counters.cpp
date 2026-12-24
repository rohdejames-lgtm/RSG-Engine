#include "pch_script.h"
#include "lua_counters_core.h"
#include "lua_counters.h"
#include "ai_space.h"
#include "script_engine.h"

namespace lua_counters
{
	static unsigned long long ticks()
	{
		return CPU::QPC();
	}

	void start()
	{
		lua_counters_core::start(ai().script_engine().lua(), &ticks);
	}

	void stop()
	{
		lua_counters_core::stop();
	}

	void report(u32 frames)
	{
		// The scripts were started again: this state is gone
		if (lua_counters_core::current().lua != ai().script_engine().lua())
		{
			start();
			return;
		}
		lua_counters_core::report([](const char* line) { Msg("*   %s", line); }, frames, double(CPU::qpc_freq));
	}
}
