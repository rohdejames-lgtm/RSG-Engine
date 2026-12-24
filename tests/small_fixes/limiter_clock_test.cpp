// The same waiting loop on a clock that only the test moves on, so the limits do not depend on what else this PC does:
// no frame shorter or longer than it should be, also when Windows wakes the thread as late as it can, and what is slept.
#include <chrono>
#include <cstdio>
#include <initializer_list>
typedef unsigned DWORD;
#define PROF_EVENT(a, b)
#define PROF_CAT(x)
bool paused = false; struct { bool Paused() { return paused; } } Device; bool IsMainMenuActive() { return false; }
int ps_framelimiter = 0, ps_framelimiter_sleep = 0; float refresh_rate = 0; float GetMonitorRefresh() { return 1.f / 60; }
static long long time_us = 1000000, asked_us = 0; static int late_us = 0; static const int look_us = 5;
struct test_clock
{
	typedef std::chrono::microseconds duration; typedef duration::rep rep; typedef duration::period period; typedef std::chrono::time_point<test_clock> time_point;
	static const bool is_steady = true;
	static time_point now() { time_us += look_us; return time_point(duration(time_us)); }
};
test_clock::time_point tlastf = test_clock::now(), tcurrentf = test_clock::now(); std::chrono::duration<float> time_span;
void Sleep(DWORD ms) { asked_us += ms * 1000ll; time_us += ms * 1000ll + late_us; }
void wait_part()
{
#include "limiter_clock_part.h"
}
int main()
{
	struct { const char* name; int limit, sleep; bool pause; } runs[] = { { "limit 80", 80, 0, false }, { "limit 80, sleep", 80, 1, false }, { "limit 144, sleep", 144, 1, false }, { "limit 30, sleep", 30, 1, false }, { "pause", 0, 0, true } };
	int bad = 0;
	for (auto& r : runs)
		for (int late : { 0, 700, 1000 }) // Windows is up to 1 ms late
		{
			ps_framelimiter = r.limit; ps_framelimiter_sleep = r.sleep; paused = r.pause; late_us = late;
			const long long want = 1000000 / (r.limit ? r.limit : 60); const bool sleeps = r.sleep || r.pause;
			long long shortest = 1 << 30, longest = 0, spun = 0; wait_part(); long long last = time_us;
			for (int i = 0; i < 400; ++i)
			{
				const long long work = i * 37 % (want + 2000); time_us += work; asked_us = 0; // some frames take longer than they may
				const long long begin = time_us; wait_part();
				const long long spin = time_us - begin - asked_us - (asked_us ? late : 0); if (spin > spun) spun = spin;
				const long long frame = time_us - last - (work > want ? work - want : 0); last = time_us;
				if (frame < shortest) shortest = frame;
				if (frame > longest) longest = frame;
			}
			const bool right = shortest >= want - 2 && longest <= want + 6 * look_us && (sleeps ? spun <= 3000 + 6 * look_us : spun > want - 3 * look_us);
			bad += !right;
			std::printf("%-16s woken %.1f ms late: frames of %.3f to %.3f ms, spinning at most %.2f ms%s\n", r.name, late / 1000., shortest / 1000., longest / 1000., spun / 1000., right ? "" : " <- wrong");
		}
	return bad != 0;
}
