// r__models_idle_levels: a small pool that takes its two decisions from the engine's own header
// (Layers/xrRender/models_idle.h) and is walked through level changes like CModelPool is:
// LevelBegin() when a level is loaded, a stamp whenever a base gets or loses an instance,
// GiveUpIdle() when the level is unloaded.
#include "../../src/Layers/xrRender/models_idle.h"
#include <cstdio>
#include <map>
#include <string>
#include <vector>

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

struct pool
{
	struct base { unsigned refs = 0, last_level = 0; bool keep = false; };
	std::map<std::string, base> bases;
	unsigned level = 0, idle_levels = 2, read = 0;
	std::string name;

	void load(const char* level_name)
	{
		level = models_idle::next_level(level, name.c_str(), level_name);
		name = level_name;
	}
	void take(const char* model) // Create()
	{
		if (!bases.count(model)) ++read;
		base& b = bases[model];
		b.refs++;
		b.last_level = level;
	}
	void give(const char* model) // Discard() of an instance, the base stays
	{
		base& b = bases[model];
		b.refs--;
		b.last_level = level;
	}
	void use(const char* model) { take(model); give(model); }
	unsigned unload() // GiveUpIdle()
	{
		unsigned gone = 0;
		for (auto it = bases.begin(); it != bases.end();)
		{
			const base& b = it->second;
			if (models_idle::give_up(b.refs, b.keep, b.last_level, level, idle_levels)) { it = bases.erase(it); ++gone; }
			else ++it;
		}
		return gone;
	}
	bool has(const char* model) const { return bases.count(model) != 0; }
};

int main()
{
	// the number of the level
	CHECK(models_idle::next_level(0, "", "l01_escape") == 1); // the first level
	CHECK(models_idle::next_level(0, nullptr, "l01_escape") == 1);
	CHECK(models_idle::next_level(3, "l01_escape", "l01_escape") == 3); // a save of the same level
	CHECK(models_idle::next_level(3, "l01_escape", "l02_garbage") == 4);
	CHECK(models_idle::next_level(3, "l01", "l01_escape") == 4); // one name begins with the other
	CHECK(models_idle::next_level(3, "l01_escape", "l01") == 4);
	CHECK(models_idle::next_level(3, "l01_escape", "") == 4); // no name: counted, never the other way

	// what never goes
	CHECK(!models_idle::give_up(1, false, 0, 100, 2)); // has an instance
	CHECK(!models_idle::give_up(0, true, 0, 100, 2)); // prefetched
	CHECK(!models_idle::give_up(0, false, 0, 100, 0)); // setting 0
	CHECK(!models_idle::give_up(0, false, 5, 4, 2)); // a number from the future: keep
	CHECK(models_idle::give_up(0, false, 0, 2, 2));
	CHECK(!models_idle::give_up(0, false, 1, 2, 2));
	CHECK(models_idle::give_up(0, false, 1, 2, 1));

	{
		// A, B, C: a model that only A used stays through B and goes when C ends
		pool p;
		p.load("a"); p.use("only_a"); p.use("everywhere"); p.take("in_hand"); p.use("prefetched"); p.bases["prefetched"].keep = true;
		CHECK(p.unload() == 0);
		p.load("b"); p.use("only_b"); p.use("everywhere");
		CHECK(p.unload() == 0);
		p.load("c"); p.use("everywhere");
		CHECK(p.unload() == 1);
		CHECK(!p.has("only_a") && p.has("only_b") && p.has("everywhere") && p.has("in_hand") && p.has("prefetched"));
		// back in A: it is read once more, like the first time
		p.load("a"); const unsigned read = p.read; p.use("only_a");
		CHECK(p.read == read + 1);
		CHECK(p.unload() == 1 && !p.has("only_b") && p.has("only_a"));
		// what was held for four levels and is let go now has just been used: it stays two more
		p.give("in_hand");
		p.load("b"); CHECK(p.unload() == 1 && !p.has("everywhere")); // last used in C, two levels ago
		p.load("c"); CHECK(p.unload() == 2 && !p.has("in_hand") && !p.has("only_a"));
		CHECK(p.has("prefetched") && p.bases.size() == 1);
	}
	{
		// to and fro between two levels: nothing is ever read twice
		pool p;
		for (int i = 0; i < 10; ++i)
		{
			p.load(i & 1 ? "b" : "a"); p.use(i & 1 ? "only_b" : "only_a");
			CHECK(p.unload() == 0);
		}
		CHECK(p.read == 2);
	}
	{
		// loading saves of one level again and again is one level
		pool p;
		p.load("a"); p.use("only_a"); p.unload();
		p.load("b");
		for (int i = 0; i < 10; ++i) { CHECK(p.unload() == 0); p.load("b"); }
		CHECK(p.has("only_a") && p.level == 2);
	}
	{
		// 0: as before, and switched on later it starts from what it finds
		pool p; p.idle_levels = 0;
		const char* levels[] = {"a", "b", "c", "d", "e"};
		p.load("a"); p.use("only_a"); p.unload();
		for (const char* l : levels) { p.load(l); CHECK(p.unload() == 0); }
		p.idle_levels = 2;
		CHECK(p.unload() == 1);
	}
	{
		// 1: only the level that ends counts
		pool p; p.idle_levels = 1;
		p.load("a"); p.use("only_a"); CHECK(p.unload() == 0);
		p.load("b"); CHECK(p.unload() == 1);
	}

	if (failed) { printf("models_idle: %d failed\n", failed); return 1; }
	printf("models_idle: passed\n");
	return 0;
}
