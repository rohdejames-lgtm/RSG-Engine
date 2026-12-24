////////////////////////////////////////////////////////////////////////////
//	Module 		: ai_stalker_feel.cpp
//	Created 	: 25.02.2003
//  Modified 	: 25.02.2003
//	Author		: Dmitriy Iassenev
//	Description : Feelings for monster "Stalker"
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "ai_stalker.h"
#include "../../inventory_item.h"
#include "../../memory_manager.h"
#include "../../visual_memory_manager.h"
#include "../../sight_manager.h"
#include "../../stalker_movement_manager_smart_cover.h"
#include "../../stalker_animation_manager.h"
#include "CustomZone.h"

#ifdef DEBUG
#	include "../../ai_debug.h"
	extern Flags32 psAI_Flags;
#endif // DEBUG

bool CAI_Stalker::feel_vision_isRelevant(CObject* O)
{
	if (!g_Alive())
		return false;
	if (!O || (!O->cast_entity_alive() && !O->cast_inventory_item()))
		return (false);
	//	if (E && (E->g_Team() == g_Team()))			return false;
	return (true);
}

// ai_sense_batch: feel_vision_isRelevant above only casts and reads. update_range_fov asks a script for a
// stalker on a mounted gun (CWeaponStatMgun::OverrideRangeFOV), so that one keeps its query inside its update
bool CAI_Stalker::sense_query_safe()
{
#ifdef HOLDERCUSTOM_NEW
	if (Holder())
		return false;
#endif
	return true;
}

void CAI_Stalker::renderable_Render(IDSGraphManager* DM)
{
	inherited::renderable_Render(DM);

	if (!already_dead())
		CInventoryOwner::renderable_Render(DM);

#ifdef DEBUG
	if (g_Alive()) {
		if (psAI_Flags.test(aiAnimationStats))
			animation().add_animation_stats	();
	}
#endif // DEBUG
}

void CAI_Stalker::Exec_Look(float dt)
{
	sight().Exec_Look(dt);
}

bool CAI_Stalker::bfCheckForNodeVisibility(u32 dwNodeID, bool bIfRayPick)
{
	return (memory().visual().visible(dwNodeID, movement().m_head.current.yaw, ffGetFov()));
}

// The touch tests run for everything within reach, twice an update for what is touched already. They ask the object for its
// class (cast_...()) instead of searching its class tree by name; the answers are the same
extern BOOL g_ai_die_in_anomaly;
bool CAI_Stalker::feel_touch_contact(CObject* O)
{
	if (!m_take_items_enabled && O->cast_inventory_item())
		return (false);

	if (O == this)
		return (false);

	if (!inherited::feel_touch_contact(O))
		return (false);

	CGameObject* game_object = O->cast_game_object();
	if (!game_object)
		return (false);

	// demonized: add g_ai_die_in_anomaly == 0 and m_enable_anomalies_pathfinding check
	// when 0 - disable pathfinding around anomaly
	if (!(g_ai_die_in_anomaly || m_enable_anomalies_pathfinding)) {
		CCustomZone* sr = O->cast_custom_zone();
		if (sr && (sr->SpatialComponent->spatial.type & STYPE_VISIBLEFORAI)) {
			return false;
		}
	}

	return (game_object->feel_touch_on_contact(this));
}

bool CAI_Stalker::feel_touch_on_contact(CObject* O)
{
	VERIFY(O != this);

	if ((O->SpatialComponent->spatial.type | STYPE_VISIBLEFORAI) != O->SpatialComponent->spatial.type)
		return (false);

	// demonized: add g_ai_die_in_anomaly == 0 and m_enable_anomalies_damage check
	// when 0 - prevent any damage from anomalies
	if (!(g_ai_die_in_anomaly || m_enable_anomalies_damage)) {
		CCustomZone* sr = O->cast_custom_zone();
		if (sr) {
			return false;
		}
	}

	return (inherited::feel_touch_on_contact(O));
}

void CAI_Stalker::feel_touch_delete(CObject* O)
{
	ignored_touched_objects_type::iterator i = std::find(m_ignored_touched_objects.begin(),
	                                                     m_ignored_touched_objects.end(), O);
	if (i == m_ignored_touched_objects.end())
		return;

	m_ignored_touched_objects.erase_fast(i);
}
