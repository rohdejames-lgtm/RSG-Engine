// Checks src/xrGame/script_worker_state.h with the tree's LuaJIT: worker files,
// the driver loop, errors, what a worker function can and cannot reach, and the
// pool running real Lua states.
#include "test_frame.h"
#include "script_workers_core.h"
#include <cmath>
#include <fstream>
#include <sstream>

using namespace script_workers;
using namespace npc_frame_space;

static std::vector<std::string> log_lines;
static std::mutex log_lock;
static void log_line(const char* text)
{
	std::lock_guard<std::mutex> guard(log_lock);
	log_lines.push_back(text);
}

// The same rule as expected() in test_frame.h
static const char* enemy_file =
	"local function judge(o, t, pair, mem, frame)\n"
	"  if t.id % 2 == 1 then return nil end\n"
	"  return pair.dist < 100 + o.script[0] * 10 + frame.script[0]\n"
	"end\n"
	"return { kind = 'enemy', version = 3, judge = judge }\n";

static bool load(worker_state& state, int slot, const char* text, kind_info& info, std::string& error)
{
	return state.load(slot, "test.lua", text, strlen(text), info, error);
}

static bool run_one(worker_state& state, int slot, const npc_frame& frame, uint32_t index, out_cell& out, std::string& error)
{
	out.has = 0;
	out.value = -99.f;
	return state.run(slot, frame, list_enemy, &index, 1, &out, error);
}

static void same_as_expected(worker_state& state, const npc_frame& frame)
{
	std::vector<uint32_t> indices;
	for (uint32_t i = 0; i < frame.pairs[list_enemy].size(); ++i)
		indices.push_back(i);
	std::vector<out_cell> out(indices.size());
	std::string error;
	// Several times: the loop gets compiled when the JIT is on
	for (int round = 0; round < 20; ++round)
	{
		memset(out.data(), 0xee, out.size() * sizeof(out_cell));
		CHECK(state.run(0, frame, list_enemy, indices.data(), uint32_t(indices.size()), out.data(), error));
		for (size_t i = 0; i < indices.size(); ++i)
		{
			const pair_row& pair = frame.pairs[list_enemy][i];
			const int verdict = expected(frame.rows[pair.observer_slot], frame.rows[pair.target_slot], pair, frame.head.script[0]);
			CHECK((out[i].has != 0) == (verdict >= 0));
			CHECK(verdict < 0 || out[i].value == float(verdict));
		}
	}
}

static std::string read_file(const std::string& path)
{
	std::ifstream file(path.c_str(), std::ios::binary);
	CHECK(file.good());
	std::stringstream text;
	text << file.rdbuf();
	return text.str();
}

int main(int argc, char** argv)
{
	auto frame = make_frame(1000, 60);
	std::string error;
	kind_info info;

	for (int jit = 1; jit >= 0; --jit)
	{
		worker_state state;
		CHECK(state.create(!!jit, 128, 0, &log_line, error));
		CHECK(load(state, 0, enemy_file, info, error));
		CHECK(info.name == "enemy" && !info.stateful && info.version == 3 && info.list == list_enemy && info.max_age_ms == 0);
		same_as_expected(state, *frame);
		CHECK(state.memory_kb() > 0);
		state.collect(false);
		state.collect(true);
		same_as_expected(state, *frame);
	}

	worker_state state;
	CHECK(state.create(true, 0, 0, &log_line, error));
	out_cell out;

	// Files that are not worker files
	CHECK(!load(state, 1, "return {", info, error) && error.find("test.lua") != std::string::npos);
	CHECK(!load(state, 1, "return 5", info, error) && error.find("must return a table") != std::string::npos);
	CHECK(!load(state, 1, "return { kind = 'x' }", info, error) && error.find("judge") != std::string::npos);
	CHECK(!load(state, 1, "error('at load')", info, error) && error.find("at load") != std::string::npos);
	CHECK(!load(state, 1, "return { kind = 'x', judge = print, pairs = 'nonsense' }", info, error));
	CHECK(load(state, 1, "return { kind = 'visible', judge = function() return 0.25 end, max_age_ms = 80 }", info, error));
	CHECK(info.list == list_vision && info.max_age_ms == 80);
	CHECK(load(state, 1, "return { kind = 'other', pairs = 'vision', stateful = true, judge = function() return true end }", info, error));
	CHECK(info.list == list_vision && info.stateful);

	// Verdicts: true, false, a number, nil; anything else is an error
	CHECK(load(state, 2, "local n = 0\nreturn { kind = 'v', judge = function(o, t, pair)\n"
	                     "  n = n + 1\n  if n == 1 then return true elseif n == 2 then return false elseif n == 3 then return 0.375\n"
	                     "  elseif n == 4 then return nil elseif n == 5 then return 'yes' else return 0/0 end end }", info, error));
	CHECK(run_one(state, 2, *frame, 0, out, error) && out.has && out.value == 1.f);
	CHECK(run_one(state, 2, *frame, 0, out, error) && out.has && out.value == 0.f);
	CHECK(run_one(state, 2, *frame, 0, out, error) && out.has && out.value == 0.375f);
	CHECK(run_one(state, 2, *frame, 0, out, error) && !out.has);
	CHECK(!run_one(state, 2, *frame, 0, out, error) && error.find("judge must return") != std::string::npos);
	CHECK(!run_one(state, 2, *frame, 0, out, error) && error.find("judge must return") != std::string::npos);

	// An error in a worker function comes back as text with file and line, and the state goes on working
	CHECK(load(state, 3, "return { kind = 'e', judge = function(o, t)\n  local x = nil\n  return x.field\nend }", info, error));
	CHECK(!run_one(state, 3, *frame, 0, out, error));
	CHECK(error.find("test.lua:3") != std::string::npos);
	CHECK(load(state, 0, enemy_file, info, error));
	same_as_expected(state, *frame);

	// The facts are read-only
	CHECK(load(state, 3, "return { kind = 'w', judge = function(o, t) o.health = 5 return true end }", info, error));
	CHECK(!run_one(state, 3, *frame, 0, out, error) && error.find("const") != std::string::npos);
	CHECK(load(state, 3, "return { kind = 'w', judge = function(o, t, pair) pair.dist = 5 return true end }", info, error));
	CHECK(!run_one(state, 3, *frame, 0, out, error));
	CHECK(frame->pairs[list_enemy][0].dist != 5.f);

	// Nothing but the six libraries; print goes to the log
	CHECK(load(state, 3, "return { kind = 's', judge = function()\n"
	                     "  print('hello', 7)\n"
	                     "  return io == nil and os == nil and require == nil and package == nil and debug == nil and dofile == nil\n"
	                     "    and loadfile == nil and loadstring == nil and load == nil\n"
	                     "    and math.floor(2.5) == 2 and string.format('%d', 3) == '3' and bit.band(6, 3) == 2 and #table.concat({'a', 'b'}) == 2\n"
	                     "    and ffi.sizeof('npc_row') > 0 and jit == nil\nend }", info, error));
	CHECK(run_one(state, 3, *frame, 0, out, error) && out.has && out.value == 1.f);
	CHECK(log_lines.size() == 1 && log_lines[0] == "hello\t7");

	// A function with memory, and forget
	CHECK(load(state, 4, "return { kind = 'm', stateful = true,\n"
	                     "  judge = function(o, t, pair, mem) mem[o.id] = (mem[o.id] or 0) + 1 return mem[o.id] end,\n"
	                     "  forget = function(mem, id) mem[id] = nil end }", info, error));
	CHECK(info.stateful);
	const uint16_t observer_id = frame->rows[frame->pairs[list_enemy][0].observer_slot].id;
	CHECK(run_one(state, 4, *frame, 0, out, error) && out.value == 1.f);
	CHECK(run_one(state, 4, *frame, 0, out, error) && out.value == 2.f);
	CHECK(state.forget(4, uint16_t(observer_id + 1), error));
	CHECK(run_one(state, 4, *frame, 0, out, error) && out.value == 3.f);
	CHECK(state.forget(4, observer_id, error));
	CHECK(run_one(state, 4, *frame, 0, out, error) && out.value == 1.f);
	CHECK(state.forget(0, 5, error)); // a kind without memory: nothing happens
	// a function without memory gets none
	CHECK(load(state, 5, "return { kind = 'n', judge = function(o, t, pair, mem) return mem == nil end }", info, error));
	CHECK(run_one(state, 5, *frame, 0, out, error) && out.value == 1.f);

	// Without the JIT a function that never returns is stopped, and the state survives
	{
		worker_state slow;
		CHECK(slow.create(false, 0, 1000000, &log_line, error));
		CHECK(load(slow, 0, "return { kind = 'loop', judge = function() while true do end end }", info, error));
		CHECK(!run_one(slow, 0, *frame, 0, out, error) && error.find("ran too long") != std::string::npos);
		CHECK(load(slow, 0, enemy_file, info, error));
		same_as_expected(slow, *frame);
	}

	// An error in a finalizer: it goes to the log once, and the state goes on working. The
	// collector runs in collect() and may also start while a call is being prepared.
	for (int jit = 1; jit >= 0; --jit)
	{
		log_lines.clear();
		worker_state careless;
		CHECK(careless.create(!!jit, 0, 0, &log_line, error));
		CHECK(load(careless, 1, "local function f() error('in a finalizer') end\n"
		                        "return { kind = 'gc', judge = function() ffi.gc(ffi.new('int[1]'), f) return true end }", info, error));
		CHECK(run_one(careless, 1, *frame, 0, out, error) && out.value == 1.f);
		for (int i = 0; i < 3; ++i)
			careless.collect(true);
		CHECK(log_lines.size() == 1 && log_lines[0].find("in a finalizer") != std::string::npos);
		for (int i = 0; i < 5000; ++i)
		{
			run_one(careless, 1, *frame, 0, out, error); // may fail: the collector also runs inside the judge
			if (i % 10 == 0)
				careless.collect(false);
		}
		CHECK(log_lines.size() == 1);
		CHECK(load(careless, 0, enemy_file, info, error));
		for (int i = 0; i < 6000; ++i)
			careless.collect(true); // a round ends at the first error: one finalizer each
		same_as_expected(careless, *frame);
		CHECK(!load(careless, 2, "error(5, 0)", info, error) && error == "5");
	}
	log_lines.clear();

	// The limits of all states together fit the 64 MB arena, whatever the console asks for
	for (int mb = 1; mb <= 48; ++mb)
		CHECK(state_limit_kb(mb, 65536) * (max_threads + shard_count) <= 65536 && state_limit_kb(mb, 65536) <= mb * 1024);
	CHECK(state_limit_kb(3, 65536) == 3 * 1024);

	// Two states know nothing of each other
	{
		worker_state a, b;
		CHECK(a.create(true, 0, 0, &log_line, error) && b.create(true, 0, 0, &log_line, error));
		const char* counter = "count = (count or 0) + 1\nreturn { kind = 'c', judge = function() count = count + 1 return count end }";
		CHECK(load(a, 0, counter, info, error) && load(b, 0, counter, info, error));
		CHECK(run_one(a, 0, *frame, 0, out, error) && out.value == 2.f);
		CHECK(run_one(a, 0, *frame, 0, out, error) && out.value == 3.f);
		CHECK(run_one(b, 0, *frame, 0, out, error) && out.value == 2.f);
	}

	// The pool with real states: every askable pair gets the expected answer
	{
		script_answers::board board;
		worker_state states[max_threads];
		worker_pool<worker_state> pool;
		for (int i = 0; i < max_threads; ++i)
		{
			CHECK(states[i].create(true, 128, 0, &log_line, error));
			CHECK(load(states[i], 0, enemy_file, info, error));
			pool.set_state(i, &states[i]);
		}
		pool.set_hooks(nullptr, &log_line);
		pool.kinds[0].used = true;
		pool.kinds[0].list = list_enemy;
		pool.kinds[0].refresh_ms = 100;
		pool.kinds[0].board = &board;
		const int threads = (argc > 2) ? atoi(argv[2]) : 1;
		pool.set_threads(threads);
		for (uint32_t n = 0; n < 50; ++n)
		{
			auto next = make_frame(1000 + n * 150, 200);
			pool.post(next, 1);
			CHECK(pool.wait_finished(20000));
			for (const pair_row& pair : next->pairs[list_enemy])
			{
				const npc_row& from = next->rows[pair.observer_slot];
				const npc_row& to = next->rows[pair.target_slot];
				script_answers::answer a;
				const int verdict = expected(from, to, pair, next->head.script[0]);
				const bool should = (pair.flags & pair_tests_passed) && verdict >= 0 && to.kind != kind_actor;
				CHECK(board.read(script_answers::make_key(from.id, to.id), 1, a) == should);
				CHECK(!should || (a.value == float(verdict) && a.time_ms == next->head.time_ms));
			}
		}
		CHECK(pool.kinds[0].errors.load() == 0);
		CHECK(pool.stop());
	}

	// A function with memory in the eight shards: whatever the number of threads, an observer's
	// memory is in one state, so every pair counts its frames without a gap; and it forgets
	{
		static const char* counting =
			"return { kind = 'count', stateful = true,\n"
			"  judge = function(o, t, pair, mem)\n"
			"    local mine = mem[o.id]\n"
			"    if not mine then mine = {} mem[o.id] = mine end\n"
			"    mine[t.id] = (mine[t.id] or 0) + 1\n"
			"    return mine[t.id]\n"
			"  end,\n"
			"  forget = function(mem, id)\n"
			"    mem[id] = nil\n"
			"    for _, mine in pairs(mem) do mine[id] = nil end\n"
			"  end }\n";
		script_answers::board board;
		worker_state own[max_threads], shards[shard_count];
		worker_pool<worker_state> pool;
		for (int i = 0; i < max_threads; ++i)
		{
			CHECK(own[i].create(true, 128, 0, &log_line, error));
			pool.set_state(i, &own[i]);
		}
		for (int i = 0; i < shard_count; ++i)
		{
			CHECK(shards[i].create(true, 128, 0, &log_line, error));
			CHECK(load(shards[i], 1, counting, info, error) && info.stateful);
			pool.set_shard_state(i, &shards[i]);
		}
		pool.set_hooks(nullptr, &log_line);
		pool.kinds[1].used = true;
		pool.kinds[1].list = list_enemy;
		pool.kinds[1].stateful = true;
		pool.kinds[1].board = &board;
		pool.memory_limit_kb.store(8 * 1024);
		pool.set_threads((argc > 2) ? atoi(argv[2]) : 1);
		auto check = [&](const npc_frame& now, uint16_t from_id, uint16_t to_id, float value)
		{
			const pair_row* pair = now.find_pair(list_enemy, from_id, now.row_of_id(from_id)->spawn_serial, to_id, now.row_of_id(to_id)->spawn_serial);
			script_answers::answer a;
			if (pair && (pair->flags & pair_tests_passed))
				CHECK(board.read(script_answers::make_key(from_id, to_id), 1, a) && a.value == value);
		};
		std::shared_ptr<npc_frame> last;
		for (uint32_t n = 1; n <= 40; ++n)
		{
			last = make_frame(1000 + n * 50, 100);
			pool.post(last, 1);
			CHECK(pool.wait_finished(20000));
		}
		for (uint16_t from = 1; from < 100; ++from)
			for (uint16_t to = 1; to < 100; ++to)
				if (from != to)
					check(*last, uint16_t(from * 3), uint16_t(to * 3), 40.f);
		// The last twenty objects leave and come back as new ones: their counts start again, the others go on
		pool.post(make_frame(4000, 80), 1);
		CHECK(pool.wait_finished(20000));
		last = make_frame(4050, 100);
		for (int i = 80; i < 100; ++i)
			last->rows[i].spawn_serial += 1000;
		pool.post(last, 1);
		CHECK(pool.wait_finished(20000));
		for (uint16_t from = 1; from < 100; ++from)
			for (uint16_t to = 1; to < 100; ++to)
				if (from != to)
					check(*last, uint16_t(from * 3), uint16_t(to * 3), (from >= 80 || to >= 80) ? 1.f : 42.f);
		CHECK(pool.kinds[1].errors.load() == 0 && !pool.kinds[1].off.load());
		CHECK(pool.stop());
	}

	// The example worker files load, and the base-game one gives the answers of the rules it copies
	if (argc > 1)
	{
		const std::string text = read_file(std::string(argv[1]) + "/examples/lua_workers/anomaly_enemy_range/gamedata/scripts_worker/enemy_range.lua");
		worker_state example;
		CHECK(example.create(true, 128, 0, &log_line, error));
		if (!example.load(0, "enemy_range.lua", text.data(), text.size(), info, error))
		{
			printf("%s\n", error.c_str());
			CHECK(false);
		}
		CHECK(info.name == "enemy_range" && !info.stateful && info.list == list_enemy && info.max_age_ms == 200);

		unsigned seed = 12345;
		auto random = [&seed](unsigned range) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % range; };
		for (int round = 0; round < 20000; ++round)
		{
			npc_frame one;
			npc_row o, t;
			memset(&o, 0, sizeof(o));
			memset(&t, 0, sizeof(t));
			o.id = 10; t.id = 20;
			o.kind = kind_stalker;
			t.kind = uint8_t(random(4) == 0 ? kind_actor : kind_stalker);
			o.script[0] = float(random(16)); t.script[0] = float(random(16));
			o.script_set = uint16_t(random(8) ? 1 : 0); t.script_set = uint16_t(random(8) ? 1 : 0);
			t.pos[0] = float(random(130)); t.pos[1] = float(random(80)) - 40.f; t.pos[2] = float(random(20));
			one.rows.push_back(o); one.rows.push_back(t);
			pair_row pair;
			memset(&pair, 0, sizeof(pair));
			pair.target_slot = 1;
			one.pairs[list_enemy].push_back(pair);
			const float hours = float(random(24)), rain = float(random(11)) / 10.f;
			const bool surge = random(4) == 0, escape = random(2) == 0, facts = random(10) != 0;
			one.head.script[0] = hours; one.head.script[1] = rain;
			one.head.script[2] = surge ? 1.f : 0.f; one.head.script[3] = escape ? 1.f : 0.f;
			one.head.script[15] = facts ? 1.f : 0.f;
			one.finish();

			// The block "Ignore by distance" of xr_combat_ignore.is_enemy, written out once more
			const int of = int(o.script[0]), tf = int(t.script[0]);
			const float dist = t.pos[0] * t.pos[0] + t.pos[1] * t.pos[1] + t.pos[2] * t.pos[2];
			const bool night = hours < 4 || hours > 19;
			bool in_range = true;
			if ((of & 1) && (tf & 2) && escape && dist >= 3600)
				in_range = false;
			else if (t.kind == kind_actor)
				in_range = !((night || rain >= 0.4f) && dist > 10000);
			else if (tf & 4)
				in_range = !(fabsf(t.pos[1]) > 30 || dist > 4900);
			else
				in_range = !(dist > 10000 || (dist > 5625 && (rain > 0 || night)) ||
				             (dist > 3600 && (surge || rain >= 0.5f || (of & 8) || (tf & 8))));

			CHECK(run_one(example, 0, one, 0, out, error));
			const bool known = facts && o.script_set && t.script_set;
			CHECK((out.has != 0) == known);
			CHECK(!known || out.value == (in_range ? 1.f : 0.f));
		}

		// Every other example file must at least load
		for (int i = 3; i < argc; ++i)
		{
			const std::string other = read_file(argv[i]);
			const std::string name = argv[i];
			if (name.size() > 7 && name.compare(name.size() - 7, 7, ".script") == 0)
			{
				// A script for the game's own state: it cannot run here, but it must be Lua
				lua_State* L = luaL_newstate();
				if (luaL_loadbuffer(L, other.data(), other.size(), argv[i]))
				{
					printf("%s\n", lua_tostring(L, -1));
					CHECK(false);
				}
				lua_close(L);
				continue;
			}
			worker_state state_for_it;
			CHECK(state_for_it.create(true, 128, 0, &log_line, error));
			if (!state_for_it.load(0, argv[i], other.data(), other.size(), info, error))
			{
				printf("%s\n", error.c_str());
				CHECK(false);
			}
		}
	}

	printf("script_workers lua: ok\n");
	return 0;
}
