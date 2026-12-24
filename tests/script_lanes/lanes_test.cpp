// Script lanes without the game: the same questions asked one by one on one thread, with the
// writes put into the "scripts' tables" after every answer, and asked by 1, 2, 3, 4, 6 and 8
// threads in read-only phases. Values, hits and tables must be equal to the last bit, and equal to
// the same rules written in C++ ("the original script").
#include "script_workers_lanes_core.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

using namespace script_lanes;

static int failures = 0;
#define CHECK(condition) \
	do { if (!(condition)) { ++failures; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); } } while (0)

static std::string read_file(const std::string& path)
{
	std::ifstream file(path.c_str(), std::ios::binary);
	std::stringstream text;
	text << file.rdbuf();
	return text.str();
}

static std::atomic<int> log_lines(0);
static void log_line(const char* text)
{
	log_lines.fetch_add(1);
	if (std::getenv("VERBOSE"))
		std::printf("    %s\n", text);
}

static std::atomic<int> scope_depth(0);
static void scope(int enter)
{
	scope_depth.fetch_add(enter ? 1 : -1);
}

// ---- the world the accessors read ----

struct world
{
	uint32_t frame;
};

static uint32_t mix(uint32_t a, uint32_t b, uint32_t c)
{
	uint32_t h = a * 2654435761u ^ (b + 0x9e3779b9u) * 2246822519u ^ (c + 77u) * 3266489917u;
	h ^= h >> 15;
	h *= 2654435761u;
	h ^= h >> 13;
	return h;
}

static bool world_see(const world& w, uint32_t o, uint32_t t)
{
	return mix(o, t, w.frame / 3) % 3 != 0;
}

static double world_memory_time(const world& w, uint32_t o, uint32_t t)
{
	return double(w.frame * 16) - double(mix(o, t, 5) % 4000);
}

static int accessor_see(lua_State* L)
{
	const call* c = current_call(L);
	lua_pushboolean(L, world_see(*static_cast<const world*>(c->user), c->observer, c->target));
	return 1;
}

static int accessor_time(lua_State* L)
{
	const call* c = current_call(L);
	lua_pushnumber(L, double(static_cast<const world*>(c->user)->frame * 16));
	return 1;
}

static int accessor_memory_time(lua_State* L)
{
	const call* c = current_call(L);
	lua_pushnumber(L, world_memory_time(*static_cast<const world*>(c->user), c->observer, c->target));
	return 1;
}

static const luaL_Reg accessors[] = {
	{"see", &accessor_see}, {"time", &accessor_time}, {"memory_time", &accessor_memory_time}, {nullptr, nullptr}
};

// ---- the scripts' side: their tables, and the original function ----

struct scripts
{
	std::map<uint32_t, double> fact; // per object
	double frame_k;
	std::map<uint32_t, double> seen; // register 1
	std::map<uint32_t, bool> marked; // register 2, written by "other scripts"
	double actor_marked; // register 2, key 0... kept apart: register 2 key 0 is never an object
	scripts() : frame_k(1.0), actor_marked(0.0)
	{
	}
};

static double original(scripts& s, const world& w, uint32_t o, uint32_t t, double a, double b)
{
	double v = (a * s.frame_k + s.fact[o]) / (b + s.fact[t] + 1);
	if (t % 5 == 0)
		return v + s.actor_marked;
	const auto seen = s.seen.find(o);
	const bool seen_t = seen != s.seen.end() && seen->second == double(t);
	if (world_see(w, o, t))
	{
		if (!seen_t)
			s.seen[o] = double(t);
	}
	else if (seen_t)
	{
		const double age = double(w.frame * 16) - world_memory_time(w, o, t) + 1;
		v = v + 7.5 / (age * age);
	}
	s.actor_marked = s.marked.count(o) ? 50000.0 : 0.0;
	return v + std::sqrt(a);
}

struct question
{
	uint32_t o, t;
	double a, b;
};

struct result
{
	std::vector<double> values;
	std::vector<char> hits;
	std::map<uint32_t, double> seen;
	double actor_marked;
	uint64_t hit_count;

	bool same_outcome(const result& other) const
	{
		return values.size() == other.values.size() &&
			!std::memcmp(values.data(), other.values.data(), values.size() * sizeof(double)) && seen == other.seen &&
			actor_marked == other.actor_marked;
	}
};

static const uint32_t objects = 60;
static const uint32_t frames = 40;

static void questions_of(uint32_t frame, std::vector<question>& list, std::vector<size_t>& row_start)
{
	list.clear();
	row_start.clear();
	for (uint32_t o = 1; o <= objects; ++o)
	{
		if (mix(o, frame, 1) % 4 == 0)
			continue; // not every NPC updates in every frame
		row_start.push_back(list.size());
		const uint32_t count = 1 + mix(o, frame, 2) % 9;
		for (uint32_t i = 0; i < count; ++i)
		{
			question q;
			q.o = o;
			q.t = 1 + mix(o, frame, 10 + i) % objects;
			q.a = double(mix(o, q.t, frame) % 1000) / 7.0;
			q.b = double(mix(q.t, o, frame + 1) % 1000) / 13.0;
			list.push_back(q);
		}
	}
	row_start.push_back(list.size());
}

static void put(scripts& s, const write& w)
{
	if (w.reg == 1)
	{
		if (w.has)
			s.seen[w.key] = w.value;
		else
			s.seen.erase(w.key);
	}
	else if (w.reg == 2 && w.key == 0)
		s.actor_marked = w.has ? w.value : 0.0;
	else
		CHECK(!"a write nobody knows");
}

// The add-on's sync, once a frame: facts of the objects the lanes asked for, the frame's numbers,
// and the tables the lanes read
static void sync(lanes& all, scripts& s, std::map<uint32_t, bool>& published, std::map<uint32_t, double>& seen_shadow, uint32_t frame)
{
	all.take_wanted([&](uint32_t id) {
		if (!published[id])
		{
			published[id] = true;
			all.set_fact(id, 0, true, s.fact[id]);
		}
	});
	s.frame_k = 1.0 + double(frame % 5) / 4.0;
	all.set_frame(0, true, s.frame_k);
	// Other scripts mark an NPC now and then
	if (frame % 7 == 3)
		s.marked[1 + frame % objects] = true;
	all.begin_sync();
	for (uint32_t o = 1; o <= objects; ++o)
	{
		const auto seen = s.seen.find(o);
		const double now = seen != s.seen.end() ? seen->second : -1.0;
		const auto old = seen_shadow.find(o);
		if (old == seen_shadow.end() || old->second != now)
		{
			seen_shadow[o] = now;
			all.set_reg(1, o, now >= 0.0, now);
		}
		all.set_reg(2, o, s.marked.count(o) != 0, 1.0);
	}
	all.set_reg(2, 0, true, s.actor_marked);
}

// threads 0: every question asked, committed and flushed by itself, as the game thread does between
// two script calls. Otherwise all questions of a frame asked by that many threads, row by row, then
// committed in the old order.
static result run(const std::string& sample, int threads, bool with_keeper)
{
	lanes all;
	std::string error;
	CHECK(all.create(threads ? threads + 1 : 1, accessors, &scope, &log_line, 0, error));
	const int kind = all.load("sample.lua", sample.data(), sample.size(), error);
	CHECK(kind >= 0);
	if (kind < 0)
		std::printf("    %s\n", error.c_str());
	all.set_kind_on(kind, true);
	if (with_keeper)
		all.start_keeper();

	scripts s;
	for (uint32_t id = 1; id <= objects; ++id)
		s.fact[id] = double(mix(id, 3, 4) % 100) / 3.0;
	std::map<uint32_t, bool> published;
	std::map<uint32_t, double> seen_shadow;
	result r;
	r.hit_count = 0;
	std::vector<question> list;
	std::vector<size_t> row_start;
	world w;

	for (uint32_t frame = 0; frame < frames; ++frame)
	{
		w.frame = frame;
		sync(all, s, published, seen_shadow, frame);
		all.tick();
		questions_of(frame, list, row_start);
		const size_t first = r.values.size();
		r.values.resize(first + list.size());
		r.hits.resize(first + list.size());
		const auto flush = [&]() {
			all.flush([&](const write& wr) {
				put(s, wr);
				if (wr.reg == 1)
					seen_shadow[wr.key] = wr.has ? wr.value : -1.0;
			});
		};

		if (!threads)
		{
			for (size_t i = 0; i < list.size(); ++i)
			{
				const question& q = list[i];
				const double arguments[2] = {q.a, q.b};
				answer a;
				if (all.ask(kind, q.o, q.t, arguments, 2, &w, a) && all.commit(a))
					r.values[first + i] = a.value;
				else
				{
					flush();
					all.missed(kind, q.o);
					r.values[first + i] = original(s, w, q.o, q.t, q.a, q.b);
				}
				r.hits[first + i] = a.hit;
				// The next script call may come at any time; here: after every question
				if (all.pending())
					flush();
			}
		}
		else
		{
			std::vector<answer> answers(list.size());
			std::atomic<size_t> next(0);
			const auto work = [&]() {
				job row;
				for (;;)
				{
					const size_t index = next.fetch_add(1);
					if (index + 1 >= row_start.size())
						return;
					row.writes.clear();
					bool broken = false;
					for (size_t i = row_start[index]; i < row_start[index + 1]; ++i)
					{
						const question& q = list[i];
						const double arguments[2] = {q.a, q.b};
						// After a question the original has to answer, the row's later ones are its as well:
						// they would not see what it writes
						if (broken || !all.ask(kind, q.o, q.t, arguments, 2, &w, answers[i], &row))
						{
							answers[i].hit = false;
							broken = true;
						}
					}
				}
			};
			std::vector<std::thread> pool;
			for (int t = 1; t < threads; ++t)
				pool.emplace_back(work);
			work();
			for (std::thread& t : pool)
				t.join();

			for (size_t i = 0; i < list.size(); ++i)
			{
				const question& q = list[i];
				if (answers[i].hit && all.commit(answers[i]))
					r.values[first + i] = answers[i].value;
				else
				{
					flush();
					all.missed(kind, q.o);
					r.values[first + i] = original(s, w, q.o, q.t, q.a, q.b);
				}
				r.hits[first + i] = answers[i].hit;
			}
			flush();
		}
	}
	for (char hit : r.hits)
		r.hit_count += hit ? 1 : 0;
	r.seen = s.seen;
	r.actor_marked = s.actor_marked;
	uint64_t asked, hit, no_answer, off;
	all.totals(kind, asked, hit, no_answer, off);
	CHECK(hit == r.hit_count + all.refused(kind));
	CHECK(all.refused(kind) > 0 || threads == 0);
	CHECK(asked == hit + no_answer + off);
	return r;
}

static result run_original()
{
	scripts s;
	for (uint32_t id = 1; id <= objects; ++id)
		s.fact[id] = double(mix(id, 3, 4) % 100) / 3.0;
	result r;
	r.hit_count = 0;
	std::vector<question> list;
	std::vector<size_t> row_start;
	world w;
	for (uint32_t frame = 0; frame < frames; ++frame)
	{
		w.frame = frame;
		s.frame_k = 1.0 + double(frame % 5) / 4.0;
		if (frame % 7 == 3)
			s.marked[1 + frame % objects] = true;
		questions_of(frame, list, row_start);
		for (const question& q : list)
			r.values.push_back(original(s, w, q.o, q.t, q.a, q.b));
	}
	r.seen = s.seen;
	r.actor_marked = s.actor_marked;
	return r;
}

// ---- kinds that go wrong ----

static int load_other(lanes& all, const std::string& others, int which, std::string& error)
{
	all.set_frame(63, true, which);
	const int kind = all.load("others.lua", others.data(), others.size(), error);
	if (kind >= 0)
		all.set_kind_on(kind, true);
	return kind;
}

static void test_others(const std::string& others, const std::string& sample)
{
	lanes all;
	std::string error;
	CHECK(all.create(4, accessors, &scope, &log_line, 0, error));
	world w = {0};
	answer a;

	// Not a table, and not Lua
	CHECK(load_other(all, others, 0, error) < 0);
	CHECK(all.load("broken.lua", "this is not lua", 15, error) < 0);
	// The same kind twice
	CHECK(all.load("sample.lua", sample.data(), sample.size(), error) >= 0);
	CHECK(all.load("sample.lua", sample.data(), sample.size(), error) < 0);
	// A kind that is loaded but not switched on by the scripts gives no answer
	CHECK(!all.ask(all.find("sample"), 1, 2, nullptr, 0, &w, a));

	// An error switches the kind off, with one line in the log
	const int raises = load_other(all, others, 1, error);
	CHECK(raises >= 0);
	CHECK(all.ask(raises, 1, 2, nullptr, 0, &w, a) && a.value == 3.0);
	const int lines = log_lines.load();
	CHECK(!all.ask(raises, 1, 7, nullptr, 0, &w, a));
	CHECK(log_lines.load() == lines + 1);
	CHECK(!all.ask(raises, 1, 2, nullptr, 0, &w, a));
	CHECK(!all.kind_ready(raises));

	// A function that never returns is stopped
	const int endless = load_other(all, others, 2, error);
	CHECK(endless >= 0);
	CHECK(all.ask(endless, 1, 2, nullptr, 0, &w, a) && a.value == 0.0);
	CHECK(!all.ask(endless, 1, 7, nullptr, 0, &w, a));
	CHECK(!all.kind_ready(endless));

	// More writes than an answer holds: no answer, and nothing of it is kept
	const int greedy = load_other(all, others, 4, error);
	CHECK(greedy >= 0);
	job row;
	CHECK(!all.ask(greedy, 1, 2, nullptr, 0, &w, a, &row));
	CHECK(a.count == 0 && row.writes.empty());
	CHECK(all.kind_ready(greedy));

	// A text, read again when it changes
	all.set_blob(2, "{ 10, 20, 30 }", 14);
	const int blob = load_other(all, others, 5, error);
	CHECK(blob >= 0);
	CHECK(all.ask(blob, 1, 2, nullptr, 0, &w, a) && a.value == 20.0);
	all.set_blob(2, "{ 11, 21, 31 }", 14);
	CHECK(all.ask(blob, 1, 3, nullptr, 0, &w, a) && a.value == 31.0);

	// Garbage is collected by the keeper while the askers go on, and stays bounded
	const int garbage = load_other(all, others, 3, error);
	CHECK(garbage >= 0);
	all.start_keeper();
	int highest = 0;
	const auto ask_many = [&](int count) {
		answer mine;
		for (int i = 0; i < count; ++i)
			CHECK(all.ask(garbage, 1, uint32_t(i), nullptr, 0, &w, mine) && mine.value == 200.0);
	};
	for (int round = 0; round < 60; ++round)
	{
		std::thread second(ask_many, 40);
		ask_many(40);
		second.join();
		all.tick();
		if (all.memory_kb() > highest)
			highest = all.memory_kb();
		if (round % 8 == 7)
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	for (int i = 0; i < 200 && !all.keeper_runs(); ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	CHECK(all.keeper_runs() > 0);
	// 4800 calls of about 30 KB each would be 140 MB without a collection
	CHECK(highest < 40 * 1024);
	std::printf("  garbage kind: keeper ran %llu times, lanes held at most %d KB\n", (unsigned long long)all.keeper_runs(), highest);

	// A memory limit switches everything off
	all.close();
	lanes small;
	CHECK(small.create(1, accessors, &scope, &log_line, 8, error)); // less than an empty state needs
	const int again = load_other(small, others, 3, error);
	CHECK(again >= 0);
	for (int i = 0; i < 20; ++i)
		small.ask(again, 1, 2, nullptr, 0, &w, a);
	small.collect_idle();
	CHECK(!small.kind_ready(again));
	CHECK(!small.ask(again, 1, 2, nullptr, 0, &w, a));
}

int main(int argc, char** argv)
{
	const std::string folder = argc > 1 ? argv[1] : ".";
	const std::string sample = read_file(folder + "/sample.lua");
	const std::string others = read_file(folder + "/others.lua");
	CHECK(!sample.empty() && !others.empty());

	const result truth = run_original();
	const result serial = run(sample, 0, false);
	CHECK(serial.same_outcome(truth));
	std::printf("  %zu questions, one by one: %llu answered by a lane (%.1f%%), all equal to the original: %s\n", serial.values.size(),
	            (unsigned long long)serial.hit_count, 100.0 * double(serial.hit_count) / double(serial.values.size()),
	            serial.same_outcome(truth) ? "yes" : "NO");
	CHECK(serial.hit_count * 10 > serial.values.size() * 8);

	static const int counts[] = {1, 2, 3, 4, 6, 8};
	result first;
	for (int count : counts)
	{
		const result r = run(sample, count, count >= 4);
		CHECK(r.same_outcome(truth));
		if (count == 1)
			first = r;
		// Which questions a lane answers does not depend on the number of threads either
		CHECK(r.hits == first.hits);
		std::printf("  %d thread%s in phases: %llu answered by a lane, equal to the original: %s, same questions answered as with 1 thread: %s\n",
		            count, count > 1 ? "s" : "", (unsigned long long)r.hit_count, r.same_outcome(truth) ? "yes" : "NO",
		            r.hits == first.hits ? "yes" : "NO");
	}

	test_others(others, sample);
	CHECK(scope_depth.load() == 0);

	if (failures)
	{
		std::printf("script lanes: %d FAILED\n", failures);
		return 1;
	}
	std::printf("script lanes: ok\n");
	return 0;
}
