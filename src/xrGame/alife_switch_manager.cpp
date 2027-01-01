////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_switch_manager.cpp
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator switch manager
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "alife_switch_manager.h"
#include "xrServer_Objects_ALife.h"
#include "alife_graph_registry.h"
#include "alife_object_registry.h"
#include "alife_schedule_registry.h"
#include "game_level_cross_table.h"
#include "xrserver.h"
#include "Level.h"
#include "CustomMonster.h"
#include "ai_space.h"
#include "level_graph.h"
#include "Actor.h"
#include "../xrCDB/world_pager.h"

#ifdef DEBUG
#	include "level.h"
#endif // DEBUG

using namespace ALife;

struct remove_non_alife_controlled_predicate
{
	xrServer* m_server;

	IC remove_non_alife_controlled_predicate(xrServer* server)
	{
		VERIFY(server);
		m_server = server;
	}

	IC bool operator()(const ALife::_OBJECT_ID& id) const
	{
		CSE_Abstract* object = m_server->game->get_entity_from_eid(id);
		return (!object || !object->m_bALifeControl);
	}
};

CALifeSwitchManager::~CALifeSwitchManager()
{
}

void CALifeSwitchManager::add_online(CSE_ALifeDynamicObject* object, bool update_registries)
{
	START_PROFILE("ALife/switch/add_online", PROF_CAT(AI))
		VERIFY((ai().game_graph().vertex(object->m_tGraphID)->level_id() == graph().level().level_id()));

		object->m_bOnline = true;

		NET_Packet tNetPacket;
		CSE_Abstract* l_tpAbstract = smart_cast<CSE_Abstract*>(object);
		server().entity_Destroy(l_tpAbstract);
		object->s_flags.or(M_SPAWN_UPDATE);
		ClientID clientID;
		clientID.set(server().GetServerClient() ? server().GetServerClient()->ID.value() : 0);
		server().Process_spawn(tNetPacket, clientID,FALSE, l_tpAbstract);
		object->s_flags.and(u16(-1) ^ M_SPAWN_UPDATE);

		//Alundaio: Knowing last object to spawn can be very useful to debugging
		if (Core.isDebug())
			Msg("[LSS] Spawning object [%s][%s][%d]", object->name_replace(), *object->s_name, object->ID);

		//Alundaio: Workaround for crash with corpses that end up outside AI map
		//R_ASSERT2(!object->used_ai_locations() || ai().level_graph().valid_vertex_id(object->m_tNodeID), make_string("Invalid vertex for object %s", object->name_replace()));

		object->add_online(update_registries);
	STOP_PROFILE
}

void CALifeSwitchManager::remove_online(CSE_ALifeDynamicObject* object, bool update_registries)
{
	START_PROFILE("ALife/switch/remove_online", PROF_CAT(AI))
		object->m_bOnline = false;

		// Drop client-only children (m_bALifeControl=false, e.g. an online npc's
		// bolt): they aren't in objects(), so add_offline_impl can't handle them.
		m_saved_chidren = object->children;
		m_saved_chidren.erase(
			std::remove_if(
				m_saved_chidren.begin(),
				m_saved_chidren.end(),
				remove_non_alife_controlled_predicate(&server())
			),
			m_saved_chidren.end()
		);

		// net_update_when_changed: an NPC or monster whose last copy was left out writes its record once more
		// before it goes, so that the offline one begins where the online one stood
		if (g_pGameLevel)
			if (CCustomMonster* const monster = smart_cast<CCustomMonster*>(Level().Objects.net_Find(object->ID)))
				if (monster->net_export_left_out() && monster->net_Relevant() && !monster->getDestroy())
				{
					monster->net_export_forget();
					server().Update_from_object(monster, object);
				}

		server().Perform_destroy(object, net_flags(TRUE,TRUE));
		VERIFY(object->children.empty());

		_OBJECT_ID object_id = object->ID;
		object->ID = server().PerformIDgen(object_id);

#ifdef DEBUG
	if (psAI_Flags.test(aiALife))
		Msg						("[LSS] Destroying object [%s][%s][%d]",object->name_replace(),*object->s_name,object->ID);
#endif

		object->add_offline(m_saved_chidren, update_registries);
	STOP_PROFILE
}

bool CALifeSwitchManager::ground_ready(CSE_ALifeDynamicObject* object)
{
	static const bool nobody_waits = strstr(Core.Params, "-rsg_ai_nowait") != nullptr; // tests: how it is without
	const CLevelGraph& nodes = ai().level_graph();
	CDB::WorldAi* const world = nodes.world();
	// While a game loads, the ground comes before each body (CLevel::ensure_world_pages). g_actor and not Actor(): that one asks
	// for the game type, and in CLevel::net_start2 the first switch runs before the level has its game
	if (!world || !world->used() || nobody_waits || !g_pGameLevel || !g_actor || Device.dwPrecacheFrame)
		return (true);

	xr_vector<CSE_ALifeCreatureAbstract*> who;
	const auto add = [&who](CSE_ALifeDynamicObject* one)
	{
		CSE_ALifeCreatureAbstract* const creature = smart_cast<CSE_ALifeCreatureAbstract*>(one);
		if (creature && !creature->m_bOnline && creature->g_Alive() && !smart_cast<CSE_ALifeCreatureActor*>(one))
			who.push_back(creature);
	};
	if (const CSE_ALifeOnlineOfflineGroup* const squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(object))
		for (const auto& member : squad->squad_members())
			add(member.second);
	else
		add(object);
	if (who.empty())
		return (true);

	std::vector<Fvector> at;
	for (const auto* const creature : who)
		at.push_back(creature->o_Position);
	typedef CDB::WorldAiReply::Is Is;
	const CDB::WorldAiReply reply = world->ask(object->ID, at, Device.dwFrame);
	if (reply.news)
		Msg("%s[RSG-WORLD] event=%s object=%s id=%u at=%.1f,%.1f,%.1f distance=%.0f frame=%u waited=%u", reply.is == Is::full ? "! " : "",
			reply.is == Is::full ? "online_full" : reply.is == Is::ready ? "online_ready" : "online_wait", object->name_replace(), u32(object->ID),
			VPUSH(at.front()), graph().actor()->o_Position.distance_to_xz(at.front()), Device.dwFrame, reply.waited);
	if (reply.is != Is::ready)
	{
		m_waits_for_ground = true;
		return (false);
	}

	// Now it is known where one can stand: not in a wall and not under the ground. On a floor above it stays there
	for (auto* const creature : who)
	{
		Fvector& position = creature->o_Position;
		if (!nodes.valid_vertex_position(position))
			continue;
		const u32 id = nodes.vertex(creature->m_tNodeID, position);
		if (!nodes.valid_vertex_id(id))
			continue;
		if (!nodes.inside(id, position))
		{
			const Fvector free_point = nodes.vertex_position(id);
			if (free_point.distance_to_xz(position) > 30.f)
				continue;
			position = free_point;
		}
		creature->m_tNodeID = id;
		position.y = _max(position.y, nodes.vertex_plane_y(id, position.x, position.z));
	}
	return (true);
}

void CALifeSwitchManager::switch_online(CSE_ALifeDynamicObject* object)
{
	START_PROFILE("ALife/switch/switch_online", PROF_CAT(AI))
#ifdef DEBUG
//	if (psAI_Flags.test(aiALife))
		Msg						("[LSS][%d] Going online [%d][%s][%d] ([%f][%f][%f] : [%f][%f][%f]), on '%s'",Device.dwFrame,Device.dwTimeGlobal,object->name_replace(), object->ID,VPUSH(graph().actor()->o_Position),VPUSH(object->o_Position), "*SERVER*");
#endif
		object->switch_online();
	STOP_PROFILE
}

void CALifeSwitchManager::switch_offline(CSE_ALifeDynamicObject* object)
{
	START_PROFILE("ALife/switch/switch_offline", PROF_CAT(AI))
#ifdef DEBUG
//	if (psAI_Flags.test(aiALife))
		Msg							("[LSS][%d] Going offline [%d][%s][%d] ([%f][%f][%f] : [%f][%f][%f]), on '%s'",Device.dwFrame,Device.dwTimeGlobal,object->name_replace(), object->ID,VPUSH(graph().actor()->o_Position),VPUSH(object->o_Position), "*SERVER*");
#endif
		object->switch_offline();
	STOP_PROFILE
}

bool CALifeSwitchManager::synchronize_location(CSE_ALifeDynamicObject* I)
{
	START_PROFILE("ALife/switch/synchronize_location", PROF_CAT(AI))
#ifdef DEBUG
	VERIFY3					(ai().level_graph().level_id() == ai().game_graph().vertex(I->m_tGraphID)->level_id(),*I->s_name,I->name_replace());
	if (!I->children.empty()) {
		u32					size = I->children.size();
		ALife::_OBJECT_ID	*test = (ALife::_OBJECT_ID*)_alloca(size*sizeof(ALife::_OBJECT_ID));
		Memory.mem_copy		(test,&*I->children.begin(),size*sizeof(ALife::_OBJECT_ID));
		std::sort			(test,test + size);
		for (u32 i=1; i<size; ++i) {
			VERIFY3			(test[i - 1] != test[i],"Child is registered twice in the child list",(*I).name_replace());
		}
	}
#endif // DEBUG

		// check if we do not use ai locations
		if (!I->used_ai_locations())
			return (true);

		// check if we are not attached
		if (0xffff != I->ID_Parent)
			return (true);

		// check if we are not online and have an invalid level vertex id
		if (!I->m_bOnline && !ai().level_graph().valid_vertex_id(I->m_tNodeID))
			return (true);

		return ((*I).synchronize_location());
	STOP_PROFILE
}

void CALifeSwitchManager::try_switch_online(CSE_ALifeDynamicObject* I)
{
	START_PROFILE("ALife/switch/try_switch_online", PROF_CAT(AI))
		// so, the object is offline
		// checking if the object is not attached
		if (0xffff != I->ID_Parent)
		{
			// so, object is attached
			// checking if parent is offline too
#ifdef DEBUG
		if (psAI_Flags.test(aiALife)) {
			CSE_ALifeCreatureAbstract	*l_tpALifeCreatureAbstract = smart_cast<CSE_ALifeCreatureAbstract*>(objects().object(I->ID_Parent));
			if (l_tpALifeCreatureAbstract && (l_tpALifeCreatureAbstract->get_health() < EPS_L))
				Msg				("! uncontrolled situation [%d][%d][%s][%f]",I->ID,I->ID_Parent,l_tpALifeCreatureAbstract->name_replace(),l_tpALifeCreatureAbstract->get_health());
			VERIFY2				(!l_tpALifeCreatureAbstract || (l_tpALifeCreatureAbstract->get_health() >= EPS_L),"Parent online, item offline...");
			if (objects().object(I->ID_Parent)->m_bOnline)
				Msg				("! uncontrolled situation [%d][%d][%s][%f]",I->ID,I->ID_Parent,l_tpALifeCreatureAbstract->name_replace(),l_tpALifeCreatureAbstract->get_health());
		}
		VERIFY2					(!objects().object(I->ID_Parent)->m_bOnline,"Parent online, item offline...");
#endif
			return;
		}
#ifdef DEBUG
		VERIFY2(
			(
				ai().game_graph().vertex(I->m_tGraphID)->level_id()
				!=
				ai().level_graph().level_id()
			) ||
			!Level().Objects.net_Find(I->ID) ||
			Level().Objects.dump_all_objects(),
			make_string("frame [%d] time [%d] object [%s] with id [%d] is offline, but is on the level",Device.dwFrame,
				Device.dwTimeGlobal,I->name_replace(),I->ID)
		);
#endif
		m_waits_for_ground = false;
		I->try_switch_online();

		// What a save holds for the online object is kept for one that only waits
		if (!I->m_bOnline && !m_waits_for_ground && !I->keep_saved_data_anyway())
			I->clear_client_data();

	STOP_PROFILE
}

void CALifeSwitchManager::try_switch_offline(CSE_ALifeDynamicObject* I)
{
	START_PROFILE("ALife/switch/try_switch_offline", PROF_CAT(AI))
		// checking if the object is not attached
		if (0xffff != I->ID_Parent)
		{
#ifdef DEBUG
		// checking if parent is online too
		CSE_ALifeCreatureAbstract	*l_tpALifeCreatureAbstract = smart_cast<CSE_ALifeCreatureAbstract*>(objects().object(I->ID_Parent));
		if (l_tpALifeCreatureAbstract && (l_tpALifeCreatureAbstract->get_health() < EPS_L))
			Msg				("! uncontrolled situation [%d][%d][%s][%f]",I->ID,I->ID_Parent,l_tpALifeCreatureAbstract->name_replace(),l_tpALifeCreatureAbstract->get_health());

		VERIFY2				(!smart_cast<CSE_ALifeCreatureAbstract*>(objects().object(I->ID_Parent)) || (smart_cast<CSE_ALifeCreatureAbstract*>(objects().object(I->ID_Parent))->get_health() >= EPS_L),"Parent offline, item online...");

		if (!objects().object(I->ID_Parent)->m_bOnline)
			Msg				("! uncontrolled situation [%d][%d][%s][%f]",I->ID,I->ID_Parent,l_tpALifeCreatureAbstract->name_replace(),l_tpALifeCreatureAbstract->get_health());

		VERIFY2				(objects().object(I->ID_Parent)->m_bOnline,"Parent offline, item online...");
#endif
			return;
		}

		I->try_switch_offline();
	STOP_PROFILE
}

void CALifeSwitchManager::switch_object(CSE_ALifeDynamicObject* I)
{
	if (I->redundant())
	{
		release(I);
		return;
	}

	if (!synchronize_location(I))
		return;

	if (I->m_bOnline)
		try_switch_offline(I);
	else
		try_switch_online(I);

	if (I->redundant())
		release(I);
}
