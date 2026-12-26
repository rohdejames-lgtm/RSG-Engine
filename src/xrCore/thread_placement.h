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
	// The cores Windows ranks best (their scheduling class). mode 1: main and game thread get one each, others = the rest.
	// -1: 2 where that is known to help, else nothing.
	// 2: others = all but the best "free" ones, for every thread. 3: others = the L3 cache of the best core, for every thread. false: no ranking, or too few cores to choose
	XRCORE_API bool PlanBestCores(int mode, int free, ThreadPair& pair, u64& others);
	XRCORE_API void PlaceOthers(u64 mask); // every thread of the game that was not placed itself; 0: anywhere
	XRCORE_API ThreadPair PlanThreads(int mode); // 0 none, 1 different L3 caches, 2 the same
	// The calling thread. CPU sets, which are a wish; an affinity mask, which is an order, where they do not
	// work (Wine). 0 takes the preference back
	XRCORE_API void PlaceThread(u64 mask, const char* who);
	// Threads a parallel phase may use, the caller among them: the processors of the process, -max-threads, "most"
	XRCORE_API unsigned ParallelThreads(unsigned most);
	XRCORE_API int CurrentCache(); // L3 cache the calling thread is on now, -1 = unknown
}
