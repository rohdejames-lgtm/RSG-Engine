#include "stdafx.h"
#pragma hdrstop
#include "frame_loads.h"
#include "load_times.h"
#include <atomic>
#include <mutex>

namespace frame_loads
{
int limit_ms = 250;
bool paged = false;

namespace
{
	const LPCSTR names[kind_count] = {"objects", "models", "motions", "textures", "waits for textures", "sounds", "shaders", "files slow to open", "steps"};
	const LPCSTR one[kind_count] = {"object", "model", "motions", "texture", "wait for", "sound", "shader", "file", "step"};
	const u32 max_longest = 8;

	struct entry
	{
		u64 ticks;
		kind k;
		bool aside;
		string128 name;
	};

	struct sum
	{
		u32 count;
		u64 ticks;
	};

	std::mutex guard; // sums and longest
	sum sums[2][kind_count] = {}; // 0: main and game thread, 1: all others
	entry longest[max_longest]; // the longest first
	u32 longest_count = 0;
	std::atomic<bool> any{false};

	std::atomic<DWORD> main_thread{0};
	thread_local bool is_game = false;
	u64 frame_start = 0; // main thread only
	string512 stage_text = ""; // main thread only

	double ms(u64 ticks) { return double(ticks) * 1000. / double(CPU::qpc_freq); }

	void append_sums(xr_string& line, const sum (&of)[kind_count])
	{
		bool first = true;
		for (int k = 0; k < kind_count; ++k)
		{
			if (!of[k].count)
				continue;
			string128 part;
			xr_sprintf(part, "%s%u %s %.0f ms", first ? "" : ", ", of[k].count, names[k], ms(of[k].ticks));
			line += part;
			first = false;
		}
		if (first)
			line += "nothing";
	}
}

game_scope::game_scope() : m_before(is_game) { is_game = true; }
game_scope::~game_scope() { is_game = m_before; }

bool holds_frame() { return is_game || GetCurrentThreadId() == main_thread.load(std::memory_order_relaxed); }

int long_after() { return paged && limit_ms > paged_limit_ms ? paged_limit_ms : limit_ms; }

void stages(LPCSTR text) { strncpy_s(stage_text, text, _TRUNCATE); }

void add(kind k, LPCSTR name, u64 ticks)
{
	if (!limit_ms || load_times::running() || (k == step && ms(ticks) < 1.))
		return;
	const bool aside = !is_game && GetCurrentThreadId() != main_thread.load(std::memory_order_relaxed);

	std::lock_guard<std::mutex> lock(guard);
	sum& S = sums[aside][k];
	++S.count;
	S.ticks += ticks;
	any.store(true, std::memory_order_relaxed);

	// What held up the frame goes before what ran beside it
	const auto before = [aside, ticks](const entry& E) { return aside != E.aside ? !aside : ticks > E.ticks; };
	u32 at = longest_count;
	while (at && before(longest[at - 1]))
		--at;
	if (at == max_longest)
		return;
	if (longest_count < max_longest)
		++longest_count;
	for (u32 i = longest_count - 1; i > at; --i)
		longest[i] = longest[i - 1];
	entry& E = longest[at];
	E.ticks = ticks;
	E.k = k;
	E.aside = aside;
	strncpy_s(E.name, name ? name : "", _TRUNCATE);
}

void next_frame(bool played)
{
	main_thread.store(GetCurrentThreadId(), std::memory_order_relaxed);
	const u64 now = CPU::QPC();
	const u64 took = frame_start ? now - frame_start : 0;
	frame_start = now;

	const bool write = played && limit_ms && ms(took) > double(long_after()) && !load_times::running();
	string512 stages_of_it;
	xr_strcpy(stages_of_it, stage_text);
	stage_text[0] = 0;
	if (!write && !any.load(std::memory_order_relaxed))
		return;

	xr_string line;
	{
		std::lock_guard<std::mutex> lock(guard);
		if (write)
		{
			string128 part;
			xr_sprintf(part, "* long frame, %.0f ms. Main and game thread: ", ms(took));
			line = part;
			append_sums(line, sums[0]);
			line += ". Beside them: ";
			append_sums(line, sums[1]);
			for (u32 i = 0; i < longest_count; ++i)
			{
				const entry& E = longest[i];
				string256 item;
				xr_sprintf(item, "%s%s %s %.0f ms%s", i ? ", " : ". Longest: ", one[E.k], E.name, ms(E.ticks),
				           E.aside ? " (beside)" : "");
				line += item;
			}
			if (stages_of_it[0])
			{
				line += ". Stages, ms: ";
				line += stages_of_it;
			}
		}
		ZeroMemory(sums, sizeof(sums));
		longest_count = 0;
		any.store(false, std::memory_order_relaxed);
	}
	if (write)
		Msg("%s", line.c_str());
	// The time of writing belongs to no frame
	if (write)
		frame_start = CPU::QPC();
}
}
