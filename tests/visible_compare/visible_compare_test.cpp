// ai_visible_native 2 as visible_rules.cpp does it: the engine answers, the script answers, the two are compared.
// 1. One thread: between the two the brightness of the target may change, and the script may give a wrong number. The first has to be
//    recognised, the second has to be reported, also when both happen. A twin whose script is asked without any comparing
//    must get the same numbers: comparing changes nothing.
// 2. Two threads, as in the game: one draws and renews the brightness once a frame, the other asks.
#include <lua.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
#include "visible_rules_core.h"
#include "ai_compare_core.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)

static std::atomic<float> brightness[8]; // of the targets, written by drawing

struct test_world
{
	uint32_t now = 1000, observer = 1, target = 2; bool seen = false; double remembered = 0;
	uint32_t time() const { return now; }
	uint32_t observer_id() const { return observer; }
	uint32_t target_id() const { return target; }
	int observer_class() const { return 1; }
	int target_class() const { return 1; }
	bool observer_alive() const { return true; }
	bool target_alive() const { return true; }
	bool sees() const { return seen; }
	double memory_time() const { return remembered; }
	double threshold() const { return 100; }
	double target_luminocity() const { return brightness[target % 8].load(std::memory_order_relaxed); }
	bool observer_torch() const { return false; }
};

// The script: Stealth Overhaul's formula for one kind of observer, with the variables the engine shares with it
static const char script_text[] = R"(
local vision_memory, marked, actor_marked, pewpewmult, get_camo_k, jacketmult, is_r1 = {}, { [3] = true }, 0, 0, 0, 1.35, false
db = { storage = { [4] = { active_scheme = "guard" } } }
lie = 1
vmm = {}
function vmm.get_visible_value(id, who, now, time_quant, velocity_factor, velocity, distance, object_distance)
	local own = get_brightness(who)
	local luminocity = is_r1 and 1 or math.min(math.max(((own + own^0.5 + 0.3) / 2.35 * 4)^1.6, 0.01), 0.99) + 0.1
	local camo = get_camo_k > 0 and velocity == 0 and 1 or 1
	local memory, seen = 0, vision_memory[id] and vision_memory[id][who]
	if get_seen() and not seen then
		vision_memory[id] = { [who] = true }
	elseif not get_seen() and seen then
		memory = 0.35 * 7.5 * (1 / ((now - get_remembered()) * 0.001))^2 * 100
	end
	actor_marked = marked[id] and 50000 or 0
	memory = memory > 0.01 and memory or 0
	local scheme = db.storage[id] and db.storage[id].active_scheme == "guard" and 0.5 or 1
	local weight = math.max(1.2 * jacketmult * math.max(1.1 - 0.02 * object_distance, 0.01), 1)
	local light = 33 * luminocity * ((distance - object_distance / 1.35) / distance) + pewpewmult
	return (light * (1 + velocity_factor * velocity) * ((distance - object_distance / 1.15) / distance) * weight * (time_quant * 2) * camo * scheme
		+ memory) * lie + actor_marked
end
visible_spec = { script = vmm, name = "get_visible_value", replacement = vmm.get_visible_value, original = vmm.get_visible_value, db = db,
	frame = function() return 0, 1, 0.3, 0.1, 0, 0.35, 1, 1, 1, 1, 1.2, 1, 0, 0 end, class = function() return 1 end, divisor = 2.35, night_factor = 4 }
)";

static test_world* asked; // what the script's questions go to
static int l_brightness(lua_State* L) { asked->target = uint32_t(luaL_checknumber(L, 1)); lua_pushnumber(L, asked->target_luminocity()); return 1; }
static int l_seen(lua_State* L) { lua_pushboolean(L, asked->seen); return 1; }
static int l_remembered(lua_State* L) { lua_pushnumber(L, asked->remembered); return 1; }

struct side
{
	lua_State* L = luaL_newstate();
	visible_rules::rules rules;
	side()
	{
		luaL_openlibs(L);
		lua_register(L, "get_brightness", l_brightness); lua_register(L, "get_seen", l_seen); lua_register(L, "get_remembered", l_remembered);
		if (luaL_dostring(L, script_text)) { puts(lua_tostring(L, -1)); CHECK(false); }
		lua_settop(L, 0); lua_getglobal(L, "visible_spec");
		CHECK(rules.take(L, 1));
		lua_settop(L, 0);
	}
	~side() { rules.forget(); lua_close(L); }
	float script(test_world& w, const visible_rules::question& q) // funct returns a float
	{
		asked = &w;
		lua_getglobal(L, "vmm"); lua_getfield(L, -1, "get_visible_value");
		for (double v : {double(w.observer), double(w.target), double(w.now), q.time_quant, q.velocity_factor, q.velocity, q.distance, q.object_distance}) lua_pushnumber(L, v);
		if (lua_pcall(L, 8, 1, 0)) { puts(lua_tostring(L, -1)); CHECK(false); }
		const float v = float(lua_tonumber(L, -1));
		lua_settop(L, 0);
		return v;
	}
	void lie(double factor) { lua_pushnumber(L, factor); lua_setglobal(L, "lie"); }
};
static bool same(double a, double b) { return ai_compare::same(ai_compare::kind_visible, float(a), float(b)); }

template <class Random>
static visible_rules::question any_question(Random& random, test_world& w)
{
	const float object_distance = 1 + random() % 6000 / 100.f;
	w.observer = 1 + random() % 5; w.target = 10 + random() % 8;
	w.seen = random() % 3 == 0; w.remembered = double(w.now) - 100 - random() % 5000;
	return {0.1f, 1.f, 0.5f, random() % 4 ? random() % 500 / 100.f : 0.f, object_distance + 1 + random() % 9000 / 100.f, object_distance};
}

static void one_thread()
{
	std::mt19937 random(5);
	side compared, twin;
	test_world w;
	int moved = 0, lies = 0, both = 0, old_different = 0;
	for (auto& b : brightness) b = random() % 1000 / 2000.f;
	for (int i = 0; i < 200000; ++i)
	{
		if (random() % 50 == 0) { w.now += 16; for (auto& b : brightness) if (random() % 3 == 0) b = random() % 1000 / 2000.f; }
		const visible_rules::question q = any_question(random, w);
		double first = 0, again = 0;
		CHECK(compared.rules.answer(compared.L, w, q, false, first) == visible_rules::answered);
		const double light = compared.rules.brightness();
		const bool move = random() % 10 == 0, lie = random() % 20 == 0;
		if (move) brightness[w.target % 8] = brightness[w.target % 8] * (random() % 2 ? 1.02f : 0.97f) + 0.001f;
		compared.lie(lie ? 1.03 : 1); twin.lie(lie ? 1.03 : 1);
		const float script = compared.script(w, q);
		CHECK(script == twin.script(w, q));
		const visible_rules::verdict v = compared.rules.compare(compared.L, w, q, float(first), light, script, same, again);
		old_different += !same(script, first);
		if (same(script, first)) { CHECK(v == visible_rules::same_number); continue; } // brightness beyond the limits, a marked observer
		if (lie)
		{
			double honest = 0;
			CHECK(compared.rules.answer(compared.L, w, q, false, honest) == visible_rules::answered);
			if (same(script, honest)) continue;
			CHECK(v == visible_rules::different_number);
			++lies; both += move;
			continue;
		}
		CHECK(move && v == visible_rules::light_changed && same(script, again));
		++moved;
	}
	CHECK(moved > 1000 && lies > 1000 && both > 100 && old_different >= moved + lies);
	printf("visible compare: 200000 questions, %d differ, of these %d by the brightness alone, %d wrong numbers all reported (%d with another brightness, too)\n",
		old_different, moved, lies, both);
}

static void two_threads()
{
	side s;
	test_world w;
	std::mt19937 random(9);
	std::atomic<unsigned> frame{0}, drawn{0};
	std::atomic<bool> stop{false};
	std::thread drawing([&]
	{
		std::mt19937 r(3);
		for (unsigned done = 0; !stop; )
		{
			if (frame == done) { std::this_thread::yield(); continue; }
			const auto start = std::chrono::steady_clock::now();
			for (auto& b : brightness) // each once a frame, some time in it
			{
				const auto until = start + std::chrono::microseconds((&b - brightness) * 60 + r() % 60);
				while (std::chrono::steady_clock::now() < until) {}
				b.store(0.05f + r() % 1000 / 5000.f, std::memory_order_relaxed);
			}
			drawn = ++done;
		}
	});
	unsigned questions = 0, old_different = 0, light_changed = 0;
	const auto start = std::chrono::steady_clock::now();
	while (light_changed < 50 && std::chrono::steady_clock::now() - start < std::chrono::seconds(10))
	{
		w.now += 16;
		++frame;
		while (drawn != frame) // the game thread's part of the frame
		{
			const visible_rules::question q = any_question(random, w);
			double first = 0, again = 0;
			CHECK(s.rules.answer(s.L, w, q, false, first) == visible_rules::answered);
			const double light = s.rules.brightness();
			const float script = s.script(w, q);
			const visible_rules::verdict v = s.rules.compare(s.L, w, q, float(first), light, script, same, again);
			++questions; old_different += !same(script, first); light_changed += v == visible_rules::light_changed;
			CHECK(v != visible_rules::different_number);
		}
	}
	stop = true; drawing.join();
	CHECK(light_changed >= 50 && light_changed == old_different);
	printf("visible compare, drawing at the same time: %u questions in %u frames, %u differ, all of them by the brightness\n", questions, unsigned(frame), old_different);
}

int main() { one_thread(); two_threads(); }
