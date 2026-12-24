// Checks src/xrGame/script_workers_core.h with a stand-in for the Lua state:
// which pairs are judged, answers on the board, errors, parking, a newer frame.
#include "test_frame.h"
#include "script_workers_core.h"
#include <algorithm>
#include <map>

using namespace script_workers;
using namespace npc_frame_space;

struct fake_state
{
	std::atomic<int> inside; // more than one thread in a state at once is the bug to catch
	std::atomic<uint64_t> runs, collects, full_collects;
	std::atomic<int> fail; // runs that still have to fail
	static std::atomic<bool> gate; // closed: a run waits inside until it opens
	static std::atomic<int> waiting;

	fake_state() : inside(0), runs(0), collects(0), full_collects(0), fail(0) {}

	bool run(int, const npc_frame& frame, int list, const uint32_t* indices, uint32_t count, out_cell* out, std::string& error)
	{
		CHECK(inside.fetch_add(1) == 0);
		runs.fetch_add(1);
		if (gate.load())
		{
			waiting.fetch_add(1);
			while (gate.load())
				std::this_thread::sleep_for(std::chrono::microseconds(200));
		}
		bool ok = true;
		if (fail.load() > 0)
		{
			fail.fetch_sub(1);
			error = "made-up error";
			ok = false;
		}
		for (uint32_t i = 0; ok && i < count; ++i)
		{
			const pair_row& pair = frame.pairs[list][indices[i]];
			const int verdict = expected(frame.rows[pair.observer_slot], frame.rows[pair.target_slot], pair, frame.head.script[0]);
			out[i].has = verdict >= 0;
			out[i].value = float(verdict);
		}
		CHECK(inside.fetch_sub(1) == 1);
		return ok;
	}

	bool forget(int, uint16_t, std::string&) { return true; }
	int memory_kb() const { return 100; }

	void collect(bool everything)
	{
		CHECK(inside.fetch_add(1) == 0);
		(everything ? full_collects : collects).fetch_add(1);
		CHECK(inside.fetch_sub(1) == 1);
	}
};

std::atomic<bool> fake_state::gate(false);
std::atomic<int> fake_state::waiting(0);

static std::vector<std::string> log_lines;
static std::mutex log_lock;

// Every pair of the frame has exactly the answer it should have, or none
static void check_board(const npc_frame& frame, const script_answers::board& board, uint32_t generation, bool with_actor, uint32_t expect_time)
{
	uint32_t answers = 0;
	for (const pair_row& pair : frame.pairs[list_enemy])
	{
		const npc_row& from = frame.rows[pair.observer_slot];
		const npc_row& to = frame.rows[pair.target_slot];
		script_answers::answer a;
		const bool has = board.read(script_answers::make_key(from.id, to.id), generation, a);
		const int verdict = expected(from, to, pair, frame.head.script[0]);
		const bool should = (pair.flags & pair_tests_passed) && verdict >= 0 && (with_actor || (from.kind != kind_actor && to.kind != kind_actor));
		CHECK(has == should);
		if (!has)
			continue;
		++answers;
		CHECK(a.value == float(verdict));
		CHECK(a.time_ms == expect_time);
		CHECK(script_answers::usable(a, frame.head.time_ms, 1000, from.spawn_serial, to.spawn_serial));
	}
	CHECK(answers > 50);
}

template <typename Pool>
static void wait_done(Pool& pool, uint64_t frames)
{
	(void)frames;
	CHECK(pool.wait_finished(20000));
}

static void run_tests(int threads)
{
	script_answers::board board;
	fake_state states[max_threads];
	{
		worker_pool<fake_state> pool;
		std::atomic<int> started(0);
		pool.set_hooks([&](int) { started.fetch_add(1); }, [](const char* text)
		{
			std::lock_guard<std::mutex> guard(log_lock);
			log_lines.push_back(text);
		});
		for (int i = 0; i < max_threads; ++i)
			pool.set_state(i, &states[i]);
		pool_kind& kind = pool.kinds[2];
		kind.used = true;
		kind.list = list_enemy;
		kind.refresh_ms = 100;
		kind.board = &board;
		pool.set_threads(threads);

		// First frame: everything that may be asked gets its answer; the player's pairs do not
		auto frame = make_frame(1000, 60);
		pool.post(frame, 1);
		wait_done(pool, 1);
		// The others may have finished the frame before a thread got its first turn on a busy PC
		for (int i = 0; i < 20000 && started.load() < threads; ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		CHECK(started.load() == threads);
		check_board(*frame, board, 1, false, 1000);
		const uint64_t judged = pool.counters.judged.load();
		CHECK(judged > 0 && pool.counters.written.load() > 0 && pool.counters.written.load() < judged);

		// 50 ms later the answers are young enough: only the "cannot tell" pairs are asked again
		auto frame2 = make_frame(1050, 60);
		pool.post(frame2, 1);
		wait_done(pool, 2);
		check_board(*frame2, board, 1, false, 1000);
		CHECK(pool.counters.judged.load() - judged == judged - pool.counters.written.load());

		// 150 ms later they are worked out again
		auto frame3 = make_frame(1150, 60);
		pool.post(frame3, 1);
		wait_done(pool, 3);
		check_board(*frame3, board, 1, false, 1150);

		// With the player's pairs, in a new generation
		kind.with_actor = true;
		auto frame4 = make_frame(5000, 60);
		pool.post(frame4, 2);
		wait_done(pool, 4);
		check_board(*frame4, board, 2, true, 5000);
		kind.with_actor = false;

		// Objects with new owners of their ids: the old answers are not taken for young ones
		auto frame5 = make_frame(5010, 60, 9000);
		pool.post(frame5, 2);
		wait_done(pool, 5);
		for (const pair_row& pair : frame5->pairs[list_enemy])
		{
			const npc_row& from = frame5->rows[pair.observer_slot];
			const npc_row& to = frame5->rows[pair.target_slot];
			script_answers::answer a;
			if (!board.read(script_answers::make_key(from.id, to.id), 2, a))
				continue;
			// The player's pairs were not asked again: their answers are those of the old owners
			const bool player = (from.kind == kind_actor || to.kind == kind_actor);
			CHECK(a.time_ms == (player ? 5000u : 5010u));
			CHECK(script_answers::usable(a, 5010, 1000, from.spawn_serial, to.spawn_serial) == !player);
		}
		uint64_t runs = 0, collects = 0, full = 0;
		for (fake_state& state : states)
		{
			runs += state.runs.load();
			collects += state.collects.load();
			full += state.full_collects.load();
		}
		CHECK(runs > 0 && collects > 0 && full > 0);
		CHECK(collects == pool.counters.observers.load());

		// A newer frame while the old one is being worked on: the old one is left, the new one is finished
		fake_state::waiting.store(0);
		fake_state::gate.store(true);
		auto slow = make_frame(9000, 60);
		pool.post(slow, 3);
		while (fake_state::waiting.load() < threads)
			std::this_thread::yield();
		auto fast = make_frame(9100, 60);
		pool.post(fast, 3);
		fake_state::gate.store(false);
		wait_done(pool, 7);
		CHECK(pool.counters.frames_overtaken.load() >= 1);
		// every pair has an answer from one of the two frames
		for (const pair_row& pair : fast->pairs[list_enemy])
		{
			const npc_row& from = fast->rows[pair.observer_slot];
			const npc_row& to = fast->rows[pair.target_slot];
			script_answers::answer a;
			const bool has = board.read(script_answers::make_key(from.id, to.id), 3, a);
			const bool should = (pair.flags & pair_tests_passed) && expected(from, to, pair, 20.f) >= 0 && from.kind != kind_actor && to.kind != kind_actor;
			CHECK(has == should);
			CHECK(!has || a.time_ms == 9000 || a.time_ms == 9100);
		}

		// Errors: logged, and after the third the kind is off
		for (fake_state& state : states)
			state.fail.store(1000);
		pool.post(make_frame(20000, 60), 4);
		wait_done(pool, 8);
		CHECK(kind.off.load() && kind.errors.load() >= 3);
		{
			std::lock_guard<std::mutex> guard(log_lock);
			CHECK(!log_lines.empty() && log_lines.size() <= 2 + size_t(threads));
			// With several threads the lines may arrive in either order
			int off_lines = 0;
			for (const std::string& line : log_lines)
			{
				CHECK(line.find("made-up error") != std::string::npos);
				off_lines += (line.find("off until") != std::string::npos);
			}
			CHECK(off_lines == 1);
			log_lines.clear();
		}
		const uint64_t before = pool.counters.judged.load();
		pool.post(make_frame(21000, 60), 4);
		wait_done(pool, 9);
		CHECK(pool.counters.judged.load() == before);
		script_answers::answer a;
		CHECK(!board.read(script_answers::make_key(3, 6), 4, a));

		// No threads: a posted frame just waits; then threads again
		kind.off.store(false);
		kind.errors.store(0);
		for (fake_state& state : states)
			state.fail.store(0);
		pool.set_threads(0);
		auto waiting = make_frame(30000, 60);
		pool.post(waiting, 5);
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		CHECK(pool.counters.judged.load() == before);
		pool.set_threads(threads);
		while (pool.counters.judged.load() == before)
			std::this_thread::yield();
		CHECK(pool.park(20000));
		// parked in the middle: whatever is on the board is right
		for (const pair_row& pair : waiting->pairs[list_enemy])
		{
			const npc_row& from = waiting->rows[pair.observer_slot];
			const npc_row& to = waiting->rows[pair.target_slot];
			if (board.read(script_answers::make_key(from.id, to.id), 5, a))
				CHECK(a.value == float(expected(from, to, pair, 20.f)));
		}

		// Parked: nothing runs until the next post; stop ends the threads
		const uint64_t runs_before = states[0].runs.load();
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
		CHECK(states[0].runs.load() == runs_before);
		CHECK(pool.stop());
		CHECK(!pool.broken());
		// and it can be used again
		pool.set_threads(threads);
		pool.post(make_frame(40000, 60), 6);
		wait_done(pool, 11);
		CHECK(board.read(script_answers::make_key(3, 6), 6, a) && a.time_ms == 40000);
	}
}

// A stand-in for a shard's state: remembers how often it judged each pair, and
// checks that only observers of its own shard ever reach it
struct memory_state
{
	int shard;
	std::atomic<int> inside;
	std::map<uint64_t, int> seen; // only ever one thread inside
	std::vector<uint16_t> forgotten;
	static std::atomic<int> size_kb;

	memory_state() : shard(-1), inside(0) {}

	bool run(int, const npc_frame& frame, int list, const uint32_t* indices, uint32_t count, out_cell* out, std::string&)
	{
		CHECK(inside.fetch_add(1) == 0);
		for (uint32_t i = 0; i < count; ++i)
		{
			const pair_row& pair = frame.pairs[list][indices[i]];
			const npc_row& from = frame.rows[pair.observer_slot];
			CHECK(shard < 0 || shard_of(from.id) == shard);
			out[i].has = 1;
			out[i].value = float(++seen[script_answers::make_key(from.id, frame.rows[pair.target_slot].id)]);
		}
		CHECK(inside.fetch_sub(1) == 1);
		return true;
	}

	bool forget(int, uint16_t id, std::string&)
	{
		CHECK(inside.fetch_add(1) == 0);
		forgotten.push_back(id);
		CHECK(inside.fetch_sub(1) == 1);
		return true;
	}

	int memory_kb() const { return size_kb.load(); }
	void collect(bool) {}
};

std::atomic<int> memory_state::size_kb(100);

static void run_shard_tests(int threads)
{
	script_answers::board with_memory, without_memory;
	memory_state own[max_threads], shards[shard_count];
	worker_pool<memory_state> pool;
	pool.set_hooks(nullptr, [](const char* text)
	{
		std::lock_guard<std::mutex> guard(log_lock);
		log_lines.push_back(text);
	});
	for (int i = 0; i < max_threads; ++i)
		pool.set_state(i, &own[i]);
	for (int i = 0; i < shard_count; ++i)
	{
		shards[i].shard = i;
		pool.set_shard_state(i, &shards[i]);
	}
	pool.kinds[0].used = true;
	pool.kinds[0].list = list_enemy;
	pool.kinds[0].stateful = true;
	pool.kinds[0].board = &with_memory;
	pool.kinds[1].used = true;
	pool.kinds[1].list = list_enemy;
	pool.kinds[1].board = &without_memory;
	pool.set_threads(threads);

	// Every frame judges every askable pair once, in its observer's shard: after n frames the count is n
	const uint32_t frames = 30;
	std::shared_ptr<npc_frame> frame;
	for (uint32_t n = 1; n <= frames; ++n)
	{
		frame = make_frame(1000 + n * 100, 60);
		pool.post(frame, 1);
		CHECK(pool.wait_finished(20000));
	}
	uint32_t answers = 0, used_shards = 0;
	for (const pair_row& pair : frame->pairs[list_enemy])
	{
		const npc_row& from = frame->rows[pair.observer_slot];
		const npc_row& to = frame->rows[pair.target_slot];
		script_answers::answer a;
		const bool should = (pair.flags & pair_tests_passed) && from.kind != kind_actor && to.kind != kind_actor;
		CHECK(with_memory.read(script_answers::make_key(from.id, to.id), 1, a) == should);
		CHECK(without_memory.read(script_answers::make_key(from.id, to.id), 1, a) == should);
		if (!should)
			continue;
		++answers;
		CHECK(with_memory.read(script_answers::make_key(from.id, to.id), 1, a) && a.value == float(frames));
	}
	CHECK(answers > 50);
	for (int i = 0; i < shard_count; ++i)
	{
		used_shards += !shards[i].seen.empty();
		CHECK(shards[i].forgotten.empty());
		CHECK(pool.counters.shard_observers[i].load() > 0 || shards[i].seen.empty());
	}
	CHECK(used_shards >= 6); // 59 observers: a spread that leaves shards empty would be no spread
	for (int i = 0; i < max_threads; ++i)
		CHECK(i < threads || own[i].seen.empty());

	// Ten objects leave: every shard is told to forget each of them once, before its next work
	pool.post(make_frame(10000, 50), 1);
	CHECK(pool.wait_finished(20000));
	for (int i = 0; i < shard_count; ++i)
	{
		std::vector<uint16_t> gone = shards[i].forgotten;
		std::sort(gone.begin(), gone.end());
		CHECK(gone.size() == 10);
		for (int n = 0; n < 10; ++n)
			CHECK(gone[n] == uint16_t((50 + n) * 3));
		shards[i].forgotten.clear();
	}
	CHECK(pool.counters.forgotten.load() == 10);
	// The same ids with new owners: all are forgotten
	pool.post(make_frame(10100, 50, 9000), 1);
	CHECK(pool.wait_finished(20000));
	for (int i = 0; i < shard_count; ++i)
	{
		CHECK(shards[i].forgotten.size() == 50);
		shards[i].forgotten.clear();
	}
	// Nothing changes: nothing to forget
	pool.post(make_frame(10200, 50, 9000), 1);
	CHECK(pool.wait_finished(20000));
	for (int i = 0; i < shard_count; ++i)
		CHECK(shards[i].forgotten.empty());

	// A state over the limit loses its kinds, with one line in the log
	{
		std::lock_guard<std::mutex> guard(log_lock);
		log_lines.clear();
	}
	pool.memory_limit_kb.store(4096);
	pool.post(make_frame(10300, 50, 9000), 1);
	CHECK(pool.wait_finished(20000));
	CHECK(!pool.kinds[0].off.load() && !pool.kinds[1].off.load());
	memory_state::size_kb.store(5000);
	pool.post(make_frame(10400, 50, 9000), 1);
	CHECK(pool.wait_finished(20000));
	CHECK(pool.kinds[0].off.load() && pool.kinds[1].off.load());
	{
		std::lock_guard<std::mutex> guard(log_lock);
		CHECK(log_lines.size() == 2 && log_lines[0].find("lua_workers_mem_mb") != std::string::npos);
		log_lines.clear();
	}
	memory_state::size_kb.store(100);
	const uint64_t judged = pool.counters.judged.load();
	pool.post(make_frame(10500, 50, 9000), 1);
	CHECK(pool.wait_finished(20000));
	CHECK(pool.counters.judged.load() == judged);

	// Fewer threads, then more again, while frames keep coming: the memory stays where it is
	pool.kinds[0].off.store(false);
	pool.kinds[1].off.store(false);
	for (uint32_t n = 0; n < 40; ++n)
	{
		pool.set_threads(1 + int(n * 7 % uint32_t(threads)));
		pool.post(make_frame(20000 + n * 100, 50, 9000), 1);
		if (n % 3 == 0)
			CHECK(pool.wait_finished(20000));
	}
	pool.set_threads(threads);
	pool.post(make_frame(30000, 50, 9000), 1);
	CHECK(pool.wait_finished(20000));
	CHECK(pool.stop());
}

// A state that is too slow for the frame rate: after three runs it does not come back
// before the next frame has been posted
struct slow_state
{
	int left;
	static std::atomic<int> waiting, released;

	slow_state() : left(0) {}

	bool run(int, const npc_frame&, int, const uint32_t*, uint32_t count, out_cell* out, std::string&)
	{
		static int runs = 0; // one thread
		for (uint32_t i = 0; i < count; ++i)
		{
			out[i].has = 1;
			out[i].value = 1.f;
		}
		if (++runs % 3 == 0)
		{
			const int turn = waiting.fetch_add(1) + 1;
			while (released.load() < turn)
				std::this_thread::yield();
		}
		return true;
	}

	bool forget(int, uint16_t, std::string&) { return true; }
	int memory_kb() const { return 100; }
	void collect(bool) {}
};

std::atomic<int> slow_state::waiting(0), slow_state::released(0);

// Frames keep overtaking each other: every observer still has its turn, again and again
static void run_overload_test()
{
	script_answers::board with_memory, without_memory;
	slow_state own, shards[shard_count];
	worker_pool<slow_state> pool;
	pool.set_state(0, &own);
	for (int i = 0; i < shard_count; ++i)
		pool.set_shard_state(i, &shards[i]);
	pool.kinds[0].used = pool.kinds[1].used = true;
	pool.kinds[0].stateful = true;
	pool.kinds[0].board = &with_memory;
	pool.kinds[1].board = &without_memory;
	pool.set_threads(1);

	const uint32_t frames = 400;
	std::shared_ptr<npc_frame> frame;
	for (uint32_t n = 1; n <= frames; ++n)
	{
		frame = make_frame(1000 + n * 16, 60);
		pool.post(frame, 1);
		slow_state::released.store(int(n) - 1);
		while (slow_state::waiting.load() < int(n))
			std::this_thread::yield();
	}
	for (const pair_row& pair : frame->pairs[list_enemy])
	{
		const npc_row& from = frame->rows[pair.observer_slot];
		const npc_row& to = frame->rows[pair.target_slot];
		if (!(pair.flags & pair_tests_passed) || to.kind == kind_actor)
			continue;
		script_answers::answer a;
		for (const script_answers::board* board : {&with_memory, &without_memory})
		{
			CHECK(board->read(script_answers::make_key(from.id, to.id), 1, a));
			CHECK(frame->head.time_ms - a.time_ms < 200 * 16);
		}
	}
	slow_state::released.store(1 << 30);
	CHECK(pool.stop());
}

// A thread that gets going only after park() has returned touches no state
static void run_late_start_test()
{
	fake_state state;
	worker_pool<fake_state> pool;
	std::atomic<bool> hold(true);
	std::atomic<int> started(0);
	pool.set_hooks([&](int)
	{
		started.fetch_add(1);
		while (hold.load())
			std::this_thread::yield();
	}, nullptr);
	pool.set_state(0, &state);
	pool.set_threads(1);
	pool.post(make_frame(1000, 60), 1);
	while (!started.load())
		std::this_thread::yield();
	CHECK(pool.park(20000));
	hold.store(false); // from here on the states may be closed
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	CHECK(state.runs.load() == 0 && state.collects.load() == 0 && state.full_collects.load() == 0);
	CHECK(pool.stop());
}

// A run that never returns is noticed without waiting, and parking and stopping do not wait for it
static void run_stuck_test()
{
	// Never destroyed, as in the engine: the thread left behind may still be inside
	static fake_state& state = *new fake_state();
	static script_answers::board& board = *new script_answers::board();
	static worker_pool<fake_state>& pool = *new worker_pool<fake_state>();
	pool.set_state(0, &state);
	pool.kinds[0].used = true;
	pool.kinds[0].board = &board;
	pool.set_threads(1);

	// Working, but not stuck: every call ends
	for (uint32_t n = 0; n < 50; ++n)
	{
		pool.post(make_frame(1000 + n * 16, 60), 1);
		CHECK(pool.wait_finished(20000));
		CHECK(!pool.stuck(100, 2000));
	}

	fake_state::waiting.store(0);
	fake_state::gate.store(true);
	pool.post(make_frame(3000, 60), 1);
	while (!fake_state::waiting.load())
		std::this_thread::yield();
	CHECK(!pool.stuck(16, 2000)); // sees the call for the first time
	CHECK(!pool.stuck(100000, 2000)); // one long frame is no proof: 100 ms
	int frames = 0;
	while (!pool.stuck(100, 2000))
		CHECK(++frames < 100);
	CHECK(frames == 18);

	const auto start = std::chrono::steady_clock::now();
	CHECK(!pool.park(0));
	CHECK(!pool.stop(10));
	CHECK(pool.broken());
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
	pool.post(make_frame(3100, 60), 1); // nothing happens any more
	const uint64_t runs = state.runs.load();
	fake_state::gate.store(false);
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	CHECK(state.runs.load() == runs); // it came back after all, found "stop" and ended
}

int main(int argc, char** argv)
{
	const int most = (argc > 1) ? atoi(argv[1]) : 1;
	run_overload_test();
	run_late_start_test();
	run_stuck_test();
	for (int threads = 1; threads <= most; threads = (threads < 2) ? 2 : threads * 2)
	{
		run_tests(threads);
		run_shard_tests(threads);
	}
	printf("script_workers pool (up to %d threads): ok\n", most);
	return 0;
}
