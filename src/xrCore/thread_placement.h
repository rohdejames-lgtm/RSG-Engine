#pragma once
// Preferred cores for single threads (mt_ccd), see thread_plan.h
namespace CPU
{
	struct ThreadPair
	{
		u64 main; // processor masks, 0 = no preference
		u64 game;
		unsigned domains;
		bool separate;
	};
	XRCORE_API ThreadPair PlanThreads(int mode); // 0 none, 1 different L3 caches, 2 the same
	// The calling thread. CPU sets, which are a wish; an affinity mask, which is an order, where they do not
	// work (Wine). 0 takes the preference back
	XRCORE_API void PlaceThread(u64 mask, const char* who);
	// Threads a parallel phase may use, the caller among them: the processors of the process, -max-threads, "most"
	XRCORE_API unsigned ParallelThreads(unsigned most);
	XRCORE_API int CurrentCache(); // L3 cache the calling thread is on now, -1 = unknown
}
