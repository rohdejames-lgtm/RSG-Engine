#include "stdafx.h"
#include "frame_log.h"
#include "../xrCore/rare_costs.h"

namespace frame_log
{
int enabled = 0;
bool on = false;
stamps current;

static table rows;
static u64 written = 0;

void begin()
{
	if (!enabled && !on)
		return;
	const u64 now = CPU::QPC();
	// "joined" is the last stamp of a frame that ran to its end
	if (on && current.joined)
		rows.add(current, now, 1000. / double(CPU::qpc_freq));
	if (!on)
		written = now;
	if (now - written > 10 * CPU::qpc_freq || !enabled)
	{
		rows.write([](const char* line) { Msg("%s", line); });
		rows.clear();
		rare_costs::write();
		written = now;
	}
	on = enabled != 0;
	rare_costs::on = on;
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
