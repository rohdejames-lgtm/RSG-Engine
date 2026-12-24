// A made-up frame for the script worker tests: "count" objects on a line, the
// first one the player, every thinking object remembers some of the others.
#pragma once
#include "npc_frame.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

inline std::shared_ptr<npc_frame> make_frame(uint32_t time_ms, int count, uint32_t serial_base = 500)
{
	using namespace npc_frame_space;
	auto frame = std::make_shared<npc_frame>();
	frame->head.frame = time_ms / 16;
	frame->head.time_ms = time_ms;
	frame->head.script[0] = 20.f; // "hour of the day" for the test scripts
	for (int i = 0; i < count; ++i)
	{
		npc_row row;
		memset(&row, 0, sizeof(row));
		row.id = uint16_t(i * 3);
		row.spawn_serial = serial_base + i;
		row.kind = uint8_t(i == 0 ? kind_actor : (i % 4 == 0 ? kind_monster : kind_stalker));
		row.flags = uint8_t(row_alive | row_visible_for_ai | (i == 0 ? 0 : row_thinks));
		row.pos[0] = float(i * 7);
		row.pos[1] = float(i % 5);
		row.script[0] = float(i % 3);
		frame->rows.push_back(row);
	}
	for (int o = 1; o < count; ++o)
		for (int t = 0; t < count; ++t)
		{
			if (t == o || (o * 7 + t * 3) % 4 == 0)
				continue;
			pair_row pair;
			memset(&pair, 0, sizeof(pair));
			pair.observer_slot = uint16_t(o);
			pair.target_slot = uint16_t(t);
			pair.dist = float(abs(o - t) * 7);
			pair.relation = int8_t((o + t) % 3);
			pair.flags = uint8_t(pair_relation_enemy | (((o + t) % 5) ? pair_tests_passed : 0));
			frame->pairs[list_enemy].push_back(pair);
			if ((o + t) % 2)
				frame->pairs[list_vision].push_back(pair);
		}
	frame->finish();
	return frame;
}

// What the test judges answer for a pair: near ones are enemies, odd targets cannot be told
inline int expected(const npc_row& from, const npc_row& to, const pair_row& pair, float hour)
{
	if (to.id % 2)
		return -1;
	return (pair.dist < 100.f + from.script[0] * 10.f + hour) ? 1 : 0;
}
