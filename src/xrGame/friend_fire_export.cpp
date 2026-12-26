#include "pch_script.h"
#include "friend_fire_line.h"
#include "script_game_object.h"
#include "GameObject.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "../Include/xrRender/Kinematics.h"
#include <luabind/raw_policy.hpp>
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
		return int(u32(actor->ID()));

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

// npc_friend_in_line(npc, enemy, actor, ids, storage, close, strictly, slack): the same for the script add-on, whose rules
// it takes as numbers (friend_fire_line.h): the id, -1 for nobody, -2 when the script has to look itself (a bone is missing,
// an object in storage the engine does not know as a stalker). storage: db.storage; who has no object there is no friend.
// Everybody's position is read once per frame, as the add-on does it.
namespace
{
	struct line_world
	{
		struct place_of
		{
			u32 frame = 0;
			Fvector position;
		};

		lua_State* L;
		int ids, storage, object_name; // on the stack
		int self;
		CScriptGameObject* npc;
		const shared_str& spine_name;
		const int* all_ids; // lua_near_tables: ids read beforehand, null: one by one

		int id(int i)
		{
			if (all_ids)
				return all_ids[i] == self ? -1 : all_ids[i];
			lua_rawgeti(L, ids, i + 1);
			const int result = lua_type(L, -1) == LUA_TNUMBER ? int(lua_tointeger(L, -1)) : -1;
			lua_pop(L, 1);
			return result == self ? -1 : result;
		}

		int place(int id, Fvector& to)
		{
			static xr_vector<place_of> places;
			if (size_t(id) >= places.size())
			{
				if (id > 1 << 20)
					return friend_fire_line::ask_script;
				places.resize(id + 256);
			}
			place_of& p = places[id];
			if (p.frame != Device.dwFrame)
			{
				CObject* object = Level().Objects.net_Find(id);
				if (!object)
					return in_storage(id) ? friend_fire_line::ask_script : 0;
				p.position = object->Position();
				p.frame = Device.dwFrame;
			}
			to = p.position;
			return 1;
		}

		int spine(int id, Fvector& to)
		{
			if (!in_storage(id))
				return 0;
			CObject* object = Level().Objects.net_Find(id);
			CAI_Stalker* stalker = object ? object->cast_stalker() : nullptr;
			if (!stalker)
				return friend_fire_line::ask_script;
			return friend_spine(npc, stalker->lua_game_object(), spine_name, to);
		}

		// Alive, no enemy, seen: where his spine is
		static int friend_spine(CScriptGameObject* npc, CScriptGameObject* other, const shared_str& name, Fvector& to)
		{
			if (!other || !other->Alive())
				return 0;
			const ALife::ERelationType relation = npc->GetRelationType(other);
			if (!(lua_Number(static_cast<std::underlying_type_t<ALife::ERelationType>>(relation)) < 2) || !npc->CheckObjectVisibility(other))
				return 0;
			return bone(other, name, to) ? 1 : friend_fire_line::ask_script;
		}

		// False if he has no such bone; the scripts then look for others
		static bool bone(CScriptGameObject* object, const shared_str& name, Fvector& to)
		{
			IKinematics* kinematics = PKinematics(object->object().Visual());
			const u16 id = kinematics ? kinematics->LL_BoneID(name) : BI_NONE;
			if (id == BI_NONE)
				return false;
			to = object->bone_position(id, false);
			return true;
		}

		bool in_storage(int id)
		{
			lua_rawgeti(L, storage, id);
			bool there = lua_istable(L, -1);
			if (there)
			{
				lua_pushvalue(L, object_name);
				lua_rawget(L, -2);
				there = !!lua_toboolean(L, -1);
				lua_pop(L, 1);
			}
			lua_pop(L, 1);
			return there;
		}
	};
}

static int npc_friend_in_line(lua_State* L, CScriptGameObject* npc, CScriptGameObject* enemy, CScriptGameObject* actor,
                              const ::luabind::object& ids, const ::luabind::object& storage, double close, bool strictly, double slack)
{
	if (!npc || !enemy || (ids.type() != LUA_TTABLE) || (storage.type() != LUA_TTABLE) || !npc->Alive())
		return friend_fire_line::ask_script;

	static const shared_str hand_name = "bip01_r_finger02";
	static const shared_str spine_name = "bip01_spine";
	Fvector hand, enemy_position, other;
	if (!line_world::bone(npc, hand_name, hand) || !line_world::bone(enemy, spine_name, enemy_position))
		return friend_fire_line::ask_script;

	friend_fire_line::closeness near_by;
	near_by.distance = close;
	near_by.strictly = strictly;
	if (actor)
	{
		const int known = line_world::friend_spine(npc, actor, spine_name, other);
		if (known == friend_fire_line::ask_script)
			return known;
		if (known && friend_fire_line::blocks(hand, enemy_position, other, near_by))
			return int(u32(actor->ID()));
	}

	const int top = lua_gettop(L);
	if (!lua_checkstack(L, 8))
		return friend_fire_line::ask_script;
	lua_pushliteral(L, "object");
	const int count = int(lua_objlen(L, 4));
	static xr_vector<int> numbers; // one thread at a time is in the scripts' state, and nothing below comes back here
	const bool at_once = ::luabind::detail::near_tables && count > 0;
	if (at_once)
	{
		if (numbers.size() < size_t(count))
			numbers.resize(count + 64);
		luaJIT_getints(L, 4, count, numbers.data(), -1);
	}
	// the arguments ids and storage
	line_world world{L, 4, 5, top + 1, int(u32(npc->ID())), npc, spine_name, at_once ? numbers.data() : nullptr};
	const int found = friend_fire_line::first_in_line(hand, enemy_position, near_by, slack, count, world);
	lua_settop(L, top);
	return found;
}

#pragma optimize("s",on)
void friend_fire_register(lua_State* L)
{
	module(L)
	[
		def("npc_friend_in_fire_line", &npc_friend_in_fire_line),
		def("npc_friend_in_line", &npc_friend_in_line, raw<1>())
	];
}
