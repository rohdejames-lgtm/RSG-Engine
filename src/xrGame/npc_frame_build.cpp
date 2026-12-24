#include "stdafx.h"
#include "npc_snapshot.h"
#include "npc_frame_parts.h"
#include "ai_counters.h"
#include "ai_compare.h"
#include "script_workers.h"
#include "Level.h"
#include "../xrEngine/xr_object_list.h"
#include "../xrEngine/device.h"
#include "../xrEngine/IGame_Level.h"
#include "GameObject.h"
#include "entity_alive.h"
#include "EntityCondition.h"
#include "Actor.h"
#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "InventoryOwner.h"
#include "monster_community.h"
#include "memory_space.h"
#include "memory_manager.h"
#include "visual_memory_manager.h"
#include "sound_memory_manager.h"
#include "hit_memory_manager.h"
#include "enemy_manager.h"
#include "agent_manager.h"
#include "agent_member_manager.h"
#include "seniority_hierarchy_holder.h"
#include "team_hierarchy_holder.h"
#include "squad_hierarchy_holder.h"
#include "group_hierarchy_holder.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai_object_location.h"
#include "ai_space.h"
#include "level_graph.h"

namespace npc_snapshot
{
	int enabled = 0;
	int use_relation = 0;
	worker_wish wanted_by_workers;

	static npc_frame_holder holder;
	static frame_recycler frames;
	static bool dump_wanted = false;
	static u32 script_generation = 1;

	using namespace npc_frame_space;

	// The living objects of the level, kept up to date by CEntityAlive so that nobody has to look
	// for them among all objects once a frame. The casts are done once, too.
	struct living
	{
		CEntityAlive* entity;
		const CInventoryOwner* owner;
		CCustomMonster* monster;
		CAI_Stalker* stalker;
		u8 kind;
		u16 number; // small, its own while it lives: place in the relation cache
		u32 last_turn[list_count]; // for due()
	};
	static xr_vector<living> all_living;
	static xr_vector<u8> number_taken;
	static relation_cache relations;

	// Used while a frame is built; kept for their memory. One entry per slot.
	static xr_vector<u32> members; // index in all_living
	static std::vector<uint8_t> askable;
	static target_set targets;
	static xr_vector<CObject*> visible;

	void add_living(CEntityAlive* entity)
	{
		remove_living(entity);
		living one;
		memset(&one, 0, sizeof(one));
		one.entity = entity;
		one.owner = smart_cast<const CInventoryOwner*>(entity);
		one.monster = smart_cast<CCustomMonster*>(entity);
		one.stalker = smart_cast<CAI_Stalker*>(entity);
		if (smart_cast<const CActor*>(entity))
			one.kind = kind_actor;
		else if (one.stalker)
			one.kind = kind_stalker;
		else if (one.monster && smart_cast<const CBaseMonster*>(entity))
			one.kind = kind_monster;
		else
			one.kind = kind_other;

		while (one.number < number_taken.size() && number_taken[one.number])
			++one.number;
		if (one.number == number_taken.size())
			number_taken.push_back(0);
		number_taken[one.number] = 1;
		relations.forget(one.number);
		all_living.push_back(one);
	}

	void remove_living(CEntityAlive* entity)
	{
		for (u32 i = 0; i < all_living.size(); ++i)
			if (all_living[i].entity == entity)
			{
				number_taken[all_living[i].number] = 0;
				all_living.erase(all_living.begin() + i);
				return;
			}
	}

	static void set(float* to, const Fvector& from)
	{
		to[0] = from.x;
		to[1] = from.y;
		to[2] = from.z;
	}

	static void fill_row(npc_row& row, const living& who)
	{
		const CEntityAlive* entity = who.entity;
		memset(&row, 0, sizeof(row));
		row.id = entity->ID();
		row.spawn_serial = entity->spawn_time();
		row.kind = who.kind;
		row.team = u8(entity->g_Team());
		row.squad = u8(entity->g_Squad());
		row.group = u8(entity->g_Group());
		row.enemy_id = 0xffff;
		row.community = -1;
		row.monster_community = entity->monster_community ? s32(entity->monster_community->index()) : -1;
		row.level_vertex = entity->ai_location().level_vertex_id();
		row.health = who.entity->conditions().GetHealth();

		if (entity->g_Alive())
			row.flags |= row_alive;
		if ((entity->SpatialComponent->spatial.type & STYPE_VISIBLEFORAI) == STYPE_VISIBLEFORAI)
			row.flags |= row_visible_for_ai;
		if (who.entity->human_being())
			row.flags |= row_human;

		if (who.owner)
		{
			row.community = s32(who.owner->Community());
			row.rank = s32(who.owner->Rank());
			row.reputation = s32(who.owner->Reputation());
		}

		Fvector center;
		entity->Center(center);
		set(row.pos, entity->Position());
		set(row.center, center);
		set(row.eye_pos, center);
		set(row.eye_dir, entity->XFORM().k);

		const CCustomMonster* monster = who.monster;
		if (!monster)
			return;

		row.flags |= row_thinks;
		// Last frame's eye: the bones are not being calculated at this point of the frame
		set(row.eye_pos, monster->eye_matrix.c);
		set(row.eye_dir, monster->eye_matrix.k);
		row.view_range = monster->eye_range;
		row.view_fov = monster->eye_fov;

		if (const CEntityAlive* enemy = monster->memory().enemy().selected())
		{
			row.enemy_id = enemy->ID();
			row.flags |= row_has_enemy;
		}

		if (const CAI_Stalker* stalker = who.stalker)
		{
			if (stalker->wounded())
				row.flags |= row_wounded;
			row.mental = u8(stalker->movement().mental_state());
			row.body = u8(stalker->movement().body_state());
			row.move = u8(stalker->movement().movement_type());
		}
	}

	// The slot of an object, no_slot when it is not one of this frame's living ones
	static u16 slot_of(const npc_frame& frame, const CObject* object)
	{
		if (!object)
			return no_slot;
		const u16 slot = frame.slot_of_id[object->ID()];
		return (slot != no_slot && static_cast<const CObject*>(all_living[members[slot]].entity) == object) ? slot : no_slot;
	}

	// One observer's enemy pairs: what CMemoryManager::update would offer to the enemy manager
	template <typename T>
	static void add_targets(const npc_frame& frame, const xr_vector<T>& objects, bool use_mask, MemorySpace::squad_mask_type mask)
	{
		for (const T& item : objects)
		{
			if (!item.m_enabled)
				continue;
			if (use_mask && !item.m_squad_mask.test(mask))
				continue;
			const u16 slot = slot_of(frame, item.m_object);
			if (slot != no_slot)
				targets.add(slot, item.m_level_time);
		}
	}

	static void collect_enemy_targets(const npc_frame& frame, const living& who)
	{
		CMemoryManager& memory = who.monster->memory();
		MemorySpace::squad_mask_type mask = 0;
		const bool stalker = (who.stalker != nullptr);
		if (stalker)
		{
			// A stalker not yet in its group's list has no memory to read
			CAgentManager* manager = Level().seniority_holder().team(who.entity->g_Team()).squad(who.entity->g_Squad()).group(who.entity->g_Group()).get_agent_manager();
			if (!manager || !manager->member().get_member(who.entity->ID()))
				return;
			mask = manager->member().mask(who.entity->ID());
		}
		if (memory.visual().enabled() && memory.visual().objectsPtr())
			add_targets(frame, *memory.visual().objectsPtr(), stalker, mask);
		add_targets(frame, memory.sound().objects(), stalker, mask);
		add_targets(frame, memory.hit().objects(), stalker, mask);
	}

	// Vision pairs: what the rays of the last turn found
	static void collect_vision_targets(const npc_frame& frame, const living& who)
	{
		who.monster->feel_vision_get(visible);
		for (const CObject* object : visible)
		{
			const u16 slot = slot_of(frame, object);
			if (slot != no_slot)
				targets.add(slot, 0);
		}
	}

	static void build_rows(npc_frame& frame)
	{
		ai_counters::scope counter(ai_counters::snapshot_rows);
		members.clear();
		for (u32 i = 0; i < all_living.size(); ++i)
		{
			if (all_living[i].entity->getDestroy())
				continue;
			frame.rows.emplace_back();
			fill_row(frame.rows.back(), all_living[i]);
			members.push_back(i);
		}
		script_workers::fill_facts(frame.rows.data(), frame.rows.size());
		frame.index_rows();

		const bool graph = !!ai().get_level_graph();
		askable.clear();
		for (const npc_row& row : frame.rows)
			askable.push_back((row.flags & row_alive) && (row.flags & row_visible_for_ai) && graph &&
				ai().level_graph().valid_vertex_id(row.level_vertex));
	}

	// before: the last frame when its pairs may be taken over, or null
	static void build_pairs(npc_frame& frame, const npc_frame* before, int list, u32 interval_ms, bool with_actor, u32 relation_counter)
	{
		std::vector<pair_row>& pairs = frame.pairs[list];
		targets.start(frame.rows.size());
		for (u32 slot = 0; slot < u32(frame.rows.size()); ++slot)
		{
			frame.first_pair[list].push_back(u32(pairs.size()));
			const npc_row& row = frame.rows[slot];
			if (!(row.flags & row_thinks) || !(row.flags & row_alive))
				continue;

			living& who = all_living[members[slot]];
			const bool turn = due(frame.head.time_ms, interval_ms, who.number, who.last_turn[list]);
			if (before && !turn)
			{
				carry_over(frame, *before, list, u16(slot), askable);
				continue;
			}

			if (list == list_enemy)
				collect_enemy_targets(frame, who);
			else
				collect_vision_targets(frame, who);

			targets.take([&](u16 target_slot, u32 time)
			{
				if (target_slot == slot || (!with_actor && frame.rows[target_slot].kind == kind_actor))
					return;
				const living& target = all_living[members[target_slot]];
				const relation_cache::cell& known = relations.get(who.number, target.number, relation_counter, [&](relation_cache::cell& cell)
				{
					ai_counters::scope counter(ai_counters::snapshot_relation);
					cell.relation = s8(who.entity->tfGetRelationType(target.entity));
					// The same call CEnemyManager::useful makes, so a stored answer is that answer
					cell.enemy = who.entity->is_relation_enemy(target.entity) ? 1 : 0;
				});
				pair_row pair;
				memset(&pair, 0, sizeof(pair));
				pair.observer_slot = u16(slot);
				pair.target_slot = target_slot;
				pair.memory_time = time;
				pair.relation = known.relation;
				pair.flags = known.enemy ? u8(pair_relation_enemy) : u8(0);
				refresh_pair(frame, askable, pair);
				pairs.push_back(pair);
			});
		}
		frame.first_pair[list].push_back(u32(pairs.size()));
	}

	// exact: the pairs and relations of this very frame, for the relation test, compare mode and the
	// dump. Otherwise for script workers only: the lists they ask for, an observer's pairs collected
	// again every few frames and taken over from the frame before in between.
	static void build(bool exact)
	{
		std::shared_ptr<npc_frame> frame = frames.take();
		frame->head.frame = Device.dwFrame;
		frame->head.time_ms = Device.dwTimeGlobal;
		frame->head.script_generation = script_generation;
		script_workers::fill_frame_facts(frame->head);
		// Read before the tests: a change during the build then spoils the frame, as it must
		const u32 relation_counter = relation_changes().load(std::memory_order_relaxed);
		// 0 is never the counter's value: relations up to a few frames old are not for the relation test
		frame->head.relation_counter = exact ? relation_counter : 0;

		build_rows(*frame);

		const std::shared_ptr<const npc_frame> last = holder.get();
		const bool same = !exact && last && same_rows(*frame, *last);
		{
			ai_counters::scope counter(ai_counters::snapshot_pairs);
			// A list the last frame did not have, or had for other wishes, is made from nothing
			static worker_wish last_wish;
			for (int list = 0; list < list_count; ++list)
			{
				const u32 interval = wanted_by_workers.interval_ms[list];
				if (list != list_fire && (interval || (exact && list == list_enemy) || dump_wanted))
					build_pairs(*frame, (same && last_wish.interval_ms[list]) ? last.get() : nullptr, list, interval,
					            exact || wanted_by_workers.with_actor, relation_counter);
				else
					frame->first_pair[list].assign(frame->rows.size() + 1, 0);
			}
			last_wish = wanted_by_workers;
		}
		holder.publish(frame);
	}

	static void write_dump(const npc_frame& frame);

	void on_frame_moved()
	{
		// Who reads it this frame?
		const bool workers = wanted_by_workers.any();
		const bool exact = dump_wanted || ((use_relation || ai_compare::enabled) && (enabled || workers));
		if (!exact && !workers)
		{
			// Nobody: nothing may go on using an old picture
			if (holder.get())
				holder.drop();
			return;
		}

		if (!g_pGameLevel || !g_pGameLevel->bReady || Device.Paused())
			return;

		{
			ai_counters::scope counter(ai_counters::snapshot_build);
			build(exact);
		}
		if (dump_wanted)
		{
			dump_wanted = false;
			write_dump(*holder.get());
		}
	}

	std::shared_ptr<const npc_frame> current()
	{
		return holder.get();
	}

	void drop()
	{
		holder.drop();
		ai_compare::reset();
		script_workers::on_level_unload();
	}

	void on_script_reload()
	{
		++script_generation;
		holder.drop();
		ai_compare::reset();
		script_workers::on_script_reload();
	}

	void dump()
	{
		dump_wanted = true;
		Msg("* ai_snapshot: the next frame of a running level will be written here");
	}

	static void write_dump(const npc_frame& frame)
	{
		Msg("* ai_snapshot: frame %u, time %u ms, %u rows, %u enemy pairs, %u vision pairs, %u fire pairs",
		    frame.head.frame, frame.head.time_ms, u32(frame.rows.size()), u32(frame.pairs[list_enemy].size()),
		    u32(frame.pairs[list_vision].size()), u32(frame.pairs[list_fire].size()));

		u32 passed = 0, hostile = 0;
		for (const pair_row& pair : frame.pairs[list_enemy])
		{
			passed += (pair.flags & pair_tests_passed) ? 1 : 0;
			hostile += (pair.flags & pair_relation_enemy) ? 1 : 0;
		}
		Msg("*   enemy pairs: %u hostile, %u would reach the script", hostile, passed);

		for (const npc_row& row : frame.rows)
		{
			const u32 pairs = frame.first_pair[list_enemy][row.slot + 1] - frame.first_pair[list_enemy][row.slot];
			Msg("*   id %5u kind %u flags %02x team %u/%u/%u community %d/%d enemy %5u pos %.1f %.1f %.1f pairs %u",
			    u32(row.id), u32(row.kind), u32(row.flags), u32(row.team), u32(row.squad), u32(row.group),
			    row.community, row.monster_community, u32(row.enemy_id), row.pos[0], row.pos[1], row.pos[2], pairs);
		}
	}
}
