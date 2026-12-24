// What a group shares, against a plain model that keeps for everything known the set of members who know it.
// squad_mask_test <members>: groups up to this size join, leave, see, forget and fight at random.
// Built with the engine as it is, and with OLD as it was with marks of 64 bits.
#include "stand_in.h"

struct known { std::set<u32> squad, visible; };

static int run(u32 most, u32 seed)
{
	std::mt19937 random(seed);
	auto pick = [&](u32 n) { return u32(random() % n); };
	CAgentManager group;
	std::vector<CAI_Stalker*> all, in;
	std::set<u32> combat;
	std::vector<known> model[3];
	std::vector<CMemoryItem>* const lists[3] = { &group.memory().seen, &group.memory().heard, &group.memory().hit_by };
	u32 next = 1;
	int wrong = 0;
	for (u32 k = 0; k < 3; ++k)
		for (u32 i = 0; i < 12; ++i)
		{
			CMemoryItem item; item.id = i; item.m_squad_mask.zero(); item.m_visible.zero();
			lists[k]->push_back(item);
			model[k].push_back({});
		}
	const u32 marks = 256; // members behind this have none
	for (u32 step = 0; step < 4000 && !wrong; ++step)
	{
		const u32 what = in.size() < most * 3 / 4 ? pick(16) : pick(10);
		if (in.empty() || (what >= 9 && in.size() < most))
		{
			CAI_Stalker* s = new CAI_Stalker; s->id = next++; all.push_back(s); in.push_back(s);
			group.member().add(s);
		}
		else if (what == 0)
		{
			const u32 i = pick(u32(in.size()));
			group.member().remove(in[i]);
			combat.erase(in[i]->id);
			for (auto& m : model) for (known& k : m) { k.squad.erase(in[i]->id); k.visible.erase(in[i]->id); }
			in.erase(in.begin() + i);
		}
		else
		{
			const u32 at = pick(std::min(u32(in.size()), marks));
			CAI_Stalker* s = in[at];
			const squad_mask_type mask = group.member().mask(s);
			const u32 k = pick(3), i = pick(12);
			CMemoryItem& item = (*lists[k])[i];
			known& m = model[k][i];
			if (what < 4) { item.m_squad_mask.assign(item.m_squad_mask.get() | mask); m.squad.insert(s->id);
				if (k == 0) { item.m_visible.set(mask, 1); m.visible.insert(s->id); } }
			else if (what == 4) { item.m_visible.set(mask, 0); m.visible.erase(s->id); }
			else if (what == 5) { group.member().register_in_combat(s); combat.insert(s->id); }
			else if (what == 6) { group.member().unregister_in_combat(s); combat.erase(s->id); }
			else if (what == 7)
			{
				group.memory().reset_memory_masks();
				for (auto& list : model) for (known& e : list)
				{
					bool shared = false;
					for (u32 id : combat) shared = shared || e.squad.count(id);
					if (shared) e.squad.insert(combat.begin(), combat.end());
				}
			}
			else if (what == 8) { if (&(*group.member().member(mask))->object() != s) ++wrong; }
		}
		// everybody is asked about everything; not after each step in a big group, that would take minutes
		if (step % (1 + most / 8)) continue;
		std::set<u32> fighting;
		for (CMemberOrder* m : group.member().combat_members()) fighting.insert(m->object().id);
		if (fighting != combat) ++wrong;
		const squad_mask_type calm = group.member().non_combat_members_mask();
		for (u32 a = 0; a < in.size() && a < marks; ++a)
		{
			CAI_Stalker* s = in[a];
			const squad_mask_type mask = group.member().mask(s);
			if (!(mask == group.member().mask(s->id))) ++wrong;
			if (&group.member().member(s).object() != s) ++wrong;
			if (!!(calm & mask) == !!combat.count(s->id)) ++wrong;
			for (u32 k = 0; k < 3; ++k)
				for (u32 i = 0; i < 12; ++i)
				{
					if (!!(*lists[k])[i].m_squad_mask.test(mask) != !!model[k][i].squad.count(s->id)) ++wrong;
					if (!!(*lists[k])[i].m_visible.test(mask) != !!model[k][i].visible.count(s->id)) ++wrong;
				}
		}
		for (u32 a = marks; a < in.size(); ++a) // no mark, and never another's
			if (!!group.member().mask(in[a]) || group.member().registered_in_combat(in[a])) ++wrong;
		if (wrong) std::printf("  %u members: wrong at step %u with %u members\n", most, step, u32(in.size()));
	}
	for (CAI_Stalker* s : all) delete s;
	return wrong != 0;
}

#ifndef OLD
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s, line %d\n", #x, __LINE__); return 1; } } while (0)
// Every operation against the u64 it replaces, with the formulas as they were
static int as_u64()
{
	std::mt19937_64 random(7);
	for (u32 n = 0; n < 200000; ++n)
	{
		const u64 a = random() & random(), b = (n & 1) ? random() : u64(1) << (random() % 64);
		const squad_mask A = a, B = b;
		CHECK((A & B).low() == (a & b) && (A | B).low() == (a | b) && (A ^ B).low() == (a ^ b) && (~A).low() == ~a);
		CHECK((A == B) == (a == b) && !!A == !!a && !!(A & B) == !!(a & b));
		CHECK(A.count() == u32(__builtin_popcountll(a)) && squad_mask(a) == A);
		u64 j = a; squad_mask J = A;
		for (; j; j &= j - 1, J.drop_first()) CHECK(!!J && J.first_mark() == squad_mask((j & (j - 1)) ^ j) && J.first() == u32(__builtin_ctzll(j)));
		CHECK(!J && J.first() == squad_mask::bit_count && !J.first_mark());
		const u32 place = u32(random() % 64), members = place + 1 + u32(random() % (64 - place));
		const u64 mask = u64(1) << place, was = (n % 5) ? a : u64(-1);
		squad_mask left = (n % 5) ? squad_mask(a) : squad_mask(-1);
		left.close_gap(squad_mask::of(place).first(), members);
		CHECK(left.low() == ((((mask ^ u64(-1) ^ (mask - 1)) & was) >> 1) | (was & (mask - 1))));
	}
	CHECK(squad_mask(-1).count() == 256 && squad_mask(0u).count() == 0 && squad_mask(true) == squad_mask::of(0));
	CHECK(squad_mask(~u64(0)).count() == 64); // a u64 out of a save file
	for (u32 i = 0; i < 300; ++i) CHECK(squad_mask::of(i).count() == (i < 256) && squad_mask::of(i).first() == std::min(i, 256u));
	for (u32 n = 0; n < 20000; ++n) // wide: against a list of bools
	{
		std::vector<bool> bits(257); squad_mask m = 0;
		for (u32 i = 0; i < 256; ++i) if (random() & 1) { bits[i] = true; m |= squad_mask::of(i); }
		const u32 place = u32(random() % 256), members = 65 + u32(random() % 192);
		m.close_gap(place, members); bits.erase(bits.begin() + place);
		for (u32 i = 0; i < 256; ++i) CHECK((!!(m & squad_mask::of(i))) == bits[i]);
	}
	return 0;
}

// NPCs go from one group to another and back, die and come back: the place an NPC remembers is then the one of another
// group or of nobody. Asked in both groups after every step
static int two_groups()
{
	std::mt19937 random(5); int wrong = 0;
	CAgentManager groups[2]; std::vector<CAI_Stalker> npcs(90); std::vector<CAI_Stalker*> in[2];
	for (u32 i = 0; i < npcs.size(); ++i) npcs[i].id = i + 1;
	for (u32 step = 0; step < 3000 && !wrong; ++step)
	{
		CAI_Stalker* const s = &npcs[random() % npcs.size()];
		for (int g = 0; g < 2; ++g)
		{
			const auto at = std::find(in[g].begin(), in[g].end(), s);
			if (at != in[g].end()) { in[g].erase(at); groups[g].member().remove(s); }
		}
		const u32 to = random() % 3; // 2: dead, in no group
		if (to < 2) { in[to].push_back(s); groups[to].member().add(s); }
		for (int g = 0; g < 2; ++g)
			for (CAI_Stalker& n : npcs)
			{
				const u32 place = u32(std::find(in[g].begin(), in[g].end(), &n) - in[g].begin());
				if (groups[g].member().place(&n) != place) ++wrong; // also of one that is no member: nobody's place
			}
	}
	std::printf("two groups: %s\n", wrong ? "WRONG" : "right");
	return wrong != 0;
}
#endif

int main(int argc, char** argv)
{
	int bad = 0;
#ifndef OLD
	bad += two_groups();
#endif
	for (int i = 1; i < argc; ++i)
	{
		int wrong = 0;
		for (u32 seed = 1; seed <= 4; ++seed) wrong += run(u32(std::atoi(argv[i])), seed);
		std::printf("up to %s members: %s\n", argv[i], wrong ? "WRONG" : "right");
		bad += wrong;
	}
#ifndef OLD
	bad += as_u64();
	if (!bad) std::printf("the same as u64 in every operation\n");
#endif
	return bad != 0;
}
