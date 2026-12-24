// The collector's timing in simulated frames: as the engine did it (lua_parallel_gc) and lua_gc_pace.
// pace <live objects> <npcs> <frames> <drawing us> <quiet us>: scripts of a frame take about as long as the engine's,
// the picture takes <drawing us>; every eighth frame has four times the script work.
#include "game.h"
#include "../../src/xrGame/lua_gc_pace.h"
#include <algorithm>
#include <time.h>

static double now_us()
{
	timespec t;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}
static unsigned long long ticks() { return (unsigned long long)(now_us() * 1000); }

#define SCRIPTS_ONLY
#include "bench.cpp"

struct result { double frame, worst, p99, in_script, after; unsigned peak, first_half; };

static result simulate(int live, int npcs, int frames, double drawing_us, bool pace)
{
	lua_State* L = new_game();
	std::vector<planner*> planners = prepare(L, live, npcs);
	luaJIT_GCCount count{};
	luaJIT_gc_count(L, &count, &ticks);
	lua_gc_pacer pacer;
	const lua_gc_pacer::settings settings;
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
		if (f == frames / 2)
			r.first_half = r.peak;
	}
	luaJIT_gc_count(L, nullptr, nullptr);
	for (double x : t)
		r.frame += x / frames;
	std::sort(t.begin(), t.end());
	r.worst = t.back();
	r.p99 = t[size_t(frames * 0.99)];
	r.in_script = count.step_ticks[0] / 1000.0 / frames;
	r.after /= frames;
	printf("%-12s frame mean %6.0f 99%% %6.0f worst %6.0f us; collector in scripts %6.1f us/frame (longest step %5.0f), "
	       "after them, frame longer by %5.1f; atomic %llu+%llu longest %5.0f; cycles %llu; peak %u KB, first half %u\n",
	       pace ? "lua_gc_pace" : "as before", r.frame, r.p99, r.worst, r.in_script, count.step_max[0] / 1000.0, r.after,
	       count.atomics[0], count.atomics[1], std::max(count.atomic_max[0], count.atomic_max[1]) / 1000.0, count.cycles, r.peak, r.first_half);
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
	const result before = simulate(live, npcs, frames, drawing, false), after = simulate(live, npcs, frames, drawing, true);
	// The switch must keep its promises: hardly any work inside scripts, memory bounded and not growing
	const lua_gc_pacer::settings s;
	const bool ok = after.in_script < before.in_script * 0.2 + 1 && after.peak < before.peak + s.start_kb + s.limit_kb
		&& after.peak < after.first_half + after.first_half / 10 + 4096;
	puts(ok ? "pace: ok" : "pace: FAILED");
	return !ok;
}
