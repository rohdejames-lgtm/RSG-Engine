// First activations of falling bodies on other threads while one thread steps physics in both ways: the normal frame step,
// and a single step from outside of it (crouching, leaving a car). The guard is cut out of PHWorld.cpp. The list stands for
// the geoms of the space that all shells share: a plain list, so a step and an activation at once is a data race.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <mutex>
#include <thread>
#include <vector>
typedef unsigned u32;
static u32 GetCurrentThreadId() { static std::atomic<u32> n{0}; thread_local u32 id = ++n; return id; }
struct xrCriticalSection : std::mutex {};
struct xrCriticalSectionGuard : std::lock_guard<std::mutex> { explicit xrCriticalSectionGuard(xrCriticalSection& m) : std::lock_guard<std::mutex>(m) {} };
struct CPHWorld
{
	xrCriticalSection m_activating_lock; u32 m_step_thread = 0; std::list<int> geoms; long sum = 0;
	xrCriticalSection& ActivatingLock() { return m_activating_lock; }
	bool StepsOnOtherThread() const;
	struct CStepsGuard { CPHWorld& m_world; u32 m_before; explicit CStepsGuard(CPHWorld& world); ~CStepsGuard(); };
	void Step()
	{
#ifndef OLD
		CStepsGuard steps(*this);
#endif
		for (int g : geoms) sum += g;
	}
	void FrameStep() { CStepsGuard steps(*this); for (int i = 0; i < 2; ++i) Step(); if (!m_step_thread) { puts("the inner guard ended the outer one"); exit(1); } }
};
#include "guard.inc"
int main(int, char** v)
{
	CPHWorld w; for (int i = 0; i < 64; ++i) w.geoms.push_back(1);
	std::atomic<bool> end{false}; std::atomic<long> done{0}, put_off{0}; std::vector<std::thread> t;
	for (int k = 0; k < 4; ++k) t.emplace_back([&] { while (!end) {
		{ xrCriticalSectionGuard g(w.ActivatingLock()); if (w.StepsOnOtherThread()) ++put_off; else { w.geoms.splice(w.geoms.end(), w.geoms, w.geoms.begin()); ++done; } }
		std::this_thread::yield(); } });
	const int n = atoi(v[1]);
	for (int i = 0; i < n; ++i) { if (i & 1) w.Step(); else w.FrameStep(); if (i % 16 == 0) std::this_thread::yield(); }
	end = true; for (auto& x : t) x.join();
	const long want = 64l * (n / 2 * 3);
	printf("%d steps, %ld activations, %ld put off, sum %ld (wanted %ld), step thread %u at the end\n", n, done.load(), put_off.load(), w.sum, want, w.m_step_thread);
	return !(w.sum == want && !w.m_step_thread && w.geoms.size() == 64 && done.load() > 0);
}
