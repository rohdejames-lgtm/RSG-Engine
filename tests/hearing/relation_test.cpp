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
#include "relation_cache.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)

typedef uint16_t u16; typedef uint32_t u32;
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
typedef std::map<u16, SRelation> PERSONAL_RELATION_MAP;
typedef std::map<int, SRelation> COMMUNITY_RELATION_MAP;
struct RELATION_DATA
{
	PERSONAL_RELATION_MAP personal;
	COMMUNITY_RELATION_MAP communities;
	void clear() { personal.clear(); communities.clear(); }
};
struct registry_type
{
	std::map<u16, RELATION_DATA> data;
	RELATION_DATA& objects(u16 id) { return data[id]; }
	const RELATION_DATA* objects_ptr(u16 id) { auto it = data.find(id); return it == data.end() ? nullptr : &it->second; }
};
struct wrapper { registry_type r; registry_type& registry() { return r; } };

// ForceSetGoodwill asks the server's objects
struct CSE_ALifeTraderAbstract { int community; int Community() const { return community; } };
struct server
{
	std::map<u16, CSE_ALifeTraderAbstract> all;
	server& alife() { return *this; }
	server& objects() { return *this; }
	server& script_engine() { return *this; }
	CSE_ALifeTraderAbstract* object(u16 id) { auto it = all.find(id); return it == all.end() ? nullptr : &it->second; }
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
	void ClearRelations(u16);
	CHARACTER_GOODWILL GetGoodwill(u16, u16) const;
	void SetGoodwill(u16, u16, int);
	void ForceSetGoodwill(u16, u16, int);
	void ChangeGoodwill(u16, u16, int);
	CHARACTER_GOODWILL GetCommunityGoodwill(int, u16) const;
	CHARACTER_GOODWILL GetStoredGoodwill(u16, int, u16) const;
	void SetCommunityGoodwill(int, u16, int);
	void ChangeCommunityGoodwill(int, u16, int);
	int GetCommunityRelation(int a, int b) const { return a * 7 - b * 5; }
};
wrapper RELATION_REGISTRY::w;
#include "registry_part.h"

static RELATION_REGISTRY R;

static void sequences(int steps)
{
	std::mt19937 random(7);
	// Ids that share places in the table as well as neighbours
	std::vector<u16> ids;
	for (int i = 0; i < 40; ++i) ids.push_back(u16(i));
	for (int i = 0; i < 40; ++i) ids.push_back(u16(random()));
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
			const u16 from = id(), to = id();
			const int c = community();
			for (int again = 0; again < 2; ++again, ++asked)
				CHECK(R.GetStoredGoodwill(from, c, to) == R.GetGoodwill(from, to) + R.GetCommunityGoodwill(c, to));
			unchanged += relation_cache::changes() == state;
			state = relation_cache::changes();
		}
	}
	printf("relation: %zu answers equal\n", asked);
}

static void table_alone()
{
	static relation_cache::table table;
	std::mt19937 random(3);
	int goodwill = 5;
	CHECK(!table.find(1, 0, 0, 0, goodwill) && !table.find(1, 0, 0, -1, goodwill));
	std::map<std::tuple<u32, u16, u16>, std::pair<int, int>> last;
	size_t found = 0;
	for (int i = 0; i < 400000; ++i)
	{
		const u32 state = 1 + i / 100000;
		const u16 from = u16(random() % 200 + 1000), to = u16(random() % 200 * 3);
		const int community = int(random() % 3) - 1;
		int answer;
		const auto it = last.find({state, from, to});
		if (table.find(state, from, to, community, answer))
		{
			++found;
			CHECK(it != last.end() && it->second.first == community && it->second.second == answer);
		}
		else
		{
			answer = int(random());
			table.store(state, from, to, community, answer);
			last[{state, from, to}] = {community, answer};
		}
	}
	CHECK(found > 50000);
}

// A writer raises the goodwill of each pair step by step; an answer may never be older than what was finished before
// the question. The registry itself is locked here, the cache is not.
static void threads()
{
	enum { people = 24 };
	static std::shared_mutex lock;
	static std::atomic<int> finished[people][people];
	RELATION_REGISTRY::w.r.data.clear();
	relation_cache::changed();
	std::atomic<bool> stop{false};
	std::vector<std::thread> readers;
	for (int t = 0; t < 3; ++t)
		readers.emplace_back([&stop, t]
		{
			std::mt19937 random(t);
			while (!stop)
			{
				const u16 from = u16(random() % people), to = u16(random() % people);
				const int least = finished[from][to].load();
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
		const u16 from = u16(random() % people), to = u16(random() % people);
		const int next = finished[from][to] + 1;
		{
			std::unique_lock<std::shared_mutex> guard(lock);
			R.SetGoodwill(from, to, next);
		}
		finished[from][to] = next;
	}
	stop = true;
	for (std::thread& t : readers) t.join();
	printf("relation: threads ok\n");
}

static void time()
{
	std::mt19937 random(1);
	for (int i = 0; i < 4000; ++i)
		for (int k = 0; k < 6; ++k) RELATION_REGISTRY::w.r.data[u16(i * 3)].personal[u16(random())].SetGoodwill(1);
	std::vector<std::pair<u16, u16>> pairs;
	for (int shot = 0; shot < 100; ++shot)
	{
		const u16 to = u16(9000 + random() % 200 * 3);
		for (int n = 0; n < 200; ++n) pairs.push_back({u16(9000 + n * 3), to});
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
	measure([](u16 a, u16 b) { return R.GetGoodwill(a, b) + R.GetCommunityGoodwill(1, b); });
	measure([](u16 a, u16 b) { return R.GetStoredGoodwill(a, 1, b); });
}

int main(int argc, char** argv)
{
	if (argc > 1 && !strcmp(argv[1], "time")) { time(); return 0; }
	if (argc > 1) { threads(); return 0; }
	table_alone();
	sequences(2000000);
	threads();
}
