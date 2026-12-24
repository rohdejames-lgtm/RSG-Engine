#pragma once

// Sampling profiler: which code uses the time of the main thread, the game thread and, if wanted, all others.
// A thread suspends the sampled thread, copies its registers and stack, resumes it and only then walks the copy.
// See prof_sampler.cpp for the rules and tools/prof/prof_report.py for the tables.

namespace prof_sampler
{
	extern int rate; // prof_sample: samples per second and thread, 0 = off, no thread
	extern int all_threads; // prof_sample_all: also the other threads, four of them per tick
	extern bool dump_wanted; // prof_sample_dump
	extern bool busy; // the thread exists, or samples wait for a dump
	extern volatile unsigned long game_thread; // who runs XRay::Engine::GameThread now, 0 = nobody

	// What the script engine adds, set by xrGame. All but tick are called on the main thread between frames
	struct lua_hooks
	{
		const void* vm; // first byte of LuaJIT's assembler part
		void (*frame)(bool on); // keeps the script samples going (the Lua state can be replaced), or ends them
		void (*tick)(); // sampler thread, nobody is suspended: the last sample was inside Lua
		void (*reset)();
		void (*write)(FILE* f);
	};
	extern lua_hooks lua;

	void frame_begin();
	// Before the process ends: a sampler that is killed at the wrong moment leaves the main thread suspended
	void shutdown();

	// Start of every frame on the main thread. The only place that starts, stops and writes
	inline void frame()
	{
		if (rate || busy)
			frame_begin();
	}

	struct game_scope
	{
		game_scope()
		{
			if (rate)
				game_thread = GetCurrentThreadId();
		}
		~game_scope()
		{
			if (game_thread)
				game_thread = 0;
		}
	};
}
