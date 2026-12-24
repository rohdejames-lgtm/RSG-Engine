// Three NPCs live through the same frames, one with ai_best_weapon_frame_cache 0, one with 1, one with 2. The weapon the choice
// comes to changes at random between the queries. 2 must answer as 0 does, and its comparison must say "equal" exactly
// when 1 gives the answer of 0.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
typedef uint32_t u32;

struct CObject {};
struct CInventoryItem
{
	u32 number; CObject body;
	u32 object_id() const { return number; }
	CObject& object() { return body; }
};
struct { u32 dwFrame; } Device;
struct CAI_Stalker;
namespace ai_priority { static bool trim(CAI_Stalker&) { return false; } static void trimmed(CAI_Stalker&) {} }
namespace ai_compare
{
	enum { kind_script };
	static bool enabled = true;
	static int lines = 0; static bool last_equal; static float last_old, last_new;
	static void add(int, const char*, const void*, const CObject*, float old_value, float new_value, bool, bool equal, u32, float, int, u32)
	{
		++lines; last_equal = equal; last_old = old_value; last_new = new_value;
	}
}
struct CAI_Stalker : CObject
{
	bool m_bTrading = false, m_can_select_weapon = true;
	CInventoryItem* m_best_item_to_kill = nullptr; CInventoryItem* m_best_ammo = nullptr;
	const CInventoryItem* m_best_found_item_to_kill = nullptr; const CInventoryItem* m_best_found_ammo = nullptr;
	u32 m_best_item_frame = u32(-1);
	#include "first_part.h"
	CInventoryItem** choice = nullptr; // what choosing comes to now
	void update_best_item_info();
	void compare_best_item_info();
	void update_best_item_info_impl() { m_best_item_to_kill = choice[0]; m_best_ammo = choice[1]; m_best_found_item_to_kill = choice[2]; m_best_found_ammo = choice[3]; }
	bool same(const CAI_Stalker& o) const
	{
		return m_best_item_to_kill == o.m_best_item_to_kill && m_best_ammo == o.m_best_ammo
			&& m_best_found_item_to_kill == o.m_best_found_item_to_kill && m_best_found_ammo == o.m_best_found_ammo;
	}
};
#include "best_part.h"

int main()
{
	CInventoryItem items[3] = {{70001, {}}, {70002, {}}, {70003, {}}};
	std::mt19937 random(1);
	const auto any = [&] { const u32 i = random() % 4; return i == 3 ? nullptr : &items[i]; };
	CInventoryItem* choice[4] = {&items[0], &items[1], nullptr, nullptr};
	CAI_Stalker npc[3];
	for (CAI_Stalker& n : npc) n.choice = choice;
	int queries = 0, compared = 0, stale = 0;
	for (Device.dwFrame = 1; Device.dwFrame < 20000; ++Device.dwFrame)
		for (int query = int(random() % 7); query--; ++queries)
		{
			if (random() % 3 == 0) choice[random() % 4] = any();
			if (random() % 8 == 0) for (CAI_Stalker& n : npc) n.m_best_item_frame = u32(-1); // an item taken, a new enemy, the thinking update
			const int before = ai_compare::lines;
			for (int mode = 0; mode < 3; ++mode) { g_ai_best_weapon_frame_cache = mode; npc[mode].update_best_item_info(); }
			CHECK(npc[2].same(npc[0]));
			const bool right = npc[1].same(npc[0]);
			if (ai_compare::lines == before) { CHECK(right); continue; } // the first query chooses in every mode
			++compared; stale += !right;
			CHECK(ai_compare::last_equal == right);
			const auto id = [](const CInventoryItem* item) { return item ? float(item->object_id()) : -1.f; };
			CHECK(ai_compare::last_old == id(npc[0].m_best_item_to_kill) && ai_compare::last_new == id(npc[1].m_best_item_to_kill));
		}
	CHECK(compared > 1000 && stale > 1000);
	printf("best weapon: %d queries, %d compared, %d where 1 differs from 0, all of them told\n", queries, compared, stale);
}
