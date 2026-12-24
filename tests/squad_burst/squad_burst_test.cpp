// The two steps of the squad's fight planning that ask every member about every enemy, on random groups. Built once with
// the engine as it is and once as it was; run.sh compares what both print about every list, mark and time.
#include "stand_in.h"

int main(int argc, char**)
{
	std::mt19937 random(11);
	auto pick = [&](u32 n) { return u32(random() % n); };
	for (u32 round = 0; round < 400; ++round)
	{
		const u32 members = 1 + pick(round % 4 ? 12 : 150), others = 1 + pick(round % 4 ? 15 : 60);
		CAgentManager manager; CAgentEnemyManager enemies; enemies.m = &manager;
		xr_vector<CVisibleObject> seen, own; xr_vector<CSoundObject> heard; xr_vector<CHitObject> hit;
		manager.memories.seen = &seen;
		std::vector<CAI_Stalker> group(members), foes(others);
		std::vector<CMemberOrder> orders(members);
		for (u32 i = 0; i < others; ++i)
		{
			CAI_Stalker& f = foes[i]; f.id = xr_object_id(1000 + i); f.position.set(float(pick(50)), 0, float(pick(50)));
			f.destroyed = !pick(12); f.seeable = pick(12) != 0;
			enemies.m_enemies.push_back({ &f, {}, {} }); enemies.m_enemies.back().m_mask.zero(); enemies.m_enemies.back().m_distribute_mask.zero();
			auto fill = [&](auto& o) { o.m_object = &f; o.m_level_time = 90000 + pick(9000); o.m_last_level_time = 80000 + pick(9000);
				o.m_enabled = pick(5) != 0; o.m_squad_mask.zero(); for (int k = 0; k < 6; ++k) o.m_squad_mask.set(squad_mask::of(pick(members)), TRUE); };
			if (pick(4)) { CVisibleObject o; fill(o); for (int k = 0; k < 6; ++k) o.m_visible.set(squad_mask::of(pick(members)), TRUE); seen.push_back(o); }
			if (!pick(3)) { CSoundObject o; fill(o); heard.push_back(o); }
			if (!pick(4)) { CHitObject o; fill(o); hit.push_back(o); }
		}
		for (u32 i = 0; i < members; ++i)
		{
			CAI_Stalker& s = group[i]; s.id = xr_object_id(i + 1); s.place = i; s.manager = &manager;
			s.m.v.m_objects = pick(20) ? &seen : (pick(2) ? &own : nullptr); s.m.s.m_objects = &heard; s.m.h.m_objects = &hit;
			if (!s.m.v.m_objects) s.alive = false; // as in the engine: the dead have no lists
			else s.alive = pick(25) != 0;
			if (!pick(4)) s.m.h.hit_by = foes[pick(others)].id;
			orders[i].o = &s; manager.members.all.push_back(&orders[i]);
		}
		enemies.m_only_wounded_left = !pick(6);
		searches = 0;
		enemies.who_sees_whom();
		enemies.assign_enemy_masks();
		const long asked = searches;
		if (argc > 1) { if (members > 100) std::printf("%u members, %u enemies: %ld entries looked at\n", members, others, asked); continue; }
		std::printf("round %u\n", round);
		for (auto& e : enemies.m_enemies) { std::printf("d"); for (u32 i = 0; i < members; ++i) std::putchar(e.m_distribute_mask.test(squad_mask::of(i)) ? '1' : '0'); std::putchar('\n'); }
		for (auto* list : { &seen, &own })
			for (auto& o : *list)
			{
				std::printf("%u %u %u %d %u %u %.0f %.0f ", o.m_object->id.value(), o.m_level_time, o.m_last_level_time, o.m_enabled, o.m_object_params.m_level_vertex_id, o.m_self_params.m_level_vertex_id, o.m_object_params.m_position.x, o.m_self_params.m_position.z);
				for (u32 i = 0; i < 256; ++i) std::putchar("0123"[!!o.m_squad_mask.test(squad_mask::of(i)) + 2 * !!o.m_visible.test(squad_mask::of(i))]);
				std::putchar('\n');
			}
	}
}
