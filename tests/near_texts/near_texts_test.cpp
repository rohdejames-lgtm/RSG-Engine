#include "stand_in.h"
#include <algorithm>
#include <chrono>
#include <random>
#include <thread>
#include "near_texts.h"
#include "pointer_search.h"
#include "string_h.inc"
#include "string_cpp.inc"

static std::atomic<int> bad{0};
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s, line %d\n", #x, __LINE__); ++bad; } } while (0)

// Names that move: the same buffers hold other texts all the time, as memory of the script engine does after a clean-up
static void container(unsigned seed)
{
	std::mt19937 random(seed);
	static thread_local char buffers[64][40];
	for (auto& b : buffers) b[0] = 0;
	for (int i = 0; i < 1000000; ++i)
	{
		char* const text = buffers[random() % 64];
		if (random() % 4 == 0)
			std::sprintf(text, random() % 2 ? "name_%u" : "name_%u_longer_than_before", unsigned(random() % 3000));
		const str_value* const found = g_pStringContainer->find(text);
		CHECK(!found || !std::strcmp(found->value, text));
		if (random() % 2)
		{
			const str_value* const item = g_pStringContainer->dock(text);
			CHECK(item && !std::strcmp(item->value, text) && item->length == std::strlen(text));
			CHECK(!found || found == item); // one text, one pointer
			CHECK(g_pStringContainer->find(text) == item);
		}
	}
}

static void never_there()
{
	CHECK(!g_pStringContainer->find("nobody has this"));
	CHECK(!g_pStringContainer->find("nobody has this"));
	CHECK(!g_pStringContainer->find(nullptr) && !g_pStringContainer->dock(nullptr));
	const str_value* const item = g_pStringContainer->dock("nobody has this");
	CHECK(item && g_pStringContainer->find("nobody has this") == item);
}

static void pointers()
{
	std::mt19937 random(7);
	for (int i = 0; i < 300000; ++i)
	{
		// Few different ones, among them such that differ in only one half
		std::vector<const void*> row(random() % 60);
		const auto any = [&] { return (const void*)(((unsigned long long)(random() % 5) << 32) | (random() % 12)); };
		for (auto& p : row) p = any();
		const void* const what = any();
		CHECK(pointer_search(row.data(), row.size(), what) == size_t(std::find(row.begin(), row.end(), what) - row.begin()));
	}
}

template <typename F> static double ns(int rounds, F f)
{
	const auto start = std::chrono::steady_clock::now();
	for (int i = 0; i < rounds; ++i) f(i);
	return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / rounds;
}

static void times()
{
	std::vector<std::string> names;
	for (int i = 0; i < 200000; ++i) names.push_back("some_section_name_" + std::to_string(i));
	for (auto& n : names) g_pStringContainer->dock(n.c_str());
	size_t sum = 0;
	for (int used : { 20, 100, 1000 })
		for (psSharedStrNear = 0; psSharedStrNear < 2; ++psSharedStrNear)
			std::printf("shared string, %4d names in turn, shared_str_near %d: %.1f ns\n", used, psSharedStrNear,
				ns(5000000, [&](int i) { sum += size_t(g_pStringContainer->dock(names[size_t(i % used) * 199].c_str())); }));
	for (size_t count : { 100, 2000 })
	{
		std::vector<const void*> row;
		for (size_t i = 0; i < count; ++i) row.push_back(g_pStringContainer->dock(names[i].c_str()));
		const void* volatile what = nullptr;
		std::printf("info not known, %zu known: one after the other %.0f ns", count,
			ns(200000, [&](int) { const void* const w = what; sum += std::find_if(row.begin(), row.end(), [&](const void* p) { return p == w; }) - row.begin(); }));
		std::printf(", sixteen at a time %.0f ns\n", ns(200000, [&](int) { sum += pointer_search(row.data(), row.size(), what); }));
	}
	std::printf("(%zu)\n", sum & 1);
}

int main(int argc, char** argv)
{
	g_pStringContainer = str_container::create();
	if (argc > 1) { times(); return 0; }
	never_there();
	pointers();
	for (psSharedStrNear = 0; psSharedStrNear < 2; ++psSharedStrNear)
	{
		std::vector<std::thread> all;
		for (unsigned t = 0; t < 6; ++t) all.emplace_back(container, t + 1);
		for (auto& t : all) t.join();
	}
	std::printf(bad ? "near_texts: %d wrong\n" : "near_texts: all the same\n", int(bad));
	return bad != 0;
}
