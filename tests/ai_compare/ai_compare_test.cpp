// Checks src/xrGame/ai_compare_core.h: counters, tolerance, the line limit and
// the line format, with two made-up answer streams.
#include <limits>
#include "ai_compare_core.h"
#include <cstdlib>
#include <cstring>
#include <thread>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

using namespace ai_compare;

static record make(int kind, uint32_t time_ms, float old_value, float new_value, bool has_new, uint32_t age)
{
	record r;
	memset(&r, 0, sizeof(r));
	r.frame = time_ms / 16;
	r.time_ms = time_ms;
	r.kind = kind;
	r.observer_id = 100;
	r.target_id = 0;
	r.observer_section = "sim_default_bandit_2";
	r.target_section = "actor";
	r.old_value = old_value;
	r.new_value = new_value;
	r.has_new = has_new;
	r.age_ms = age;
	r.distance = 12.5f;
	r.relation = 1;
	r.flags = 3;
	r.generation = 7;
	return r;
}

int main()
{
	CHECK(same(kind_enemy, 1.f, 1.f) && same(kind_enemy, 0.f, 0.f) && !same(kind_enemy, 1.f, 0.f));
	CHECK(same(kind_relation, 1.f, 2.f)); // booleans: any non-zero is "yes"
	CHECK(same(kind_visible, 0.5f, 0.50004f) && !same(kind_visible, 0.5f, 0.5001f));
	CHECK(same(kind_visible, 0.f, 0.f) && !same(kind_visible, 0.f, 1e-6f));
	const float inf = std::numeric_limits<float>::infinity(); // the sight script divides by a time of 0
	CHECK(same(kind_visible, inf, inf) && !same(kind_visible, inf, 1.f) && !same(kind_visible, inf, -inf));
	CHECK(same_side(0.9f, 0.05f, 0.06f, 1.f) && !same_side(0.9f, 0.09f, 0.11f, 1.f));

	journal l;
	std::vector<std::string> lines;
	totals t;

	// Stream: 100 questions in one second; 20 misses, 70 equal, 10 different of which 4 with a fresh answer
	for (int i = 0; i < 100; ++i)
	{
		const bool has = i >= 20;
		const bool different = i >= 90;
		const uint32_t age = (i >= 96) ? 5 : 120;
		record r = make(kind_enemy, 5000 + i, 1.f, different ? 0.f : 1.f, has, age);
		l.add(r, same(kind_enemy, r.old_value, r.new_value), 16, 6);
	}
	l.read(kind_enemy, t);
	CHECK(t.asked == 100 && t.had_answer == 80 && t.misses == 20);
	CHECK(t.equal == 70 && t.different == 10 && t.different_fresh == 4);
	CHECK(t.dropped_lines == 4); // 10 differences, 6 lines allowed in that second
	l.take_lines(lines);
	CHECK(lines.size() == 6);
	CHECK(lines[0] == "318,5090,enemy,100,sim_default_bandit_2,0,actor,1,0,120,12.50,1,3,7");
	// Same number of fields as the header
	size_t commas_header = 0, commas_line = 0;
	for (const char* c = journal::header(); *c; ++c) commas_header += (*c == ',');
	for (char c : lines[0]) commas_line += (c == ',');
	CHECK(commas_header == commas_line);

	// The next second may write again; a script's own kind name is used
	record r = make(kind_script, 6000, 1.f, 0.f, true, 0);
	r.kind_name = "friend_in_fire";
	l.add(r, false, 16, 6);
	l.take_lines(lines);
	CHECK(lines.size() == 1 && lines[0].find(",friend_in_fire,") != std::string::npos);
	l.read(kind_script, t);
	CHECK(t.asked == 1 && t.different == 1 && t.different_fresh == 1);
	l.read(kind_relation, t);
	CHECK(t.asked == 0);

	char text[512];
	l.read(kind_enemy, t);
	journal::format(text, sizeof(text), kind_enemy, t);
	CHECK(strstr(text, "asked 100") && strstr(text, "different 10 (fresh answer: 4)") && strstr(text, "misses 20"));

	// A limit of zero writes nothing and counts everything
	l.reset();
	l.add(make(kind_relation, 7000, 1.f, 0.f, true, 0), false, 16, 0);
	l.take_lines(lines);
	l.read(kind_relation, t);
	CHECK(lines.empty() && t.different == 1 && t.dropped_lines == 1);

	// Several threads at once
	l.reset();
	std::vector<std::thread> threads;
	for (int n = 0; n < 4; ++n)
		threads.emplace_back([&l, n]
		{
			for (int i = 0; i < 5000; ++i)
				l.add(make(kind_enemy, 1000 * n + i % 900, 1.f, (i % 5) ? 1.f : 0.f, true, 0), (i % 5) != 0, 16, 50);
		});
	for (int i = 0; i < 50; ++i)
		l.take_lines(lines);
	for (auto& thread : threads)
		thread.join();
	l.read(kind_enemy, t);
	CHECK(t.asked == 20000 && t.equal == 16000 && t.different == 4000);

	printf("ai_compare: ok\n");
	return 0;
}
