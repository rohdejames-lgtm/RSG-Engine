// Checks src/xrGame/net_update_split.h: with 1 to 24 threads every object is handed over exactly
// once and the server side ends up as after the old serial loop.
#include "net_update_split.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

struct object { uint32_t health; const object* owner; bool relevant; };
struct entity { uint32_t health = 0, owner_health = 0; int reads = 0; bool script = false; };

static bool update(const std::vector<object>& objects, std::vector<entity>& entities, uint32_t i, std::vector<uint32_t>* order, bool on_worker)
{
	const object& o = objects[i];
	if (!o.relevant)
		return true;
	entity& e = entities[i];
	if (on_worker && e.script)
		return false;
	unsigned char packet[8]; // own packet of the thread, as in the game
	memcpy(packet, &o.health, 4);
	memcpy(packet + 4, o.owner ? &o.owner->health : &o.health, 4);
	memcpy(&e.health, packet, 4);
	memcpy(&e.owner_health, packet + 4, 4);
	++e.reads;
	if (order)
		order->push_back(i);
	return true;
}

int main()
{
	CHECK(net_update_split::threads(0, 8) == 1);
	CHECK(net_update_split::threads(16, 8) == 1);
	CHECK(net_update_split::threads(17, 8) == 2);
	CHECK(net_update_split::threads(5000, 64) == 64);

	net_update_split split;
	for (uint32_t count : {0u, 1u, 15u, 16u, 17u, 900u, 3001u})
		for (uint32_t threads : {1u, 2u, 3u, 4u, 6u, 8u, 12u, 24u})
			for (int frame = 0; frame < 5; ++frame)
			{
				std::vector<object> objects(count);
				std::vector<entity> serial(count);
				for (uint32_t i = 0; i < count; ++i)
				{
					objects[i] = {i * 7 + frame, (i % 3 && i) ? &objects[i / 2] : nullptr, i % 11 != 0};
					serial[i].script = i % 97 == 5;
				}
				std::vector<entity> parallel = serial;
				for (uint32_t i = 0; i < count; ++i)
					update(objects, serial, i, nullptr, false);

				split.start(count);
				std::vector<std::thread> pool;
				for (uint32_t t = 1; t < net_update_split::threads(count, threads); ++t)
					pool.emplace_back([&] { split.work([&](uint32_t i) { return update(objects, parallel, i, nullptr, true); }); });
				split.work([&](uint32_t i) { return update(objects, parallel, i, nullptr, true); });
				for (std::thread& t : pool)
					t.join();
				std::vector<uint32_t> order;
				split.finish([&](uint32_t i) { return update(objects, parallel, i, &order, false); });

				CHECK(std::is_sorted(order.begin(), order.end()));
				for (uint32_t i = 0; i < count; ++i)
				{
					CHECK(parallel[i].reads == int(objects[i].relevant));
					CHECK(parallel[i].health == serial[i].health && parallel[i].owner_health == serial[i].owner_health);
				}
			}
	printf("net_update: ok\n");
}
