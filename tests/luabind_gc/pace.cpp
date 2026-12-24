// The collector's timing in simulated frames: as the engine did it (lua_parallel_gc), lua_gc_pace 1 and 2.
// pace <live objects> <npcs> <frames> <drawing us> <quiet us>: scripts of a frame take about as long as the engine's,
// the picture takes <drawing us>; every eighth frame has four times the script work. The game thread hears for 1 ms
// a frame in the middle of the scripts, on several cores: there lua_gc_pace 2 lends the state to another thread.
// Twice in a run the "level changes": most of what lives is dropped and other things are made, without a full
// collection by the engine. The heap must follow that and stay where it was for the rest of the time.
#include "game.h"
#include "../../src/xrGame/lua_gc_pace.h"
#include "../../src/xrGame/lua_gc_beside.h"
#include <algorithm>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <time.h>

static double now_us()
{
	timespec t;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}
static double wall_us()
{
	timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

// A pool of one thread
struct pool
{
	std::mutex lock;
	std::condition_variable wake;
	std::vector<std::function<void()>> jobs;
	bool end = false;
	std::thread thread{[this]
	{
		std::unique_lock<std::mutex> hold(lock);
		while (!end || !jobs.empty())
		{
			if (jobs.empty())
			{
				wake.wait(hold);
				continue;
			}
			const std::function<void()> job = jobs.front();
			jobs.erase(jobs.begin());
			hold.unlock();
			job();
			hold.lock();
		}
	}};
	template <class Job>
	void run(const Job& job)
	{
		{
			std::lock_guard<std::mutex> hold(lock);
			jobs.push_back(job);
		}
		wake.notify_one();
	}
	~pool()
	{
		{
			std::lock_guard<std::mutex> hold(lock);
			end = true;
		}
		wake.notify_one();
		thread.join();
	}
};
static unsigned long long ticks() { return (unsigned long long)(now_us() * 1000); }

#define SCRIPTS_ONLY
#include "bench.cpp"

struct result { double frame, worst, p99, in_script, after, waited, beside; unsigned peak, first, last, end_kb; };

static result simulate(int live, int npcs, int frames, double drawing_us, int pace)
{
	lua_State* L = new_game();
	std::vector<planner*> planners = prepare(L, live, npcs);
	luaJIT_GCCount count{};
	luaJIT_gc_count(L, &count, &ticks);
	lua_gc_pacer pacer;
	const lua_gc_pacer::settings settings;
	lua_gc_beside beside;
	pool other;
	double beside_us = 0;
	const int level = frames / 3;
	std::vector<double> t(frames);
	result r{};
	double sum = 0;
	for (int f = 0; f < frames; ++f)
	{
		const double begin = now_us();
		// The other half of the time without the drawing being a limit: a quiet scene
		const double drawn = begin + (f / 1000 % 2 ? drawing_us * 3 : drawing_us);
		const auto drawing = [&] { return now_us() < drawn; };
		for (int k = f % 8 ? 1 : 4; k > 0; --k)
			sum += script_frame(L, planners, f * 4 + k);
		if (pace == 2)
		{
			// The wall's time: what this thread waits for the other counts, the millisecond of hearing does not
			const bool lent = pacer.wants_beside(L, settings);
			if (lent)
				beside.offer([&](const auto& job) { other.run(job); }, [&](const auto& stop)
				{
					const double at = now_us();
					pacer.beside(L, settings, stop);
					beside_us += now_us() - at;
				});
			std::this_thread::sleep_for(std::chrono::microseconds(1000));
			const double at = wall_us();
			if (lent)
				beside.end([] { return 0ull; });
			r.waited += wall_us() - at;
		}
		const double scripts = now_us();
		if (pace)
			pacer.frame(L, settings, &now_us, drawing, float(scripts - begin));
		else
		{
			int calls = 0;
			do
				if (++calls, lua_gc(L, LUA_GCSTEP, 75) == 1)
					break;
			while (drawing() && calls < 25);
		}
		const double end = now_us();
		t[f] = std::max(end, drawn) - begin;
		r.after += std::max(0.0, end - std::max(scripts, drawn));
		r.peak = std::max(r.peak, unsigned(lua_gc(L, LUA_GCCOUNT, 0)));
		// The most in use while each level lasts, without its first quarter
		const unsigned used = lua_gc(L, LUA_GCCOUNT, 0);
		if (f % level > level / 4)
			(f < level ? r.first : r.last) = std::max(f < level ? r.first : r.last, used);
		if (f % level == level - 1 && f + 1 < frames - 2)
			luabind::call_function<void>(L, "next_level", live);
	}
	r.waited /= frames;
	r.beside = beside_us / frames;
	r.end_kb = pacer.live_kb();
	luaJIT_gc_count(L, nullptr, nullptr);
	for (double x : t)
		r.frame += x / frames;
	std::sort(t.begin(), t.end());
	r.worst = t.back();
	r.p99 = t[size_t(frames * 0.99)];
	r.in_script = count.step_ticks[0] / 1000.0 / frames;
	r.after /= frames;
	printf("%-12s frame mean %6.0f 99%% %6.0f worst %6.0f us; collector in scripts %6.1f us/frame (longest step %5.0f), "
	       "after them, frame longer by %5.1f; on the other thread %.1f, waited for it %.1f; atomic %llu+%llu longest %5.0f; cycles %llu; peak %u KB, level 1 %u, later %u\n",
	       pace ? pace == 1 ? "pace 1" : "pace 2" : "as before", r.frame, r.p99, r.worst, r.in_script, count.step_max[0] / 1000.0, r.after, r.beside, r.waited,
	       count.atomics[0], count.atomics[1], std::max(count.atomic_max[0], count.atomic_max[1]) / 1000.0, count.cycles, r.peak, r.first, r.last);
	for (planner* p : planners)
		p->list.size();
	lua_close(L);
	if (sum == 0)
		exit(1);
	return r;
}

int main(int argc, char** argv)
{
	const int live = argc > 1 ? atoi(argv[1]) : 100000, npcs = argc > 2 ? atoi(argv[2]) : 52, frames = argc > 3 ? atoi(argv[3]) : 4000;
	const double drawing = argc > 4 ? atof(argv[4]) : 300;
	for (int i = 0; i < 1000; ++i)
		objects().push_back(new game_object(i));
#ifdef USERDATA_SLOT
	luabind::userdata_slot::enabled = getenv("OBJECT_CACHE") != nullptr;
#endif
	const result before = simulate(live, npcs, frames, drawing, 0);
	bool ok = true;
	for (int pace = 1; pace < 3; ++pace)
	{
		const result after = simulate(live, npcs, frames, drawing, pace);
		// The switch must keep its promises: hardly any work inside scripts, memory bounded and not growing
		const lua_gc_pacer::settings s;
		const unsigned alive = std::max(before.last, before.first);
		ok = ok && after.in_script < before.in_script * 0.2 + 1 && after.peak < alive * 2 + s.start_kb + s.limit_kb
			&& after.last < after.first + after.first / 4 + 4096;
	}
	puts(ok ? "pace: ok" : "pace: FAILED");
	return !ok;
}
