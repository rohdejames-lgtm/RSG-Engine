// The waiting loop of the frame limiter on the real clock: how long the frames are and how much of the wait is slept.
// No frame may go early. That is judged by the limiter's own time stamps: this test's reading of the clock comes late when the
// thread is taken off its core after the wait, and the next frame then only looks too short. The rest depends on what else
// this PC does and is printed; what must hold for it is checked in limiter_clock_test.cpp.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <time.h>
typedef unsigned DWORD;
#define PROF_EVENT(a, b)
#define PROF_CAT(x)
bool paused = false; struct { bool Paused() { return paused; } } Device; bool IsMainMenuActive() { return false; }
int ps_framelimiter = 0, ps_framelimiter_sleep = 0; float refresh_rate = 0; float GetMonitorRefresh() { return 1.f / 60; }
typedef std::chrono::high_resolution_clock watch;
watch::time_point tlastf = watch::now(), tcurrentf = watch::now(); std::chrono::duration<float> time_span;
void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::microseconds(ms * 1000 + 700)); } // Windows is up to 1 ms late
double cpu() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
void wait_part()
{
#include "limiter_part.h"
}
int main()
{
	struct { const char* name; int limit, sleep; bool pause; } runs[] = { { "limit 80", 80, 0, false }, { "limit 80, sleep", 80, 1, false }, { "pause", 0, 0, true } };
	for (auto& r : runs)
	{
		ps_framelimiter = r.limit; ps_framelimiter_sleep = r.sleep; paused = r.pause;
		const double want = r.limit ? 1000.0 / r.limit : 1000.0 / 60; double shortest = 1e9, longest = 0, spent = 0; wait_part(); auto last = watch::now(); const auto begin = last;
		for (int i = 0; i < 100; ++i)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(i % 7)); // the frame's work
			const auto before = tlastf; const double c = cpu(); wait_part(); spent += cpu() - c;
			const double own = std::chrono::duration<double, std::milli>(tlastf - before).count();
			if (own < want - 0.05) { std::printf("%s: a frame went after only %.3f ms\n", r.name, own); return 1; }
			const auto now = watch::now(); const double ms = std::chrono::duration<double, std::milli>(now - last).count(); last = now;
			if (ms < shortest) shortest = ms;
			if (ms > longest) longest = ms;
		}
		std::printf("%-16s wanted %.2f ms, mean %.2f, shortest %.2f, longest %.2f, processor time of the wait %.2f ms a frame\n", r.name, want,
			std::chrono::duration<double, std::milli>(last - begin).count() / 100, shortest, longest, spent / 100);
	}
}
