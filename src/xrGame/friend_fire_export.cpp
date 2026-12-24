#include "pch_script.h"
#include "friend_fire_line.h"
#include "script_game_object.h"
#include "GameObject.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "../Include/xrRender/Kinematics.h"
#include <type_traits>

using namespace luabind;

// npc_friend_in_fire_line(npc, enemy, actor, ids): the id of the first one of actor and the online
// stalkers in the table ids who is alive, no enemy of npc, seen by npc and in the way between npc's
// hand and the enemy; -1 if there is none. The same answer as check_all_in_los of rx_ff.script,
// which it is made for (examples/friend_in_fire_line).

// utils_obj.safe_bone_pos: a missing bone gives the root bone
static Fvector bone_position(CScriptGameObject* object, const shared_str& name)
{
	IKinematics* kinematics = PKinematics(object->object().Visual());
	return object->bone_position(u16(kinematics ? kinematics->LL_BoneID(name) : BI_NONE), false);
}

// The geometry goes first, it is the cheapest; none of the tests changes anything
static bool in_fire_line(CScriptGameObject* npc, const Fvector& hand, const Fvector& enemy, CScriptGameObject* other,
                         const shared_str& spine)
{
	if (!friend_fire_line::blocks(hand, enemy, bone_position(other, spine)))
		return false;

	if (!other->Alive())
		return false;

	// Compared as the number the script gets
	const ALife::ERelationType relation = npc->GetRelationType(other);
	if (!(lua_Number(static_cast<std::underlying_type_t<ALife::ERelationType>>(relation)) < 2))
		return false;

	return npc->CheckObjectVisibility(other);
}

static int npc_friend_in_fire_line(CScriptGameObject* npc, CScriptGameObject* enemy, CScriptGameObject* actor,
                                   const ::luabind::object& ids)
{
	if (!npc || !enemy)
		return -1;

	static const shared_str hand_name = "bip01_r_finger02";
	static const shared_str spine_name = "bip01_spine";

	const Fvector hand = bone_position(npc, hand_name);
	const Fvector enemy_position = bone_position(enemy, spine_name);

	if (actor && in_fire_line(npc, hand, enemy_position, actor, spine_name))
		return actor->ID();

	if (ids.type() != LUA_TTABLE)
		return -1;

	lua_State* L = ids.lua_state();
	ids.pushvalue();
	const int table = lua_gettop(L);
	const int count = int(lua_objlen(L, table));
	const xr_object_id self = npc->ID();
	int found = -1;
	for (int i = 1; (i <= count) && (found < 0); ++i)
	{
		lua_rawgeti(L, table, i);
		const bool number = lua_type(L, -1) == LUA_TNUMBER;
		const xr_object_id id = number ? xr_object_id::from_number(lua_tonumber(L, -1)) : xr_object_id::invalid();
		lua_pop(L, 1);
		if (!number || (id == self))
			continue;

		CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(Level().Objects.net_Find(id));
		if (stalker && in_fire_line(npc, hand, enemy_position, stalker->lua_game_object(), spine_name))
			found = id;
	}
	lua_settop(L, table - 1);
	return found;
}

#pragma optimize("s",on)
void friend_fire_register(lua_State* L)
{
	module(L)
	[
		def("npc_friend_in_fire_line", &npc_friend_in_fire_line)
	];
}
