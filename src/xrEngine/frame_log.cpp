#include "stdafx.h"
#include "frame_log.h"
#include "../xrCore/frame_loads.h"
#include "../xrCore/rare_costs.h"

namespace frame_log
{
int enabled = 0;
bool on = false;
bool tables = false;
stamps current;

static table rows;
static u64 written = 0;

void begin()
{
	const bool measure = enabled || frame_loads::paged;
	if (!measure && !on)
		return;
	const u64 now = CPU::QPC();
	const double ms_per_tick = 1000. / double(CPU::qpc_freq);
	// "joined" is the last stamp of a frame that ran to its end
	if (on && current.joined)
	{
		if (tables)
			rows.add(current, now, ms_per_tick);
		const int long_after = frame_loads::long_after();
		if (long_after && double(now - current.start) * ms_per_tick > long_after)
		{
			float v[column_count];
			table::split(current, now, ms_per_tick, v);
			string512 text;
			table::long_frame(v, text, sizeof(text));
			frame_loads::stages(text);
		}
	}
	if (!tables)
		written = now;
	if (tables && (now - written > 10 * CPU::qpc_freq || !enabled))
	{
		rows.write([](const char* line) { Msg("%s", line); });
		rows.clear();
		rare_costs::write();
		written = now;
	}
	on = measure;
	tables = enabled != 0;
	rare_costs::on = tables;
	ZeroMemory(&current, sizeof(current));
	current.main_cache = current.game_cache = -1;
	// After the log was written, so that its time is in no frame
	current.start = on ? CPU::QPC() : 0;
}

void drop()
{
	current.joined = 0;
}
}
