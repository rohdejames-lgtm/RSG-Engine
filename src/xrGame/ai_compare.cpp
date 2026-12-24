#include "stdafx.h"
#include "ai_compare.h"
#include "npc_snapshot.h"
#include "../xrEngine/device.h"
#include "../xrEngine/xr_object.h"
#include "../xrCore/FS.h"
#include <ctime>

namespace ai_compare
{
	int enabled = 0;
	int log_max = 50;

	static journal the_log;
	static IWriter* file = nullptr;
	static u32 last_print_ms = 0;
	static bool was_enabled = false;

	void add(int kind, const char* kind_name, const CObject* observer, const CObject* target, float old_value,
	         float new_value, bool has_new, bool equal, u32 age_ms, float distance, int relation, u32 flags)
	{
		record r;
		r.frame = Device.dwFrame;
		r.time_ms = Device.dwTimeGlobal;
		r.kind = kind;
		r.kind_name = kind_name;
		r.observer_id = observer ? observer->ID() : xr_object_id::invalid();
		r.target_id = target ? target->ID() : xr_object_id::invalid();
		r.observer_section = observer ? observer->cNameSect_str() : "";
		r.target_section = target ? target->cNameSect_str() : "";
		r.old_value = old_value;
		r.new_value = new_value;
		r.has_new = has_new;
		r.age_ms = age_ms;
		r.distance = distance;
		r.relation = relation;
		r.flags = flags;
		std::shared_ptr<const npc_frame> frame = npc_snapshot::current();
		r.generation = frame ? frame->head.script_generation : 0;
		the_log.add(r, equal, Device.dwTimeDelta, u32(log_max));
	}

	static void write_lines()
	{
		std::vector<std::string> lines;
		the_log.take_lines(lines);
		if (lines.empty())
			return;

		if (!file)
		{
			time_t now = time(nullptr);
			tm local;
			localtime_s(&local, &now);
			string64 name;
			xr_sprintf(name, "ai_compare_%04d-%02d-%02d_%02d-%02d-%02d.csv", local.tm_year + 1900, local.tm_mon + 1,
			           local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
			file = FS.w_open("$logs$", name);
			if (!file)
				return;
			file->w_string(journal::header());
		}
		for (const std::string& line : lines)
			file->w_string(line.c_str());
		file->flush();
	}

	static void print()
	{
		Msg("* ai_compare:");
		for (int k = 0; k < kind_count; ++k)
		{
			totals t;
			the_log.read(k, t);
			if (!t.asked)
				continue;
			string512 line;
			journal::format(line, sizeof(line), k, t);
			Msg("*   %s", line);
		}
	}

	void on_frame()
	{
		if (!enabled)
		{
			if (was_enabled)
			{
				// Switched off: last lines and totals, then close
				write_lines();
				print();
				if (file)
					FS.w_close(file);
				the_log.reset();
				was_enabled = false;
			}
			return;
		}

		if (!was_enabled)
		{
			was_enabled = true;
			last_print_ms = Device.dwTimeGlobal;
		}

		if (Device.dwTimeGlobal - last_print_ms < 10000)
			return;
		last_print_ms = Device.dwTimeGlobal;
		write_lines();
		print();
	}

	void reset()
	{
		if (was_enabled)
		{
			write_lines();
			print();
		}
		the_log.reset();
	}
}
