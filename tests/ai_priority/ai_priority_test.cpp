#include "stdafx.h"
#include <memory>
BOOL SchedulerPriority = TRUE;
using namespace sheduler_priority;
static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failed; } } while (0)
static void frames(int n) { while (n--) { Device.dwTimeGlobal += 16; Device.dwTimeContinual += 16; ai_priority::on_frame_moved(); } }

int main()
{
	CEntityAlive other;
	std::vector<std::unique_ptr<CCustomMonster>> npcs;
	const auto stalker = [&](float distance) { auto* s = new CAI_Stalker; s->pos.z = -distance; npcs.emplace_back(s); ai_priority::add(*s); return s; };
	CAI_Stalker* far_one = stalker(300), *talker = stalker(5), *fighter = stalker(80), *friendly = stalker(70);
	friendly->friendly = true;
	fighter->mem.enemy_object = &the_actor; fighter->mem.sees = true;
	auto* mutant = new CBaseMonster; mutant->pos.z = -40; mutant->EnemyMan.enemy = &the_actor; npcs.emplace_back(mutant); ai_priority::add(*mutant);
	CHECK(ai_priority::tier(*far_one) == tier_none);
	frames(1); // a newcomer is looked at in its first frame
	CHECK(ai_priority::tier(*far_one) == tier_idle); CHECK(ai_priority::tier(*talker) == tier_high);
	CHECK(ai_priority::tier(*fighter) == tier_critical); CHECK(ai_priority::tier(*friendly) == tier_high); CHECK(ai_priority::tier(*mutant) == tier_critical);

	// A stalker its group does not know yet has no memory to read
	level_object.h.manager.known = false; frames(20); CHECK(ai_priority::tier(*fighter) == tier_high); level_object.h.manager.known = true;

	// A hit counts at once and for three seconds
	ai_priority::on_hit(*far_one, &other); CHECK(far_one->shedule_tier == tier_critical);
	frames(60); CHECK(far_one->shedule_tier == tier_critical); frames(200); CHECK(far_one->shedule_tier == tier_idle);

	// Pins: at least that tier, at once, until the time is over or for good; never lower
	ai_priority::pin(*far_one, tier_high, 1000); CHECK(far_one->shedule_tier == tier_high);
	frames(30); CHECK(far_one->shedule_tier == tier_high); frames(80); CHECK(far_one->shedule_tier == tier_idle);
	ai_priority::pin(*far_one, tier_normal, 0); frames(1000); CHECK(far_one->shedule_tier == tier_normal);
	ai_priority::pin(*far_one, 0, 0); frames(20); CHECK(far_one->shedule_tier == tier_idle);
	ai_priority::pin(*fighter, tier_idle, 0); frames(20); CHECK(fighter->shedule_tier == tier_critical);

	CDangerObject danger; danger.kind = CDangerObject::eDangerTypeBulletRicochet; danger.when = Device.dwTimeGlobal;
	far_one->mem.danger_object = &danger; frames(20); CHECK(far_one->shedule_tier == tier_high); far_one->mem.danger_object = nullptr;
	far_one->alive = false; frames(20); CHECK(far_one->shedule_tier == tier_none);

	// A big fight: the places of the top tiers are limited under overload only
	for (int i = 0; i < 100; ++i) { CAI_Stalker* s = stalker(20.f + i * 0.2f); s->mem.enemy_object = &the_actor; s->mem.sees = true; }
	const auto count = [&](u8 t) { u32 n = 0; for (auto& npc : npcs) n += npc->shedule_tier == t; return n; };
	frames(1); CHECK(count(tier_critical) == 102);
	Engine.Sheduler.priority.level = 0.5f; frames(20);
	CHECK(count(tier_critical) == places_critical); CHECK(count(tier_high) == places_high);
	std::vector<u8> before; for (auto& n : npcs) before.push_back(n->shedule_tier);
	frames(50); size_t i = 0; for (auto& n : npcs) CHECK(n->shedule_tier == before[i++]); // steady

	// Optional parts: last resort, least important only, and switchable
	auto* idle = stalker(400); frames(1);
	CHECK(!ai_priority::trim(*idle)); Engine.Sheduler.priority.trim = true; CHECK(ai_priority::trim(*idle)); CHECK(!ai_priority::trim(*fighter));
	ai_priority::skip_optional = 0; CHECK(!ai_priority::trim(*idle)); ai_priority::skip_optional = 1;
	ai_priority::trimmed(*idle); CHECK(Engine.Sheduler.priority_counters.trimmed[tier_idle] == 1);

	ai_priority::dump(); puts(last_log.c_str()); last_log.clear();
	ai_priority::log = 1; frames(700); CHECK(!last_log.empty());
	ai_priority::log = 0; last_log.clear(); frames(700); CHECK(last_log.empty());
	ai_counters::enabled = 1; frames(1);
	Engine.Sheduler.priority_period.passes = 100; Engine.Sheduler.priority_period.updates[tier_idle] = 250; Engine.Sheduler.priority_period.longest_wait[tier_idle] = 777;
	frames(700); CHECK(last_log.find("2.5 NPC updates a frame") != std::string::npos && last_log.find("0/0/0/0/777 ms") != std::string::npos);
	puts(last_log.c_str()); CHECK(Engine.Sheduler.priority_period.passes == 0); ai_counters::enabled = 0;
	CHECK(fighter->shedule_kept && !idle->shedule_kept);
	ai_priority::reset(); CHECK(Engine.Sheduler.priority_counters.trimmed[tier_idle] == 0);

	SchedulerPriority = FALSE; CHECK(ai_priority::tier(*fighter) == 0 && ai_priority::load() == 0.f && !ai_priority::trim(*idle)); SchedulerPriority = TRUE;
	for (auto& n : npcs) ai_priority::remove(*n);
	npcs.clear(); frames(3); // nobody left
	puts(failed ? "FAILED" : "all passed");
	return failed != 0;
}
