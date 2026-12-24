// Feel::Touch::feel_touch_update, cut out of the engine by run.sh as it is and as it was, in random worlds: what is
// reported as touched and lost, in which order, and what monsters note on the way must be the same.
#include <algorithm>
#include <cstdio>
#include <random>
#include <set>
#include <vector>
typedef unsigned u32; typedef unsigned DWORD; typedef int BOOL;
#define FALSE 0
#define TRUE 1
template <typename T> struct xr_vector : std::vector<T>
{
	void clear_not_free() { this->clear(); }
	void erase_fast(typename std::vector<T>::iterator i) { std::swap(*i, this->back()); this->pop_back(); }
};
struct Fvector { float x; };
struct CObject { int number; float x; bool destroyed; BOOL getDestroy() const { return destroyed; } };
struct { DWORD dwTimeGlobal = 1000; } Device;
std::vector<CObject> world;
struct { struct { void GetNearest(xr_vector<CObject*>& list, Fvector& c, float r, CObject*) {
	list.clear(); for (auto& o : world) if (o.x > c.x - r && o.x < c.x + r) list.push_back(&o); } } ObjectSpace; } level, *g_pGameLevel = &level;
long asked = 0;
struct Touch
{
	struct DenyTouch { CObject* O; DWORD Expire; };
	xr_vector<DenyTouch> feel_touch_disable; xr_vector<CObject*> feel_touch, q_nearest;
	std::set<int> noted; unsigned mood = 0; int kind = 0; // kind 1: scripts change the answers, 2: a monster that notes
	bool feel_touch_contact(CObject* O)
	{
		++asked;
		if (kind == 2 && noted.insert(O->number).second) std::printf("note %d\n", O->number);
		return (O->number * 7 + mood) % 5 != 0;
	}
	void feel_touch_new(CObject* O) { std::printf("new %d\n", O->number); if (kind == 1) mood += O->number; }
	void feel_touch_delete(CObject* O) { std::printf("lost %d\n", O->number); if (kind == 1) mood += 3 * O->number; }
	void feel_touch_update(Fvector& C, float R);
};
#include "update_part.h"

int main()
{
	std::mt19937 random(5);
	for (int round = 0; round < 900; ++round)
	{
		world.assign(1 + random() % 40, {}); int n = 0;
		for (auto& o : world) { o.number = ++n; o.x = float(random() % 100); }
		Touch t; t.kind = round % 3; Fvector c{ 50 };
		for (int step = 0; step < 40; ++step)
		{
			Device.dwTimeGlobal += 100;
			for (auto& o : world) { if (random() % 6 == 0) o.x += float(random() % 21) - 10; if (random() % 200 == 0) o.destroyed = true; }
			if (random() % 10 == 0) ++t.mood;
			if (random() % 5 == 0) t.feel_touch_disable.push_back({ &world[random() % world.size()], Device.dwTimeGlobal + 250 });
			if (random() % 4 == 0) t.noted.clear(); // the notes run out
			t.feel_touch_update(c, 20);
			for (auto* o : t.feel_touch) std::printf("%d ", o->number);
			std::printf("| %u\n", t.mood);
		}
	}
	std::fprintf(stderr, "%ld questions\n", asked);
}
