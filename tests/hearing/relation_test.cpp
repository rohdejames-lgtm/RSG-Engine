// RELATION_REGISTRY::GetStoredGoodwill (real code) against the sum of the two searches it stands for.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <shared_mutex>
#include <thread>
#include <vector>
#include "wide_id.h"
#include "relation_cache.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)

typedef uint32_t u32;
typedef int CHARACTER_GOODWILL; typedef int CHARACTER_COMMUNITY_INDEX;
#define NEUTRAL_GOODWILL CHARACTER_GOODWILL(0)
#define ACTIONS_POINTS_SECT ""
struct Ivector2 { int x, y; };
struct ini { Ivector2 r_ivector2(const char*, const char*) { return {-3000, 3000}; } } the_ini, *pSettings = &the_ini;
inline void clamp(int& v, int a, int b) { v = v < a ? a : v > b ? b : v; }

struct SRelation
{
	int goodwill = NEUTRAL_GOODWILL;
	int Goodwill() const { return goodwill; }
	void SetGoodwill(int value) { goodwill = value; }
};
typedef std::map<xr_object_id, SRelation> PERSONAL_RELATION_MAP;
typedef std::map<int, SRelation> COMMUNITY_RELATION_MAP;
struct RELATION_DATA
{
	PERSONAL_RELATION_MAP personal;
	COMMUNITY_RELATION_MAP communities;
	void clear() { personal.clear(); communities.clear(); }
};
struct registry_type
{
	std::map<xr_object_id, RELATION_DATA> data;
	RELATION_DATA& objects(xr_object_id id) { return data[id]; }
	const RELATION_DATA* objects_ptr(xr_object_id id) { auto it = data.find(id); return it == data.end() ? nullptr : &it->second; }
};
struct wrapper { registry_type r; registry_type& registry() { return r; } };

// ForceSetGoodwill asks the server's objects
struct CSE_ALifeTraderAbstract { int community; int Community() const { return community; } };
struct server
{
	std::map<xr_object_id, CSE_ALifeTraderAbstract> all;
	server& alife() { return *this; }
	server& objects() { return *this; }
	server& script_engine() { return *this; }
	CSE_ALifeTraderAbstract* object(xr_object_id id) { auto it = all.find(id); return it == all.end() ? nullptr : &it->second; }
	void script_log(int, const char*) {}
} the_server;
server& ai() { return the_server; }
namespace ScriptStorage { enum { eLuaMessageTypeError }; }
template <typename T> T smart_cast(T p) { return p; }

static u32 frame_changes;
namespace npc_frame_space { void relation_changed() { __atomic_fetch_add(&frame_changes, 1, __ATOMIC_RELAXED); } }

struct RELATION_REGISTRY
{
	static wrapper w;
	static wrapper& relation_registry() { return w; }
	void ClearRelations(xr_object_id);
	CHARACTER_GOODWILL GetGoodwill(xr_object_id, xr_object_id) const;
	void SetGoodwill(xr_object_id, xr_object_id, int);
	void ForceSetGoodwill(xr_object_id, xr_object_id, int);
	void ChangeGoodwill(xr_object_id, xr_object_id, int);
	CHARACTER_GOODWILL GetCommunityGoodwill(int, xr_object_id) const;
	CHARACTER_GOODWILL GetStoredGoodwill(xr_object_id, int, xr_object_id) const;
	void SetCommunityGoodwill(int, xr_object_id, int);
	void ChangeCommunityGoodwill(int, xr_object_id, int);
	int GetCommunityRelation(int a, int b) const { return a * 7 - b * 5; }
};
wrapper RELATION_REGISTRY::w;
#include "registry_part.h"

static RELATION_REGISTRY R;

static void sequences(int steps)
{
	std::mt19937 random(7);
	// Ids that share places in the table as well as neighbours
	std::vector<xr_object_id> ids;
	for (int i = 0; i < 40; ++i) ids.push_back(xr_object_id(i));
	for (int i = 0; i < 40; ++i) ids.push_back(xr_object_id(random() & 0xffff));
	// The same ones with more than 16 bits: they differ only in what used to be cut off
	for (int i = 0; i < 40; ++i) ids.push_back(xr_object_id(ids[i * 2] + ((1 + i % 15) << 16)));
	ids.push_back(xr_wide_id_max); ids.push_back(xr_wide_id_max - 65536); ids.push_back(65536);
	ids.push_back(65535); ids.push_back(65534); ids.push_back(0);
	for (size_t i = 0; i < ids.size(); i += 2) the_server.all[ids[i]] = {int(i % 9)};
	auto id = [&] { return ids[random() % ids.size()]; };
	auto community = [&] { return int(random() % 10) - 1; };
	auto goodwill = [&] { return int(random() % 7001) - 3500; };
	size_t asked = 0, unchanged = 0;
	u32 state = relation_cache::changes();
	for (int step = 0; step < steps; ++step)
	{
		const u32 dice = random() % 1000;
		if (dice < 4) R.SetGoodwill(id(), id(), goodwill());
		else if (dice < 6) R.SetGoodwill(id(), id(), 0);
		else if (dice < 8) R.ChangeGoodwill(id(), id(), goodwill() / 10);
		else if (dice < 10) R.ForceSetGoodwill(id(), id(), goodwill());
		else if (dice < 13) R.SetCommunityGoodwill(community(), id(), goodwill());
		else if (dice < 15) R.ChangeCommunityGoodwill(community(), id(), goodwill() / 10);
		else if (dice < 16) R.ClearRelations(id());
		else if (dice < 17 && random() % 20 == 0)
		{
			// a game is loaded: what CALifeRegistryContainer::load and set_alife do
			RELATION_REGISTRY::w.r.data.clear();
			for (int i = 0; i < 30; ++i) RELATION_REGISTRY::w.r.data[id()].personal[id()].SetGoodwill(goodwill());
			relation_cache::changed();
		}
		else
		{
			const xr_object_id from = id(), to = id();
			const int c = community();
			for (int again = 0; again < 2; ++again, ++asked)
				CHECK(R.GetStoredGoodwill(from, c, to) == R.GetGoodwill(from, to) + R.GetCommunityGoodwill(c, to));
			unchanged += relation_cache::changes() == state;
			state = relation_cache::changes();
		}
	}
	printf("relation: %zu answers equal\n", asked);
}

// Low ids and such that differ from them only above the 16th bit
static xr_object_id high_id(u32 low, u32 dice) { return xr_object_id(low + ((dice % 3) * 7 << 16)); }

static void table_alone()
{
	static relation_cache::table table;
	std::mt19937 random(3);
	int goodwill = 5;
	CHECK(!table.find(1, 0, 0, 0, goodwill) && !table.find(1, 0, 0, -1, goodwill));
	std::map<std::tuple<u32, u32, u32>, std::pair<int, int>> last;
	size_t found = 0;
	for (int i = 0; i < 400000; ++i)
	{
		const u32 state = 1 + i / 100000;
		const xr_object_id from = high_id(random() % 50 + 1000, random()), to = high_id(random() % 50 * 3, random());
		const int community = int(random() % 3) - 1;
		int answer;
		const auto it = last.find({state, from.value(), to.value()});
		if (table.find(state, from, to, community, answer))
		{
			++found;
			CHECK(it != last.end() && it->second.first == community && it->second.second == answer);
		}
		else
		{
			answer = int(random());
			table.store(state, from, to, community, answer);
			last[{state, from.value(), to.value()}] = {community, answer};
		}
	}
	CHECK(found > 5000);
}

// An entry is found by its own pair only, whatever else has the same place in the table
static void pairs_apart()
{
	static relation_cache::table table;
	std::mt19937 random(4);
	int answer;
	for (int i = 0; i < 300000; ++i)
	{
		const u32 from = random() & xr_wide_id_max, to = random() & xr_wide_id_max, state = random() | 1;
		table.store(state, from, to, 3, i);
		CHECK(table.find(state, from, to, 3, answer) && answer == i);
		CHECK(!table.find(state + 1, from, to, 3, answer) && !table.find(state, from, to, 4, answer));
		for (u32 high = 0; high < 16; ++high)
		{
			const u32 other_from = (from & 0xffff) | (high << 16), other_to = (to & 0xffff) | (high << 16);
			CHECK(other_from == from || !table.find(state, other_from, to, 3, answer));
			CHECK(other_to == to || !table.find(state, from, other_to, 3, answer));
			// The "from" that has this very place together with another "to"
			const u32 moved = ((from + ((to * 2654435769u) >> 16) - ((other_to * 2654435769u) >> 16)) & 0xffff);
			for (u32 h = 0; h < 16; ++h)
				CHECK(other_to == to || !table.find(state, moved | (h << 16), other_to, 3, answer));
		}
	}
	// One "to", every "from" there can be: nobody else is taken for the one that was stored
	for (const u32 to : {0u, 70000u, xr_wide_id_max})
	{
		table.store(9, 777777, to, 1, 42);
		for (u32 from = 0; from <= xr_wide_id_max; ++from)
			CHECK(table.find(9, from, to, 1, answer) == (from == 777777));
	}

	// Halves of two entries of one place
	static_assert(sizeof(relation_cache::table) == sizeof(relation_cache::entry) * relation_cache::entries_count);
	relation_cache::entry* const entries = reinterpret_cast<relation_cache::entry*>(&table);
	for (int i = 0; i < 300000; ++i)
	{
		const u32 low = random() & 0xffff, to = random() & xr_wide_id_max, state = random() % 100 + 1;
		const u32 from[2] = {low | (u32(random() % 16) << 16), low | (u32(random() % 16) << 16)};
		const u32 place = (((to * 2654435769u) >> 16) + low) & 0xffff;
		const int goodwill = int(random() % 6001) - 3000;
		table.store(state, from[0], to, 1, goodwill);
		const uint64_t first = entries[place].mixed.load();
		table.store(state, from[1], to, 1, goodwill + 1 + int(random() % 5));
		CHECK(entries[place].mixed.load() != first);
		entries[place].mixed.store(first);
		for (u32 high = 0; high < 16; ++high) CHECK(!table.find(state, low | (high << 16), to, 1, answer));
	}
}

// Threads that write and read entries of the same few places: what is found belongs to the pair that was asked for
static void threads_one_place()
{
	static relation_cache::table table;
	std::atomic<u32> found{0};
	std::vector<std::thread> all;
	for (int t = 0; t < 3; ++t)
		all.emplace_back([&found, t]
		{
			std::mt19937 random(t + 50);
			u32 mine = 0;
			for (int i = 0; i < 300000; ++i)
			{
				const u32 from = random() % 2 + ((random() % 16) << 16), to = 70000, state = 1 + i / 30000;
				const int right = int((from * 2654435761u) ^ (state * 77777u));
				int answer;
				if (table.find(state, from, to, int(from >> 16), answer)) { ++mine; CHECK(answer == right); }
				else table.store(state, from, to, int(from >> 16), right);
			}
			found += mine;
		});
	for (std::thread& t : all) t.join();
	CHECK(found > 1000);
}

// A writer raises the goodwill of each pair step by step; an answer may never be older than what was finished before
// the question. The registry itself is locked here, the cache is not.
static void threads()
{
	enum { people = 24 };
	static std::shared_mutex lock;
	static std::atomic<int> finished[people][people];
	const auto id = [](u32 n) { return xr_object_id(n % 8 + (n / 8 * 7 << 16)); }; // three share the lower half
	RELATION_REGISTRY::w.r.data.clear();
	relation_cache::changed();
	std::atomic<bool> stop{false};
	std::vector<std::thread> readers;
	for (int t = 0; t < 3; ++t)
		readers.emplace_back([&stop, id, t]
		{
			std::mt19937 random(t);
			while (!stop)
			{
				const u32 a = random() % people, b = random() % people;
				const xr_object_id from = id(a), to = id(b);
				const int least = finished[a][b].load();
				// GetStoredGoodwill with a lock around the search only
				const u32 state = relation_cache::changes();
				int goodwill;
				if (!s_relation_cache.find(state, from, to, 1, goodwill))
				{
					{
						std::shared_lock<std::shared_mutex> guard(lock);
						goodwill = R.GetGoodwill(from, to) + R.GetCommunityGoodwill(1, to);
					}
					std::this_thread::yield();
					s_relation_cache.store(state, from, to, 1, goodwill);
				}
				CHECK(goodwill >= least && goodwill <= 3000);
			}
		});
	std::mt19937 random(99);
	for (int i = 0; i < 20000; ++i)
	{
		const u32 a = random() % people, b = random() % people;
		const xr_object_id from = id(a), to = id(b);
		const int next = finished[a][b] + 1;
		{
			std::unique_lock<std::shared_mutex> guard(lock);
			R.SetGoodwill(from, to, next);
		}
		finished[a][b] = next;
	}
	stop = true;
	for (std::thread& t : readers) t.join();
	printf("relation: threads ok\n");
}

static void time()
{
	std::mt19937 random(1);
	for (int i = 0; i < 4000; ++i)
		for (int k = 0; k < 6; ++k) RELATION_REGISTRY::w.r.data[xr_object_id(i * 3)].personal[xr_object_id(random() & 0xffff)].SetGoodwill(1);
	std::vector<std::pair<xr_object_id, xr_object_id>> pairs;
	for (int shot = 0; shot < 100; ++shot)
	{
		const xr_object_id to = xr_object_id(9000 + random() % 200 * 3);
		for (int n = 0; n < 200; ++n) pairs.push_back({xr_object_id(9000 + n * 3), to});
	}
	auto measure = [&](auto ask)
	{
		int sum = 0;
		const auto begin = std::chrono::steady_clock::now();
		for (int round = 0; round < 50; ++round) for (auto& p : pairs) sum += ask(p.first, p.second);
		const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - begin).count();
		printf("  (%d) %.1f ns\n", sum, ns / (50. * pairs.size()));
	};
	printf("searched, remembered; 4000 characters, 200 listeners:\n");
	measure([](xr_object_id a, xr_object_id b) { return R.GetGoodwill(a, b) + R.GetCommunityGoodwill(1, b); });
	measure([](xr_object_id a, xr_object_id b) { return R.GetStoredGoodwill(a, 1, b); });
}

int main(int argc, char** argv)
{
	if (argc > 1 && !strcmp(argv[1], "time")) { time(); return 0; }
	if (argc > 1) { threads(); threads_one_place(); return 0; }
	table_alone();
	pairs_apart();
	sequences(2000000);
	threads();
	threads_one_place();
}
