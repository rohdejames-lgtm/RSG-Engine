// What one question to a script lane costs on the asking thread: lanes::ask + commit + flush with a lane
// file given on the command line (the add-on's visible.lua), accessors that answer from memory.
// Not the game: no cache misses of a real frame, no engine functions behind the accessors. Linux, gcc -O2.
#include "script_workers_lanes_core.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

static uint32_t mix(uint32_t a, uint32_t b)
{
	uint32_t h = a * 2654435761u ^ (b + 0x9e3779b9u) * 2246822519u;
	h ^= h >> 15;
	h *= 2654435761u;
	return h ^ (h >> 13);
}

static const script_lanes::call* now(lua_State* L) { return script_lanes::current_call(L); }
static int a_alive(lua_State* L) { lua_pushboolean(L, 1); return 1; }
static int a_see(lua_State* L) { lua_pushboolean(L, mix(now(L)->observer, now(L)->target) & 1); return 1; }
static int a_memory_time(lua_State* L) { lua_pushnumber(L, 100000 - mix(now(L)->target, 3) % 5000); return 1; }
static int a_threshold(lua_State* L) { lua_pushnumber(L, 35.0); return 1; }
static int a_luminocity(lua_State* L) { lua_pushnumber(L, (mix(now(L)->target, 9) % 100) / 100.0); return 1; }
static int a_torch(lua_State* L) { lua_pushboolean(L, mix(now(L)->observer, 5) & 1); return 1; }
static int a_time(lua_State* L) { lua_pushnumber(L, 100000); return 1; }
static void scope(int) {}
static void log_line(const char* text) { std::printf("%s\n", text); }

int main(int argc, char** argv)
{
	std::ifstream file(argv[1], std::ios::binary);
	std::stringstream text;
	text << file.rdbuf();
	const std::string source = text.str();
	static const luaL_Reg accessors[] = {
		{"alive", a_alive}, {"see", a_see}, {"memory_time", a_memory_time}, {"threshold", a_threshold},
		{"luminocity", a_luminocity}, {"torch", a_torch}, {"time", a_time}, {nullptr, nullptr}
	};
	script_lanes::lanes set;
	std::string error;
	if (!set.create(10, accessors, &scope, &log_line, 65536, error))
		return std::printf("%s\n", error.c_str()), 1;
	const int kind = set.load("visible.lua", source.data(), source.size(), error);
	if (kind < 0)
		return std::printf("%s\n", error.c_str()), 1;
	set.start_keeper();

	const uint32_t objects = 200;
	static const double frame_values[21] = {1, 0, 1, 0.1, 0.05, 0, 1.2, 1.1, 0.9, 1.3, 0.8, 1.4, 0.7, 0, 1, 0, 7, 5, 1.35, 2.35, 4};
	for (uint32_t slot = 0; slot <= 20; ++slot)
		set.set_frame(slot, true, frame_values[slot]);
	set.begin_sync();
	for (uint32_t id = 0; id <= objects; ++id)
	{
		set.set_fact(id, 0, true, id % 5 == 0 ? 2 : 1);
		set.set_fact(id, 1, true, id % 11 == 0);
		set.set_fact(id, 2, true, 0);
	}
	set.set_reg(2, 0, true, 0);
	set.set_kind_on(kind, true);

	const int argument_count = argc > 2 ? std::atoi(argv[2]) : 8;
	const auto pass = [&](int questions, int threads, uint64_t& hits) {
		// rows of 6 questions of one observer, as the engine asks; commits and flush on this thread
		const int rows = questions / 6;
		std::vector<script_lanes::answer> answers(size_t(rows) * 6);
		std::atomic<int> next(0);
		const auto work = [&]() {
			script_lanes::job row;
			for (;;)
			{
				const int r = next.fetch_add(1);
				if (r >= rows)
					return;
				row.writes.clear();
				const uint32_t observer = 1 + uint32_t(r) % objects;
				for (int i = 0; i < 6; ++i)
				{
					const uint32_t target = 1 + mix(uint32_t(r), uint32_t(i)) % objects;
					const double arguments[8] = {30, 0.1 + i * 0.01, 0.5, 0.5, i * 0.3, 40.0 + i, 12.0 + i, 1};
					set.ask(kind, observer, target, arguments, argument_count, nullptr, answers[size_t(r) * 6 + i], threads > 1 ? &row : nullptr);
					if (threads <= 1)
						hits += set.commit(answers[size_t(r) * 6 + i]);
				}
			}
		};
		const auto start = std::chrono::steady_clock::now();
		if (threads <= 1)
			work();
		else
		{
			std::vector<std::thread> pool;
			for (int t = 1; t < threads; ++t)
				pool.emplace_back(work);
			work();
			for (std::thread& t : pool)
				t.join();
			for (script_lanes::answer& a : answers)
				hits += set.commit(a);
		}
		set.flush([](const script_lanes::write&) {});
		return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
	};

	uint64_t hits = 0;
	pass(60000, 1, hits); // warm
	static const int counts[] = {1, 2, 4, 8};
	for (int threads : counts)
	{
		double best = 1e300;
		uint64_t answered = 0;
		const int questions = 1200; // a frame's worth
		for (int repeat = 0; repeat < 400; ++repeat)
		{
			hits = 0;
			const double ns = pass(questions, threads, hits);
			if (ns < best)
				best = ns;
			answered = hits;
		}
		std::printf("  %d thread%s: %d questions (%llu answered) in %.3f ms on the clock, %.0f ns a question (best of 400 frames)\n",
		            threads, threads > 1 ? "s" : " ", questions, (unsigned long long)answered, best / 1e6, best / questions);
	}
	std::printf("  lanes hold %d KB, keeper ran %llu times\n", set.memory_kb(), (unsigned long long)set.keeper_runs());
	set.close();
	return 0;
}
