// first_callbacks against the plain map, find_remembered against std::find, and the age rule of g_heard_enemy_answer_ms.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <thread>
#include <vector>
#include "first_callbacks.h"
#include "heard_answer.h"
#include "find_remembered.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)

enum type { eFirst = 0, eSound = 17, eLast = 50, eDummy = uint32_t(-1) };
struct value { int set = 0; };

static void sequences()
{
	std::mt19937 random(5);
	for (int object = 0; object < 300; ++object)
	{
		std::map<type, value> old_way, map;
		first_callbacks<value, size_t(eSound) + 1> first;
		for (int step = 0; step < 500; ++step)
		{
			const type key = random() % 40 ? type(random() % (eLast + 1)) : eDummy;
			switch (random() % 8)
			{
			case 0: { const int v = int(random()); old_way[key].set = v; first.get(map, key).set = v; break; }
			case 1: if (random() % 20 == 0) { for (auto& it : old_way) it.second.set = 0; for (auto& it : map) it.second.set = 0; } break;
			default: CHECK(old_way[key].set == first.get(map, key).set); CHECK(&map[key] == &first.get(map, key));
			}
		}
		CHECK(old_way.size() == map.size());
	}
}

static void threads()
{
	for (int round = 0; round < 200; ++round)
	{
		std::map<type, value> map;
		for (int i = 0; i <= int(eLast); ++i) map[type(i)].set = i * 3;
		first_callbacks<value, size_t(eSound) + 1> first;
		std::vector<std::thread> all;
		for (int t = 0; t < 3; ++t)
			all.emplace_back([&, t] { for (int i = 0; i < 200; ++i) { const int k = (i * 7 + t) % (eLast + 1); CHECK(first.get(map, type(k)).set == k * 3); } });
		for (auto& t : all) t.join();
	}
}

static void answers()
{
	std::mt19937 random(11);
	for (int i = 0; i < 2000000; ++i)
	{
		const uint32_t asked = uint32_t(random()) >> (random() % 3), age = random() % 4000;
		const uint32_t now = asked + age;
		const int limit = int(random() % 3001);
		const bool usable = heard_answer_usable(now, asked, limit, uint16_t(random()), uint16_t(random()));
		if (age >= uint32_t(limit)) CHECK(!usable);
		if (limit > 0 && age < uint32_t(limit) - uint32_t(limit) / 4) CHECK(usable);
		CHECK(!heard_answer_usable(now, asked, 0, 1, 2));
		if (asked > 5000) CHECK(!heard_answer_usable(asked - 1 - random() % 4000, asked, limit, 1, 2)); // the clock went back
	}
}

struct thing { uint16_t id; };
struct remembered
{
	const thing* m_object;
	uint32_t time;
	bool operator==(uint16_t id) const { return (m_object ? m_object->id : uint16_t(0xffff)) == id; }
};

// As the memories do it: found by id or added, the oldest of 32 thrown out, removed with the object
static void memories()
{
	std::mt19937 random(8);
	std::vector<thing> things(80);
	for (size_t i = 0; i < things.size(); ++i) things[i].id = uint16_t(i * 5);
	std::vector<remembered> memory;
	size_t known = 0;
	for (uint32_t step = 0; step < 500000; ++step)
	{
		thing* object = random() % 30 ? &things[random() % 1000 < 900 ? random() % 30 : random() % things.size()] : nullptr;
		const uint16_t id = object ? object->id : uint16_t(0xffff);
		const auto found = find_remembered(memory.begin(), memory.end(), object, id);
		CHECK(found == std::find(memory.begin(), memory.end(), id));
		if (object && random() % 50 == 0)
		{
			// gone, and its id goes to a new object at another place
			if (found != memory.end()) memory.erase(found);
			std::swap(object->id, things[random() % 80].id);
			memory.clear();
			continue;
		}
		if (found != memory.end()) { found->time = step; ++known; }
		else if (memory.size() < 32) memory.push_back({object, step});
		else *std::min_element(memory.begin(), memory.end(), [](const remembered& a, const remembered& b) { return a.time < b.time; }) = {object, step};
	}
	CHECK(known > 100000);
}

int main(int argc, char**)
{
	if (argc == 1) { sequences(); answers(); memories(); }
	threads();
	printf("callbacks: ok\n");
}
