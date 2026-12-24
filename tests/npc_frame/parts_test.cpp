// Checks src/xrGame/npc_frame_parts.h: a frame put together from what changed and what was
// kept is the frame the slow way gives, within the promised age. With the argument "time":
// how long that takes for 52 NPCs who all know each other.
#include "npc_frame_parts.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <random>
#include <thread>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

using namespace npc_frame_space;

// A stand-in for an engine object and its memory
struct memory_item
{
	const struct thing* object;
	uint32_t time;
	bool enabled;
	char rest[80]; // about the size of the engine's
};

struct thing
{
	uint16_t id;
	uint32_t serial;
	uint16_t number;
	float pos[3];
	bool alive;
	std::vector<memory_item> lists[3];
	uint32_t last_turn;
};

struct world
{
	std::vector<thing*> things;
	std::vector<uint8_t> hostile; // number * 256 + number: the truth the cache has to follow
	std::vector<uint8_t> taken;
	uint32_t changes, serial;
	std::mt19937 rnd;

	world() : hostile(256 * 256), taken(256), changes(1), serial(1), rnd(5)
	{
	}
	~world()
	{
		for (thing* t : things)
			delete t;
	}
	uint32_t dice(uint32_t n) { return rnd() % n; }

	void spawn(relation_cache& cache)
	{
		thing* t = new thing();
		for (bool again = true; again;)
		{
			t->id = uint16_t(dice(300)); // ids are used again soon
			again = false;
			for (thing* other : things)
				again |= other->id == t->id;
		}
		t->serial = serial++;
		while (taken[t->number])
			++t->number;
		taken[t->number] = 1;
		for (int i = 0; i < 256; ++i)
		{
			hostile[t->number * 256 + i] = uint8_t(dice(2));
			hostile[i * 256 + t->number] = uint8_t(dice(2));
		}
		cache.forget(t->number);
		t->alive = true;
		for (float& p : t->pos)
			p = float(dice(1000)) / 10.f;
		things.push_back(t);
	}

	void remove(size_t index)
	{
		thing* gone = things[index];
		for (thing* t : things)
			for (auto& list : t->lists)
				for (size_t i = list.size(); i-- > 0;)
					if (list[i].object == gone)
						list.erase(list.begin() + i);
		taken[gone->number] = 0;
		things.erase(things.begin() + index);
		delete gone;
	}

	void learn(thing* who, uint32_t now)
	{
		const thing* what = things[dice(uint32_t(things.size()))];
		auto& list = who->lists[dice(3)];
		for (memory_item& item : list)
			if (item.object == what)
			{
				item.time = now;
				item.enabled = dice(10) != 0;
				return;
			}
		memory_item item;
		memset(&item, 0, sizeof(item));
		item.object = what;
		item.time = now;
		item.enabled = true;
		list.push_back(item);
	}
};

struct builder
{
	frame_recycler frames;
	relation_cache cache;
	target_set targets;
	std::vector<uint8_t> askable;
	uint64_t lookups = 0;
	uint32_t collected = 0;

	static void rows_of(world& w, npc_frame& frame)
	{
		for (thing* t : w.things)
		{
			npc_row row;
			memset(&row, 0, sizeof(row));
			row.id = t->id;
			row.spawn_serial = t->serial;
			row.flags = t->alive ? uint8_t(row_alive) : uint8_t(0);
			memcpy(row.pos, t->pos, sizeof(row.pos));
			frame.rows.push_back(row);
		}
	}

	std::shared_ptr<npc_frame> build(world& w, uint32_t now, const npc_frame* last, uint32_t interval)
	{
		std::shared_ptr<npc_frame> frame = frames.take();
		CHECK(frame->rows.empty() && frame->pairs[list_enemy].empty() && frame->head.time_ms == 0);
		frame->head.time_ms = now;
		rows_of(w, *frame);
		frame->index_rows();
		askable.clear();
		for (const npc_row& row : frame->rows)
			askable.push_back(row.flags & row_alive);
		const npc_frame* before = (last && same_rows(*frame, *last)) ? last : nullptr;

		std::vector<pair_row>& pairs = frame->pairs[list_enemy];
		targets.start(frame->rows.size());
		for (size_t slot = 0; slot < w.things.size(); ++slot)
		{
			frame->first_pair[list_enemy].push_back(uint32_t(pairs.size()));
			thing& who = *w.things[slot];
			if (!who.alive)
				continue;
			const bool turn = due(now, interval, who.number, who.last_turn);
			if (before && !turn)
			{
				carry_over(*frame, *before, list_enemy, uint16_t(slot), askable);
				continue;
			}
			++collected;
			for (const auto& list : who.lists)
				for (const memory_item& item : list)
				{
					if (!item.enabled)
						continue;
					const uint16_t to = frame->slot_of_id[item.object->id];
					if (to != no_slot && w.things[to] == item.object)
						targets.add(to, item.time);
				}
			targets.take([&](uint16_t to, uint32_t time)
			{
				if (to == slot)
					return;
				const relation_cache::cell& known = cache.get(who.number, w.things[to]->number, w.changes, [&](relation_cache::cell& cell)
				{
					++lookups;
					cell.enemy = w.hostile[who.number * 256 + w.things[to]->number];
					cell.relation = cell.enemy ? 2 : 1;
				});
				pair_row pair;
				memset(&pair, 0, sizeof(pair));
				pair.observer_slot = uint16_t(slot);
				pair.target_slot = to;
				pair.memory_time = time;
				pair.relation = known.relation;
				pair.flags = known.enemy ? uint8_t(pair_relation_enemy) : uint8_t(0);
				refresh_pair(*frame, askable, pair);
				pairs.push_back(pair);
			});
		}
		frame->first_pair[list_enemy].push_back(uint32_t(pairs.size()));
		for (int list = 1; list < list_count; ++list)
			frame->first_pair[list].assign(frame->rows.size() + 1, 0);
		return frame;
	}

	// As the snapshot was built before: no cache, every pair new, sorted at the end
	static std::shared_ptr<npc_frame> slow(world& w, uint32_t now)
	{
		auto frame = std::make_shared<npc_frame>();
		frame->head.time_ms = now;
		rows_of(w, *frame);
		frame->finish();
		for (size_t slot = 0; slot < w.things.size(); ++slot)
		{
			thing& who = *w.things[slot];
			if (!who.alive)
				continue;
			std::vector<uint32_t> time(w.things.size(), 0);
			std::vector<bool> seen(w.things.size(), false);
			for (const auto& list : who.lists)
				for (const memory_item& item : list)
					if (item.enabled && item.object != &who)
					{
						const uint16_t to = frame->slot_of_id[item.object->id];
						seen[to] = true;
						time[to] = std::max(time[to], item.time);
					}
			for (size_t to = w.things.size(); to-- > 0;)
			{
				if (!seen[to])
					continue;
				pair_row pair;
				memset(&pair, 0, sizeof(pair));
				pair.observer_slot = uint16_t(slot);
				pair.target_slot = uint16_t(to);
				pair.memory_time = time[to];
				const float dx = who.pos[0] - w.things[to]->pos[0], dy = who.pos[1] - w.things[to]->pos[1], dz = who.pos[2] - w.things[to]->pos[2];
				pair.dist = std::sqrt(dx * dx + dy * dy + dz * dz);
				const bool enemy = !!w.hostile[who.number * 256 + w.things[to]->number];
				pair.relation = enemy ? 2 : 1;
				pair.flags = uint8_t((enemy ? pair_relation_enemy : 0) | ((enemy && w.things[to]->alive) ? pair_tests_passed : 0));
				frame->pairs[list_enemy].push_back(pair);
			}
		}
		frame->finish();
		return frame;
	}
};

static bool same_pairs(const npc_frame& a, const npc_frame& b, size_t slot, bool distances)
{
	const uint32_t first_a = a.first_pair[list_enemy][slot], first_b = b.first_pair[list_enemy][slot];
	const uint32_t count = a.first_pair[list_enemy][slot + 1] - first_a;
	if (count != b.first_pair[list_enemy][slot + 1] - first_b)
		return false;
	for (uint32_t i = 0; i < count; ++i)
	{
		pair_row x = a.pairs[list_enemy][first_a + i], y = b.pairs[list_enemy][first_b + i];
		if (!distances)
		{
			x.dist = y.dist = 0.f;
			x.flags &= uint8_t(~pair_tests_passed);
			y.flags &= uint8_t(~pair_tests_passed);
		}
		if (memcmp(&x, &y, sizeof(x)))
			return false;
	}
	return true;
}

static void test_equal(uint32_t interval)
{
	world w;
	builder b;
	for (int i = 0; i < 70; ++i) // more than one word of the target set
		w.spawn(b.cache);
	std::shared_ptr<npc_frame> last;
	std::vector<std::shared_ptr<npc_frame>> history; // slow frames of the interval
	uint32_t now = 1000;
	for (int n = 0; n < 400; ++n)
	{
		now += 5 + w.dice(20);
		for (int i = 0; i < 40; ++i)
			w.learn(w.things[w.dice(uint32_t(w.things.size()))], now);
		for (int i = 0; i < 5; ++i)
			w.things[w.dice(uint32_t(w.things.size()))]->pos[w.dice(3)] = float(w.dice(1000)) / 10.f;
		if (w.dice(20) == 0)
		{
			w.hostile[w.dice(256 * 256)] ^= 1;
			for (int i = 0; i < 200; ++i)
				w.hostile[w.dice(80) * 256 + w.dice(80)] ^= 1;
			++w.changes;
		}
		bool changed = false;
		if (w.dice(40) == 0)
			w.things[w.dice(uint32_t(w.things.size()))]->alive = false;
		if (w.dice(40) == 0)
		{
			w.remove(w.dice(uint32_t(w.things.size())));
			w.spawn(b.cache); // often takes over the number, sometimes the id
			changed = true;
		}

		const std::shared_ptr<npc_frame> frame = b.build(w, now, interval ? last.get() : nullptr, interval);
		const std::shared_ptr<npc_frame> slow = builder::slow(w, now);
		CHECK(frame->rows.size() == slow->rows.size());
		for (size_t i = 0; i < frame->rows.size(); ++i)
			CHECK(frame->row_of_id(slow->rows[i].id) == &frame->rows[i]);
		uint32_t known_ids = 0;
		for (uint16_t slot : frame->slot_of_id)
			known_ids += slot != no_slot;
		CHECK(known_ids == frame->rows.size()); // nothing left over from the frame's last use

		if (changed)
			history.clear();
		history.push_back(slow);
		while (history.size() > 1 && now - history[1]->head.time_ms > interval)
			history.erase(history.begin());
		for (size_t slot = 0; slot < frame->rows.size(); ++slot)
		{
			if (!interval || changed)
				CHECK(same_pairs(*frame, *slow, slot, true));
			// Otherwise the pairs of some moment of the last interval, with today's distances
			bool found = false;
			for (const auto& past : history)
				found |= same_pairs(*frame, *past, slot, false);
			CHECK(found || !w.things[slot]->alive);
			for (uint32_t i = frame->first_pair[list_enemy][slot]; i < frame->first_pair[list_enemy][slot + 1]; ++i)
			{
				const pair_row& pair = frame->pairs[list_enemy][i];
				const thing &from = *w.things[slot], &to = *w.things[pair.target_slot];
				const float dx = from.pos[0] - to.pos[0], dy = from.pos[1] - to.pos[1], dz = from.pos[2] - to.pos[2];
				CHECK(pair.dist == std::sqrt(dx * dx + dy * dy + dz * dz));
				CHECK(!!(pair.flags & pair_tests_passed) == ((pair.flags & pair_relation_enemy) && to.alive));
			}
		}
		last = frame;
	}
	CHECK(!interval || b.collected < 400u * 70u * 2 / 3); // something was taken over
}

static void test_due()
{
	std::vector<uint32_t> last(52, 0), when(52, 0);
	uint32_t most = 0;
	for (uint32_t now = 1000; now < 21000; now += 10)
	{
		uint32_t count = 0;
		for (uint32_t i = 0; i < 52; ++i)
			if (due(now, 50, i, last[i]))
			{
				CHECK(when[i] == 0 || now - when[i] <= 60); // the interval and at most one frame
				when[i] = now;
				++count;
			}
			else
				CHECK(when[i] && now - when[i] < 50);
		if (now > 1050)
			most = std::max(most, count);
	}
	CHECK(most <= 16); // of 52, a fifth being ideal
}

// Readers on other threads hold frames while they are given back and used again
static void test_threads()
{
	npc_frame_holder holder;
	std::atomic<bool> stop(false);
	std::atomic<uint32_t> reads(0);
	std::vector<std::thread> readers;
	{
		frame_recycler frames;
		for (int i = 0; i < 4; ++i)
			readers.emplace_back([&]
			{
				while (!stop.load())
				{
					const std::shared_ptr<const npc_frame> mine = holder.get();
					if (!mine)
						continue;
					for (int again = 0; again < 3; ++again)
						for (const npc_row& row : mine->rows)
							CHECK(row.spawn_serial == mine->head.frame && mine->row_of_id(row.id) == &row);
					reads.fetch_add(1);
				}
			});
		for (uint32_t n = 1; n <= 1000 || reads.load() < 100; ++n)
		{
			std::shared_ptr<npc_frame> frame = frames.take();
			frame->head.frame = n;
			frame->rows.resize(5 + n % 40);
			for (size_t i = 0; i < frame->rows.size(); ++i)
			{
				memset(&frame->rows[i], 0, sizeof(npc_row));
				frame->rows[i].id = uint16_t(n * 13 + i);
				frame->rows[i].spawn_serial = n;
			}
			frame->index_rows();
			holder.publish(frame);
		}
	} // the recycler goes first
	stop.store(true);
	for (auto& reader : readers)
		reader.join();
}

static void measure()
{
	world w;
	builder b;
	for (int i = 0; i < 52; ++i)
		w.spawn(b.cache);
	for (thing* who : w.things)
		for (thing* what : w.things)
			for (int list = 0; list < 2; ++list)
			{
				memory_item item;
				memset(&item, 0, sizeof(item));
				item.object = what;
				item.enabled = true;
				who->lists[list].push_back(item);
			}
	const int frames = 5000;
	auto run = [&](const char* name, std::function<std::shared_ptr<npc_frame>(uint32_t, const npc_frame*)> make)
	{
		std::shared_ptr<npc_frame> last;
		const auto start = std::chrono::steady_clock::now();
		for (int n = 0; n < frames; ++n)
			last = make(100000 + uint32_t(n) * 16, last.get());
		const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / frames;
		printf("  %-44s %6.1f us/frame, %zu pairs\n", name, us, last->pairs[list_enemy].size());
	};
	printf("npc_frame parts, 52 objects, stand-in objects, no engine calls:\n");
	run("the slow way", [&](uint32_t now, const npc_frame*) { return builder::slow(w, now); });
	run("all pairs every frame", [&](uint32_t now, const npc_frame*) { return b.build(w, now, nullptr, 1); });
	run("pairs of an observer every 50 ms", [&](uint32_t now, const npc_frame* last) { return b.build(w, now, last, 50); });
}

int main(int argc, char** argv)
{
	if (argc > 1 && !strcmp(argv[1], "time"))
	{
		measure();
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "threads"))
	{
		test_threads();
		printf("npc_frame parts (threads): ok\n");
		return 0;
	}
	test_equal(0);
	test_equal(50);
	test_due();
	test_threads();
	printf("npc_frame parts: ok\n");
	return 0;
}
