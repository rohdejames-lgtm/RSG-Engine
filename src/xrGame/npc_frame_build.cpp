#include "stdafx.h"
#include "npc_snapshot.h"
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
	int wanted_by_workers = 0;

	static npc_frame_holder holder;
	static u32 script_generation = 1;

	using namespace npc_frame_space;

	static void set(float* to, const Fvector& from)
	{
		to[0] = from.x;
		to[1] = from.y;
		to[2] = from.z;
	}

	static void fill_row(npc_row& row, const CEntityAlive* entity)
	{
		memset(&row, 0, sizeof(row));
		row.id = entity->ID();
		row.spawn_serial = entity->spawn_time();
		row.team = u8(entity->g_Team());
		row.squad = u8(entity->g_Squad());
		row.group = u8(entity->g_Group());
		row.enemy_id = 0xffff;
		row.community = -1;
		row.monster_community = entity->monster_community ? s32(entity->monster_community->index()) : -1;
		row.level_vertex = entity->ai_location().level_vertex_id();
		row.health = entity->conditions().GetHealth();

		if (entity->g_Alive())
			row.flags |= row_alive;
		if ((entity->SpatialComponent->spatial.type & STYPE_VISIBLEFORAI) == STYPE_VISIBLEFORAI)
			row.flags |= row_visible_for_ai;
		if (entity->human_being())
			row.flags |= row_human;

		if (const CInventoryOwner* owner = smart_cast<const CInventoryOwner*>(entity))
		{
			row.community = s32(owner->Community());
			row.rank = s32(owner->Rank());
			row.reputation = s32(owner->Reputation());
		}

		Fvector center;
		entity->Center(center);
		set(row.pos, entity->Position());
		set(row.center, center);
		set(row.eye_pos, center);
		set(row.eye_dir, entity->XFORM().k);

		if (smart_cast<const CActor*>(entity))
			row.kind = kind_actor;

		const CCustomMonster* monster = smart_cast<const CCustomMonster*>(entity);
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

		if (const CAI_Stalker* stalker = smart_cast<const CAI_Stalker*>(entity))
		{
			row.kind = kind_stalker;
			if (stalker->wounded())
				row.flags |= row_wounded;
			row.mental = u8(stalker->movement().mental_state());
			row.body = u8(stalker->movement().body_state());
			row.move = u8(stalker->movement().movement_type());
		}
		else if (smart_cast<const CBaseMonster*>(entity))
			row.kind = kind_monster;
	}

	// One observer's enemy pairs: what CMemoryManager::update would offer to the
	// enemy manager, each target once.
	struct pair_builder
	{
		npc_frame& frame;
		xr_vector<u32> seen; // per target slot: observer slot + 1 when already added
		xr_vector<u32> where; // per target slot: index of that pair

		template <typename T>
		void add(u16 observer_slot, const xr_vector<T>& objects, bool use_mask, MemorySpace::squad_mask_type mask)
		{
			for (const T& item : objects)
			{
				if (!item.m_enabled)
					continue;
				if (use_mask && !item.m_squad_mask.test(mask))
					continue;
				if (!item.m_object || item.m_object->getDestroy())
					continue;
				if (!smart_cast<const CEntityAlive*>(item.m_object))
					continue;

				const u16 target_slot = frame.slot_of_id[item.m_object->ID()];
				if (target_slot == no_slot || target_slot == observer_slot)
					continue;

				std::vector<pair_row>& pairs = frame.pairs[list_enemy];
				if (seen[target_slot] == u32(observer_slot) + 1)
				{
					// In several memories: the newest notice counts
					pair_row& known = pairs[where[target_slot]];
					known.memory_time = _max(known.memory_time, item.m_level_time);
					continue;
				}
				seen[target_slot] = u32(observer_slot) + 1;
				where[target_slot] = u32(pairs.size());

				pair_row pair;
				memset(&pair, 0, sizeof(pair));
				pair.observer_slot = observer_slot;
				pair.target_slot = target_slot;
				pair.memory_time = item.m_level_time;
				pairs.push_back(pair);
			}
		}
	};

	static void test_pair(const npc_frame& frame, pair_row& pair, const CEntityAlive* observer, const CEntityAlive* target, bool graph)
	{
		const npc_row& from = frame.rows[pair.observer_slot];
		const npc_row& to = frame.rows[pair.target_slot];
		const float dx = from.pos[0] - to.pos[0], dy = from.pos[1] - to.pos[1], dz = from.pos[2] - to.pos[2];
		pair.dist = _sqrt(dx * dx + dy * dy + dz * dz);
		pair.relation = s8(observer->tfGetRelationType(target));
		// The same call CEnemyManager::useful makes, so a stored answer is that answer
		if (observer->is_relation_enemy(target))
			pair.flags |= pair_relation_enemy;
		if ((pair.flags & pair_relation_enemy) && (to.flags & row_alive) && (to.flags & row_visible_for_ai) &&
			graph && ai().level_graph().valid_vertex_id(to.level_vertex))
			pair.flags |= pair_tests_passed;
	}

	static void build()
	{
		const int level = _max(enabled, wanted_by_workers);
		std::shared_ptr<npc_frame> frame = std::make_shared<npc_frame>();
		frame->head.frame = Device.dwFrame;
		frame->head.time_ms = Device.dwTimeGlobal;
		frame->head.script_generation = script_generation;
		script_workers::fill_frame_facts(frame->head);
		// Read before the tests: a change during the build then spoils the frame, as it must
		frame->head.relation_counter = relation_changes().load(std::memory_order_relaxed);

		// Rows
		xr_vector<const CEntityAlive*> objects;
		const u32 object_count = Level().Objects.o_count();
		for (u32 i = 0; i < object_count; ++i)
		{
			CObject* object = Level().Objects.o_get_by_iterator(i);
			if (!object || object->getDestroy())
				continue;
			const CEntityAlive* entity = smart_cast<const CEntityAlive*>(object);
			if (!entity)
				continue;
			npc_row row;
			fill_row(row, entity);
			script_workers::fill_facts(row);
			frame->rows.push_back(row);
			objects.push_back(entity);
		}
		frame->finish(); // slots are known from here on

		// Enemy pairs
		pair_builder builder = {*frame};
		builder.seen.assign(frame->rows.size(), 0);
		builder.where.assign(frame->rows.size(), 0);
		const bool graph = !!ai().get_level_graph();
		xr_vector<CObject*> visible;

		for (u32 slot = 0; slot < u32(objects.size()); ++slot)
		{
			const npc_row& row = frame->rows[slot];
			if (!(row.flags & row_thinks) || !(row.flags & row_alive))
				continue;

			// Only read, as everything here; the engine's getters are not const
			CCustomMonster* monster = const_cast<CCustomMonster*>(smart_cast<const CCustomMonster*>(objects[slot]));
			CMemoryManager& memory = monster->memory();

			MemorySpace::squad_mask_type mask = 0;
			const bool stalker = (row.kind == kind_stalker);
			if (stalker)
			{
				// A stalker not yet in its group's list has no memory to read
				CAgentManager* manager = Level().seniority_holder().team(monster->g_Team()).squad(monster->g_Squad()).group(monster->g_Group()).get_agent_manager();
				if (!manager || !manager->member().get_member(row.id))
					continue;
				mask = manager->member().mask(row.id);
			}

			const u32 first = u32(frame->pairs[list_enemy].size());
			if (memory.visual().enabled() && memory.visual().objectsPtr())
				builder.add(u16(slot), *memory.visual().objectsPtr(), stalker, mask);
			builder.add(u16(slot), memory.sound().objects(), stalker, mask);
			builder.add(u16(slot), memory.hit().objects(), stalker, mask);

			for (u32 i = first; i < u32(frame->pairs[list_enemy].size()); ++i)
			{
				pair_row& pair = frame->pairs[list_enemy][i];
				test_pair(*frame, pair, monster, objects[pair.target_slot], graph);
			}

			if (level < 2)
				continue;

			// Vision pairs: what the rays of the last turn found
			monster->feel_vision_get(visible);
			for (CObject* object : visible)
			{
				const u16 target_slot = frame->slot_of_id[object->ID()];
				if (target_slot == no_slot || target_slot == slot || objects[target_slot] != object)
					continue;
				pair_row pair;
				memset(&pair, 0, sizeof(pair));
				pair.observer_slot = u16(slot);
				pair.target_slot = target_slot;
				frame->pairs[list_vision].push_back(pair);
				test_pair(*frame, frame->pairs[list_vision].back(), monster, objects[target_slot], graph);
			}
		}

		frame->finish();
		holder.publish(frame);
	}

	void on_frame_moved()
	{
		if (!enabled && !wanted_by_workers)
		{
			// Switched off: nothing may go on using an old picture
			if (holder.get())
				holder.drop();
			return;
		}

		if (!g_pGameLevel || !g_pGameLevel->bReady || Device.Paused())
			return;

		ai_counters::scope counter(ai_counters::snapshot_build);
		build();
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
		std::shared_ptr<const npc_frame> frame = holder.get();
		if (!frame)
		{
			Msg("* ai_snapshot: no frame (ai_snapshot is %d, a level must be running)", enabled);
			return;
		}

		Msg("* ai_snapshot: frame %u, time %u ms, %u rows, %u enemy pairs, %u vision pairs, %u fire pairs",
		    frame->head.frame, frame->head.time_ms, u32(frame->rows.size()), u32(frame->pairs[list_enemy].size()),
		    u32(frame->pairs[list_vision].size()), u32(frame->pairs[list_fire].size()));

		u32 passed = 0, hostile = 0;
		for (const pair_row& pair : frame->pairs[list_enemy])
		{
			passed += (pair.flags & pair_tests_passed) ? 1 : 0;
			hostile += (pair.flags & pair_relation_enemy) ? 1 : 0;
		}
		Msg("*   enemy pairs: %u hostile, %u would reach the script", hostile, passed);

		for (const npc_row& row : frame->rows)
		{
			const u32 pairs = frame->first_pair[list_enemy][row.slot + 1] - frame->first_pair[list_enemy][row.slot];
			Msg("*   id %5u kind %u flags %02x team %u/%u/%u community %d/%d enemy %5u pos %.1f %.1f %.1f pairs %u",
			    u32(row.id), u32(row.kind), u32(row.flags), u32(row.team), u32(row.squad), u32(row.group),
			    row.community, row.monster_community, u32(row.enemy_id), row.pos[0], row.pos[1], row.pos[2], pairs);
		}
	}
}
