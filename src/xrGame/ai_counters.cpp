#include "stdafx.h"
#include "ai_counters.h"
#include "lua_counters.h"
#include "enemy_answer_zones.h"
#include "hearing_scripts.h"
#include "evaluator_answers.h"
#include "visible_rules.h"
#include "../xrEngine/device.h"

namespace ai_counters
{
	int enabled = 0;
	table counters;

	static u32 period_start_ms = 0;
	static u32 period_frames = 0;

	void on_frame()
	{
		if (!enabled)
		{
			if (period_start_ms)
				lua_counters::stop();
			period_start_ms = 0;
			return;
		}

		if (!period_start_ms)
		{
			// Switched on: drop what a previous period left behind
			totals unused;
			counters.take(unused);
			lua_counters::start();
			enemy_zones::report(0);
			hearing_scripts::report(0);
			evaluator_answers::report(0);
			planner_answers::report(0);
			visible_rules::report(0);
			period_start_ms = Device.dwTimeGlobal ? Device.dwTimeGlobal : 1;
			period_frames = 0;
			return;
		}

		++period_frames;
		if (Device.dwTimeGlobal - period_start_ms < 10000)
			return;

		totals t;
		counters.take(t);
		Msg("* ai_counters, %u frames:", period_frames);
		for (int k = 0; k < kind_count; ++k)
		{
			string256 line;
			format(line, sizeof(line), k, t, CPU::qpc_freq, period_frames);
			Msg("*   %s", line);
		}
		enemy_zones::report(period_frames);
		hearing_scripts::report(period_frames);
		evaluator_answers::report(period_frames);
		planner_answers::report(period_frames);
		visible_rules::report(period_frames);
		lua_counters::report(period_frames);
		period_start_ms = Device.dwTimeGlobal ? Device.dwTimeGlobal : 1;
		period_frames = 0;
	}
}
