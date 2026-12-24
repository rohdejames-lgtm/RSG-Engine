// Time of script calls and of the collector, for a comparison of two states of the tree (bench.sh).
// bench <live objects> <npcs> <frames>
#include "game.h"
#include <algorithm>
#include <time.h>

static const char scripts[] = R"lua(
-- What the game keeps: class instances with fields, tables, strings
live = {}
class "action" (property_evaluator)
function action:__init(name) super() self.name = name self.state = {} end
function action:evaluate() local o = self.object if not o then return false end local p = o:position() return p.x > 1 and o:section() ~= "" end
function fill(n)
	local all = live
	for i = 1, n do
		local k = i % 20
		if i % 500 == 1 then live = {} all[#all + 1] = live end
		if k == 0 then local e = action("a" .. i) e:setup(object_by_id(i % 100)) live[i % 500] = e
		elseif k < 4 then live[i % 500] = object_by_id(i % 100)
		elseif k < 7 then live[i % 500] = vector():set(i, 0, 0)
		elseif k < 14 then live[i % 500] = {i, name = "n" .. i, x = 1}
		else live[i % 500] = "string " .. i end
	end
	live = all
	collectgarbage() collectgarbage()
end
function next_level(n)
	local all = {}
	live = all
	for i = 1, n / 6 do all[i] = {i, name = "m" .. i, at = vector():set(i, 0, 0)} end
end
planners = {}
function add_npc(i) local p = planner() for k = 1, 30 do local e = action("p" .. k) e:setup(object_by_id(i)) p:add_evaluator(k, e) end planners[i] = p end
function get_planner(i) return planners[i] end
function is_enemy(a, b) local p, q = a:position(), b:position() return a:id() ~= b:id() and p:distance_to(q) < 1000 and a:section() ~= nil end
function visible(a, b, v1, v2, v3) local at = b:position() return v1 * v2 + v3 + at.x end
function hear(a, who, at) local d = vector():set(at):add(a:position()) return d.x end
)lua";

// Fills the state and returns the planners of the NPCs. Objects must exist
static std::vector<planner*> prepare(lua_State* L, int live, int npcs)
{
	run(L, scripts);
	luabind::call_function<void>(L, "fill", live);
	std::vector<planner*> planners;
	for (int i = 0; i < npcs; ++i)
	{
		luabind::call_function<void>(L, "add_npc", i);
		planners.push_back(luabind::call_function<planner*>(L, "get_planner", i));
	}
	lua_gc(L, LUA_GCCOLLECT, 0);
	return planners;
}

// A quarter of the NPCs thinks in a frame
static double script_frame(lua_State* L, const std::vector<planner*>& planners, int f)
{
	const int npcs = int(planners.size());
	double sum = 0;
	for (int i = f & 3; i < npcs; i += 4)
	{
		game_object* a = objects()[i];
		for (int k = 0; k < 10; ++k)
		{
			game_object* b = objects()[(i + k * 7) % npcs];
			sum += luabind::call_function<bool>(L, "is_enemy", a, b);
			sum += luabind::call_function<float>(L, "visible", a, b, 1.f, 2.f, 3.f);
		}
		sum += luabind::call_function<float>(L, "hear", a, objects()[f % npcs], a->pos);
		for (evaluator* e : planners[i]->list)
			sum += e->evaluate();
	}
	return sum;
}

#ifndef SCRIPTS_ONLY // pace.cpp
static double now_us()
{
	// Processor time of this thread: other programs on the PC do not count
	timespec t;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

int main(int argc, char** argv)
{
	const int live = argc > 1 ? atoi(argv[1]) : 100000, npcs = argc > 2 ? atoi(argv[2]) : 52, frames = argc > 3 ? atoi(argv[3]) : 2000;
	for (int i = 0; i < 1000; ++i)
		objects().push_back(new game_object(i));
#ifdef USERDATA_SLOT
	luabind::userdata_slot::enabled = getenv("OBJECT_CACHE") != nullptr;
#endif
	lua_State* L = new_game();
	std::vector<planner*> planners = prepare(L, live, npcs);

	double sum = 0;
	struct { double mean, worst, p99; } r[2];
	size_t peak = 0;
	const int start_kb = lua_gc(L, LUA_GCCOUNT, 0);
	long long made_kb = 0;
	for (int gc = 0; gc < 2; ++gc)
	{
		lua_gc(L, gc ? LUA_GCRESTART : LUA_GCSTOP, 0);
		const int n = gc ? frames : std::min(frames, 200);
		std::vector<double> t(n);
		for (int f = 0; f < n; ++f)
		{
			const double at = now_us();
			sum += script_frame(L, planners, f);
			t[f] = now_us() - at;
			peak = std::max(peak, size_t(lua_gc(L, LUA_GCCOUNT, 0)));
		}
		if (!gc)
		{
			made_kb = lua_gc(L, LUA_GCCOUNT, 0) - start_kb;
			lua_gc(L, LUA_GCCOLLECT, 0);
			lua_gc(L, LUA_GCCOLLECT, 0);
			peak = 0;
			made_kb = made_kb * 1000 / n;
		}
		double all = 0;
		for (double x : t)
			all += x;
		std::sort(t.begin(), t.end());
		r[gc] = {all / n, t.back(), t[size_t(n * 0.99)]};
	}
	printf("live %d npcs %d: script %.0f us/frame, collector %.0f us/frame, longest frame %.0f, 99%% %.0f, new %.1f KB/frame, start %d peak %zu KB\n",
	       live, npcs, r[0].mean, r[1].mean - r[0].mean, r[1].worst, r[1].p99, made_kb / 1000.0, start_kb, peak);
	return sum == 0;
}
#endif
