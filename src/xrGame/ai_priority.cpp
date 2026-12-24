#include "stdafx.h"
#include "ai_priority.h"
#include "ai_counters.h"
#include "Level.h"
#include "../xrEngine/device.h"
#include "../xrEngine/IGame_Level.h"
#include "../xrEngine/Engine.h"
#include "../xrEngine/Render.h"
#include "Actor.h"
#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "memory_space.h"
#include "memory_manager.h"
#include "visual_memory_manager.h"
#include "enemy_manager.h"
#include "danger_manager.h"
#include "danger_object.h"
#include "agent_manager.h"
#include "agent_member_manager.h"
#include "seniority_hierarchy_holder.h"
#include "team_hierarchy_holder.h"
#include "squad_hierarchy_holder.h"
#include "group_hierarchy_holder.h"

extern BOOL SchedulerPriority;

namespace ai_priority
{
	using namespace sheduler_priority;

	int skip_optional = 1;
	int log = 0;

	static xr_vector<CCustomMonster*> npcs;
	static u32 next = 0;

	static bool sees(CCustomMonster& npc, const CAI_Stalker* stalker, const CEntityAlive* enemy)
	{
		CMemoryManager& memory = npc.memory();
		if (!memory.visual().enabled() || !memory.visual().objectsPtr())
			return false;
		if (stalker)
		{
			// A stalker not yet in its group's list has no memory to read
			CAgentManager* manager = Level().seniority_holder().team(npc.g_Team()).squad(npc.g_Squad()).group(npc.g_Group()).get_agent_manager();
			if (!manager || !manager->member().get_member(npc.ID()))
				return false;
		}
		return memory.visual().visible_now(enemy);
	}

	static u32 since(u32 time)
	{
		return time && time <= Device.dwTimeGlobal ? Device.dwTimeGlobal - time : u32(-1);
	}

	static void judge_npc(CCustomMonster& npc)
	{
		state& s = npc.m_priority;
		s.judged = Device.dwTimeGlobal;

		facts f;
		f.alive = npc.g_Alive() && !npc.getDestroy();
		if (f.alive)
		{
			const CAI_Stalker* stalker = smart_cast<const CAI_Stalker*>(&npc);
			f.distance = Device.vCameraPosition.distance_to(npc.Position());
			// Mutants choose their enemy in a manager of their own
			CBaseMonster* mutant = smart_cast<CBaseMonster*>(&npc);
			const CEntityAlive* enemy = mutant ? mutant->EnemyMan.get_enemy() : npc.memory().enemy().selected();
			if (enemy)
			{
				f.enemy = true;
				f.enemy_is_player = enemy == Actor();
				f.enemy_visible = sees(npc, stalker, enemy);
			}
			Fvector center;
			npc.Center(center);
			f.on_screen = !!::Render->ViewBase.testSphere_dirty(center, npc.Radius());
			f.wounded = stalker && stalker->wounded();
			// The mark Anomaly's companion script sets; other mods can pin
			static const shared_str companion("npcx_is_companion");
			f.companion = stalker && stalker->HasInfo(companion);
			f.story = npc.story_id() != ALife::_STORY_ID(-1);
			f.hit_ms = since(s.hit_time);
			f.player_hit_ms = since(s.player_hit_time);
			if (const CDangerObject* danger = npc.memory().danger().selected())
				if (danger->type() == CDangerObject::eDangerTypeBulletRicochet || danger->type() == CDangerObject::eDangerTypeAttacked
					|| danger->type() == CDangerObject::eDangerTypeGrenade)
					f.shot_at_ms = since(danger->time());
			if (s.pin && s.pin_until != u32(-1) && s.pin_until <= Device.dwTimeGlobal)
				s.pin = tier_none;
			f.pinned = sheduler_priority::tier(s.pin);
		}

		s.found = judge(f);
		// Whoever has a place in a top tier keeps it against an equal
		if (npc.shedule_tier == s.found.level)
			s.found.score += 30.f;
	}

	// Under overload the top tiers have a limited number of places: the best keep them, the rest go one lower
	static void give_places()
	{
		static xr_vector<std::pair<float, CCustomMonster*>> order;
		const auto limit = [](u8 from, u32 places)
		{
			order.clear();
			for (CCustomMonster* npc : npcs)
				if (npc->shedule_tier == from)
					order.emplace_back(npc->m_priority.found.score, npc);
			if (order.size() <= places)
				return;
			std::nth_element(order.begin(), order.begin() + places, order.end(),
				[](const auto& a, const auto& b) { return a.first > b.first; });
			for (size_t i = places; i < order.size(); ++i)
				++order[i].second->shedule_tier;
		};
		limit(tier_critical, places_critical);
		limit(tier_high, places_high);
	}

	u8 tier(const CCustomMonster& npc) { return SchedulerPriority ? npc.shedule_tier : u8(tier_none); }
	float load() { return SchedulerPriority ? ::Engine.Sheduler.priority.level : 0.f; }

	bool trim(const CCustomMonster& npc)
	{
		return SchedulerPriority && skip_optional && ::Engine.Sheduler.priority.trim
			&& may_trim(sheduler_priority::tier(npc.shedule_tier));
	}

	void trimmed(const CCustomMonster& npc) { ++::Engine.Sheduler.priority_counters.trimmed[npc.shedule_tier]; }

	void pin(CCustomMonster& npc, u8 tier, u32 time_ms)
	{
		state& s = npc.m_priority;
		s.pin = tier < tier_count ? tier : u8(tier_none);
		s.pin_until = time_ms ? Device.dwTimeGlobal + time_ms : u32(-1);
		// At once, not at the next look
		if (s.pin && npc.shedule_tier > s.pin)
			npc.shedule_tier = s.pin;
		s.judged = 0;
	}

	void on_hit(CCustomMonster& npc, const CObject* who)
	{
		if (!npc.g_Alive())
			return;
		state& s = npc.m_priority;
		s.hit_time = Device.dwTimeGlobal;
		if (who && who == Actor())
			s.player_hit_time = Device.dwTimeGlobal;
		if (npc.shedule_tier > tier_critical)
			npc.shedule_tier = tier_critical;
		s.found.level = tier_critical;
		s.found.kept = npc.shedule_kept = true;
		s.found.score = 1000.f * float(tier_count - tier_critical); // until the next look
	}

	void add(CCustomMonster& npc)
	{
		npc.m_priority = state();
		npc.m_priority.listed = true;
		npc.shedule_tier = tier_none;
		if (std::find(npcs.begin(), npcs.end(), &npc) == npcs.end())
			npcs.push_back(&npc);
	}

	void remove(CCustomMonster& npc)
	{
		if (!npc.m_priority.listed)
			return;
		npc.m_priority.listed = false;
		npc.shedule_tier = tier_none;
		const auto it = std::find(npcs.begin(), npcs.end(), &npc);
		if (it != npcs.end())
			npcs.erase(it);
	}

	static void write_log()
	{
		static u32 last = 0;
		if (!log || Device.dwTimeContinual - last < 10000)
			return;
		last = Device.dwTimeContinual;
		dump();
	}

	// ai_counters 1: one line every ten seconds, what the scheduler did with the NPCs since the last one
	static void write_period()
	{
		static u32 start = 0;
		static bool counting = false;
		counters& c = ::Engine.Sheduler.priority_period;
		if (!ai_counters::enabled || !counting)
		{
			counting = !!ai_counters::enabled;
			start = Device.dwTimeContinual;
			c = counters();
			return;
		}
		const u32 ms = Device.dwTimeContinual - start;
		if (ms < 10000)
			return;

		u32 updates = 0, delayed = 0, forced = 0;
		for (u32 i = tier_critical; i < tier_count; ++i)
		{
			updates += c.updates[i];
			delayed += c.delayed[i];
			forced += c.forced[i];
		}
		const u32 frames = _max(c.passes, 1u);
		const overload& o = ::Engine.Sheduler.priority;
		Msg("* ai_priority, %u frames, the priorities decided in %u: %.1f NPC updates a frame, %.2f per NPC and second, put off %u %%,"
			" overdue %u %% | load %.2f, squeeze %.1f, frame %.1f ms, thinking %.1f ms | critical/high/normal/low/idle:"
			" updates %u/%u/%u/%u/%u, longest wait %u/%u/%u/%u/%u ms%s",
			c.passes, c.acted, float(updates) / float(frames), float(updates) * 1000.f / float(ms) / float(_max(u32(npcs.size()), 1u)),
			delayed * 100 / _max(updates, 1u), forced * 100 / _max(updates, 1u), o.level, o.squeeze, o.frame_ms, o.think_ms,
			c.updates[1], c.updates[2], c.updates[3], c.updates[4], c.updates[5],
			c.longest_wait[1], c.longest_wait[2], c.longest_wait[3], c.longest_wait[4], c.longest_wait[5],
			g_pGameLevel->schedulerFlush ? " | SCHEDULER FLUSH IS ON" : "");
		c = counters();
		start = Device.dwTimeContinual;
	}

	void on_frame_moved()
	{
		if (!SchedulerPriority || !g_pGameLevel || !g_pGameLevel->bReady || Device.Paused())
			return;

		if (!npcs.empty())
		{
			// Everyone is looked at four times a second, ten times under overload, a few in each frame
			const bool active = load() > 0.f;
			const u32 period = active ? 100 : 250;
			const u32 count = u32(npcs.size());
			u32 share = count * _min(_max(Device.dwTimeDelta, u32(1)), period) / period + 1;
			for (share = _min(share, count); share; --share)
			{
				if (next >= count)
					next = 0;
				judge_npc(*npcs[next++]);
			}
			for (CCustomMonster* npc : npcs)
			{
				// Never seen yet, or just pinned
				if (!npc->m_priority.judged)
					judge_npc(*npc);
				npc->shedule_tier = npc->m_priority.found.level;
				npc->shedule_kept = npc->m_priority.found.kept;
			}
			if (active)
				give_places();
		}
		write_log();
		write_period();
	}

	void dump()
	{
		const CSheduler& s = ::Engine.Sheduler;
		const counters& c = s.priority_counters;
		u32 now[tier_count] = {}, delayed = 0, skipped = 0;
		for (const CCustomMonster* npc : npcs)
			++now[npc->shedule_tier];
		for (u32 i = tier_critical; i < tier_count; ++i)
		{
			delayed += c.delayed[i];
			skipped += c.trimmed[i];
		}
		Msg("* ai_priority %d: load %.2f, frame %.1f ms, thinking %.1f ms | triggers %u, active %.1f s, delayed %u, parts skipped %u"
			" | critical/high/normal/low/idle: npcs %u/%u/%u/%u/%u, delayed %u/%u/%u/%u/%u, skipped %u/%u/%u/%u/%u, longest wait %u/%u/%u/%u/%u ms",
			SchedulerPriority, load(), s.priority.frame_ms, s.priority.think_ms, s.priority.triggers, float(s.priority.active_ms / 1000.0),
			delayed, skipped,
			now[1], now[2], now[3], now[4], now[5],
			c.delayed[1], c.delayed[2], c.delayed[3], c.delayed[4], c.delayed[5],
			c.trimmed[1], c.trimmed[2], c.trimmed[3], c.trimmed[4], c.trimmed[5],
			c.longest_wait[1], c.longest_wait[2], c.longest_wait[3], c.longest_wait[4], c.longest_wait[5]);
	}

	void reset()
	{
		CSheduler& s = ::Engine.Sheduler;
		s.priority_counters = counters();
		// Still running: that one counts
		s.priority.triggers = s.priority.level > 0.f ? 1 : 0;
		s.priority.active_ms = 0.0;
	}
}
