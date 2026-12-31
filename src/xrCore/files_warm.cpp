#include "stdafx.h"
#pragma hdrstop
#include "files_warm.h"
#include "files_warm_list.h"
#include "frame_loads.h"
#include "jobs.h"
#include "load_times.h"
#include <atomic>
#include <mutex>

namespace files_warm
{
int on = 1;

namespace
{
	using namespace files_warm_rules;

	const LPCSTR list_name = "files_warm_list.txt";
	const u64 max_file = 64ull * 1024 * 1024; // a larger file is not read ahead
	const u64 max_total = 1024ull * 1024 * 1024; // nor more than this in a session

	std::mutex guard; // used, used_set, gone
	std::vector<std::string> used;
	std::unordered_set<std::string> used_set, gone;
	std::vector<entry> before; // written by start(), then read only
	// Folders the engine writes into while the game runs: the saves with their pictures, logs, screenshots, the
	// shader cache. Nothing in them is noted or read ahead. Written by start() before "started", then read only
	std::vector<std::string> written;
	std::atomic<bool> started{false};
	std::atomic<bool> stopping{false};
	struct reading_job
	{
		CancelToken cancel;
		JobHandle job;
	};
	reading_job* reading = nullptr; // on the heap: an exit without stop() must not wait for the job in a destructor

	bool wait_for_play()
	{
		// a level that loads needs the disk for itself
		while (!stopping.load(std::memory_order_relaxed) && (load_times::running() || !on))
			Sleep(200);
		return !stopping.load(std::memory_order_relaxed);
	}

	void read_all(bool (*sound)(LPCSTR))
	{
		u64 total = 0;
		u32 opened = 0, sounds = 0, missing = 0;
		for (const entry& e : before)
		{
			if (!wait_for_play())
				break;
			LPCSTR name = e.name.c_str();
			if (!FS.exist(name))
			{
				std::lock_guard<std::mutex> lock(guard);
				gone.insert(e.name);
				++missing;
				continue;
			}
			if (sound && sound(name))
			{
				++sounds;
				continue;
			}
			if (total >= max_total)
				continue;
			IReader* F = FS.r_open(name);
			if (!F)
				continue;
			const u64 size = u64(F->length());
			if (size <= max_file)
			{
				// one byte of every page brings the file into the memory of Windows
				const volatile char* data = static_cast<const char*>(F->pointer());
				char sum = 0;
				for (u64 i = 0; i < size && !stopping.load(std::memory_order_relaxed); i += 4096)
					sum ^= data[i];
				(void)sum;
				total += size;
				++opened;
			}
			FS.r_close(F);
			Sleep(1);
		}
		if (!stopping.load(std::memory_order_relaxed))
			Msg("* files_warm_list: %u sounds made ready, %u other files read (%u MB), %u no longer there", sounds, opened,
			    u32(total >> 20), missing);
	}
}

void note(LPCSTR full_name)
{
	if (!on || !started.load(std::memory_order_relaxed) || load_times::running() || !frame_loads::holds_frame())
		return;
	std::string name(full_name);
	if (!wanted(name) || below_any(name, written))
		return;
	std::lock_guard<std::mutex> lock(guard);
	if (used.size() >= max_names)
		return;
	if (used_set.insert(name).second)
		used.push_back(std::move(name));
}

void start(bool (*sound)(LPCSTR))
{
	if (reading || started.load(std::memory_order_relaxed))
		return;
	string_path file;
	for (LPCSTR folder : {"$app_data_root$", "$game_saves$", "$logs$", "$screenshots$", "$downloads$"})
		if (FS.path_exist(folder))
		{
			FS.update_path(file, folder, "");
			if (file[0])
				written.push_back(file);
		}
	FS.update_path(file, "$app_data_root$", list_name);
	if (FS.exist(file))
		if (IReader* F = FS.r_open(file))
		{
			before = parse(std::string(static_cast<const char*>(F->pointer()), size_t(F->length())));
			FS.r_close(F);
		}
	// a list of an older version may hold such names: they are not read and leave the list
	for (size_t i = before.size(); i--;)
		if (below_any(before[i].name, written))
		{
			gone.insert(before[i].name);
			before.erase(before.begin() + i);
		}
	stopping.store(false, std::memory_order_relaxed);
	started.store(true); // after "written" and "before": note() reads them from other threads
	if (!before.empty())
	{
		reading = new reading_job;
		reading->job = jobs_run([sound] { read_all(sound); }, {JobPriority::Idle, &reading->cancel, "files_warm"});
	}
}

void stop()
{
	if (!started.exchange(false))
		return;
	if (reading)
	{
		stopping.store(true, std::memory_order_relaxed);
		jobs_cancel_group(reading->cancel); // not begun yet: it never does
		jobs_wait(std::move(reading->job));
		delete reading;
		reading = nullptr;
	}
	if (!on)
		return;
	std::string text;
	{
		std::lock_guard<std::mutex> lock(guard);
		if (used.empty())
			return; // nothing was played: the list stays as it is
		text = print(next(before, used, gone));
	}
	string_path file;
	FS.update_path(file, "$app_data_root$", list_name);
	if (IWriter* W = FS.w_open(file))
	{
		W->w(text.data(), u32(text.size()));
		FS.w_close(W);
	}
}
}
