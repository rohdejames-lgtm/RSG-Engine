// Checks src/xrGame/npc_frame.h: pair ranges, a reused id, the text given to
// script workers, and publishing while several threads read.
#include "npc_frame.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

using namespace npc_frame_space;

static std::shared_ptr<npc_frame> make(uint32_t frame_number, int count)
{
	auto frame = std::make_shared<npc_frame>();
	frame->head.frame = frame_number;
	for (int i = 0; i < count; ++i)
	{
		npc_row row;
		memset(&row, 0, sizeof(row));
		row.id = uint16_t(1000 + i * 7);
		row.spawn_serial = 50 + i;
		frame->rows.push_back(row);
	}
	// Every observer but the last sees every third other one; added in scrambled order
	for (int o = count - 2; o >= 0; --o)
		for (int t = count - 1; t >= 0; --t)
			if (t != o && (t + o) % 3 == 0)
			{
				pair_row pair;
				memset(&pair, 0, sizeof(pair));
				pair.observer_slot = uint16_t(o);
				pair.target_slot = uint16_t(t);
				pair.dist = float(o * 100 + t);
				frame->pairs[list_enemy].push_back(pair);
			}
	frame->finish();
	return frame;
}

int main()
{
	const int count = 40;
	auto frame = make(1, count);
	CHECK(frame->head.row_count == uint32_t(count));
	CHECK(frame->first_pair[list_enemy].size() == size_t(count) + 1);
	CHECK(frame->first_pair[list_vision].size() == size_t(count) + 1);
	CHECK(frame->first_pair[list_enemy].back() == frame->pairs[list_enemy].size());
	CHECK(frame->first_pair[list_vision].back() == 0);

	size_t found = 0;
	for (int o = 0; o < count; ++o)
	{
		const uint32_t begin = frame->first_pair[list_enemy][o], end = frame->first_pair[list_enemy][o + 1];
		for (uint32_t i = begin; i < end; ++i)
		{
			CHECK(frame->pairs[list_enemy][i].observer_slot == o);
			CHECK(i == begin || frame->pairs[list_enemy][i - 1].target_slot < frame->pairs[list_enemy][i].target_slot);
		}
		for (int t = 0; t < count; ++t)
		{
			const pair_row* pair = frame->find_pair(list_enemy, uint16_t(1000 + o * 7), 50 + o, uint16_t(1000 + t * 7), 50 + t);
			const bool expected = (o != count - 1) && (t != o) && ((t + o) % 3 == 0);
			CHECK((pair != nullptr) == expected);
			if (pair)
			{
				CHECK(pair->dist == float(o * 100 + t));
				++found;
			}
			CHECK(!frame->find_pair(list_vision, uint16_t(1000 + o * 7), 50 + o, uint16_t(1000 + t * 7), 50 + t));
		}
	}
	CHECK(found == frame->pairs[list_enemy].size());

	// An id that now belongs to another object, on either side
	CHECK(frame->find_pair(list_enemy, 1000, 50, 1021, 53));
	CHECK(!frame->find_pair(list_enemy, 1000, 51, 1021, 53));
	CHECK(!frame->find_pair(list_enemy, 1000, 50, 1021, 99));
	// Ids the frame never saw
	CHECK(!frame->find_pair(list_enemy, 5, 50, 1021, 53));
	CHECK(!frame->find_pair(list_enemy, 1000, 50, 65535, 0));
	CHECK(!frame->row_of_id(1001));
	CHECK(frame->row_of_id(1007) && frame->row_of_id(1007)->slot == 1);

	// A stored relation counts only while no relation has changed since the frame was built
	{
		auto with = make(2, count);
		const_cast<pair_row*>(with->find_pair(list_enemy, 1000, 50, 1021, 53))->flags |= pair_relation_enemy;
		const uint32_t before = relation_changes().load();
		with->head.relation_counter = before;
		CHECK(stored_relation_enemy(with.get(), relation_changes().load(), 1000, 50, 1021, 53) == 1);
		CHECK(stored_relation_enemy(with.get(), relation_changes().load(), 1000, 50, 1042, 56) == 0);
		CHECK(stored_relation_enemy(with.get(), relation_changes().load(), 1000, 50, 1007, 51) == -1); // no such pair
		CHECK(stored_relation_enemy(with.get(), relation_changes().load(), 1000, 77, 1021, 53) == -1); // id reused
		CHECK(stored_relation_enemy(nullptr, relation_changes().load(), 1000, 50, 1021, 53) == -1);
		relation_changed();
		CHECK(relation_changes().load() == before + 1);
		CHECK(stored_relation_enemy(with.get(), relation_changes().load(), 1000, 50, 1021, 53) == -1);
		CHECK(stored_relation_enemy(with.get(), relation_changes().load(), 1000, 50, 1042, 56) == -1);
	}

	// An empty frame answers, too
	npc_frame empty;
	CHECK(!empty.row_of_id(0));
	CHECK(!empty.find_pair(list_enemy, 0, 0, 1, 0));
	empty.finish();
	CHECK(!empty.find_pair(list_enemy, 0, 0, 1, 0));

	const char* text = ffi_text();
	CHECK(strstr(text, "uint32_t spawn_serial;"));
	CHECK(strstr(text, "float script[16];"));
	CHECK(strstr(text, "} pair_row;"));
	CHECK(!strstr(text, "/*") && !strstr(text, "\\"));

	// One publisher, four readers; a reader's frame stays whole while newer ones replace it
	npc_frame_holder holder;
	std::atomic<bool> stop(false);
	std::atomic<uint32_t> reads(0);
	std::vector<std::thread> readers;
	for (int i = 0; i < 4; ++i)
		readers.emplace_back([&]
		{
			uint32_t last = 0;
			while (!stop.load())
			{
				std::shared_ptr<const npc_frame> mine = holder.get();
				if (!mine)
					continue;
				CHECK(mine->head.frame >= last);
				last = mine->head.frame;
				CHECK(mine->head.row_count == mine->rows.size());
				CHECK(mine->first_pair[list_enemy].back() == mine->pairs[list_enemy].size());
				reads.fetch_add(1);
			}
		});
	for (uint32_t n = 1; n <= 300; ++n)
		holder.publish(make(n, 5 + int(n % 20)));
	while (reads.load() < 100)
		std::this_thread::yield();
	stop.store(true);
	for (auto& reader : readers)
		reader.join();
	std::shared_ptr<const npc_frame> last = holder.get();
	CHECK(last && last->head.frame == 300);
	holder.drop();
	CHECK(!holder.get());
	CHECK(last->head.frame == 300 && last.use_count() == 1);

	printf("npc_frame: ok\n");
	return 0;
}
