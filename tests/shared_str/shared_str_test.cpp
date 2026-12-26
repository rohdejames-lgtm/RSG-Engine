// The engine's shared_str and str_container on several threads. OLD: the code before, with its two counters
#include "stand_in.h"
#ifdef OLD
#include "intrusive_ptr.h"
#endif
#include <chrono>
#include <map>
#include <random>
#include <thread>
#ifndef OLD
#include "near_texts.h"
#endif
#include "string_h.inc"
#include "string_cpp.inc"

static int bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s, line %d\n", #x, __LINE__); ++bad; } } while (0)

template <typename F> static void on_threads(int count, F f)
{
	std::atomic<int> ready{0};
	std::vector<std::thread> all;
	for (int t = 0; t < count; ++t)
		all.emplace_back([&, t] { ++ready; while (ready < count) {} f(t); });
	for (auto& t : all) t.join();
}
static std::vector<shared_str> texts(int count)
{
	std::vector<shared_str> all;
	for (int i = 0; i < count; ++i) { char b[32]; std::sprintf(b, "text_%d", i); all.push_back(shared_str(b)); }
	return all;
}
static void copies(const std::vector<shared_str>& all, int first, int rounds)
{
	for (int i = 0; i < rounds; ++i)
	{
		shared_str copy = all[(first + i) % all.size()]; // as cName() and cNameSect() return them
		asm volatile("" : : "r"(&copy) : "memory");
	}
}
static double ns_per_copy(const std::vector<shared_str>& all, int threads, int rounds)
{
	const auto start = std::chrono::steady_clock::now();
	on_threads(threads, [&](int t) { copies(all, t * 17, rounds); });
	return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / rounds;
}

int main(int argc, char** argv)
{
	g_pStringContainer = str_container::create();
	const std::string what = argc > 1 ? argv[1] : "";
	const std::vector<shared_str> all = texts(200);
	if (what == "time")
	{
		std::printf("%zu bytes each; one copy, made and destroyed: %.1f ns on one thread", sizeof(shared_str), ns_per_copy(all, 1, 20000000));
		for (int t : { 2, 4, 8 }) std::printf(", %.1f on each of %d", ns_per_copy(all, t, 3000000), t);
		std::printf("\n");
		return 0;
	}
#ifdef OLD
	for (int threads : { 1, 2, 8 })
		for (int again = 0; again < 3; ++again)
		{
			const long long start = g_pStringContainer->intrusive_ref_count();
			const int rounds = 1000000;
			on_threads(threads, [&](int t) { copies(all, t * 17, rounds); });
			const long long now = int(g_pStringContainer->intrusive_ref_count() - u32(start));
			std::printf("%d threads, %d copies each made and destroyed: the counter is off by %lld\n", threads, rounds, now);
		}
	// only 200 strings are in use here, in the game millions: when does the counter come to 0?
	int rounds = 0;
	for (container_freed = 0; !container_freed && rounds < 400; ++rounds)
		on_threads(4, [&](int t) { copies(all, t * 17, 100000); });
	if (container_freed) std::printf("4 threads: after %.1f million copies the container was freed with 200 strings in use\n", rounds * 0.4);
	else std::printf("4 threads: %.0f million copies, the container was not freed\n", rounds * 0.4);
	return 0;
#else
	CHECK(sizeof(shared_str) == sizeof(void*));
	// the same answers as plain texts, null included
	std::mt19937 random(5);
	std::vector<shared_str> mine(50);
	std::vector<std::string> model(50); std::vector<bool> null(50, true);
	for (int i = 0; i < 200000; ++i)
	{
		const int a = random() % 50, b = random() % 50;
		char text[32]; std::sprintf(text, random() % 4 ? "%u" : "", unsigned(random() % 90));
		switch (random() % 6)
		{
		case 0: mine[a] = text; model[a] = text; null[a] = false; break;
		case 1: mine[a] = mine[b]; model[a] = model[b]; null[a] = null[b]; break;
		case 2: mine[a].swap(mine[b]); if (a != b) { std::swap(model[a], model[b]); const bool n = null[a]; null[a] = null[b]; null[b] = n; } break;
		case 3: mine[a] = static_cast<const char*>(nullptr); model[a].clear(); null[a] = true; break;
		case 4: mine[a].printf("n%d", b); model[a] = "n" + std::to_string(b); null[a] = false; break;
		case 5: mine[a] = *mine[a]; break; // its own text
		}
		CHECK((*mine[a] == nullptr) == null[a] && mine[a].size() == model[a].size() && !mine[a] == null[a]);
		CHECK(null[a] || model[a] == *mine[a]);
		CHECK(mine[a].equal(mine[b]) == (null[a] == null[b] && model[a] == model[b]));
	}
	// eight threads make the same new texts and copy old ones: one place per text, no text lost
	std::vector<std::vector<shared_str>> made(8);
	on_threads(8, [&](int t) { copies(all, t, 100000); for (int i = 0; i < 3000; ++i) made[t].push_back(shared_str(("new_" + std::to_string((i * 7 + t) % 3000)).c_str())); });
	std::map<std::string, const str_value*> places;
	for (auto& of_one : made) for (auto& s : of_one) { auto known = places.emplace(*s, s._get()); CHECK(known.first->second == s._get()); }
	CHECK(places.size() == 3000);
	// the end of the process: no new strings, the old ones stay readable
	g_pStringContainer = nullptr;
	const shared_str late("late"), copy = all[3];
	CHECK(!late && std::string(*copy) == "text_3" && !container_freed);
	std::printf(bad ? "shared_str: FAILED\n" : "shared_str: passed\n");
	return bad != 0;
#endif
}
