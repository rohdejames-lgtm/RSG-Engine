#include "pch_script.h"
#include "script_trace_calls.h"
#include "script_game_object.h"
#include "script_game_object_impl.h"
#include "script_entity.h"
#include "ai_space.h"
#include "script_engine.h"
#include "ai_object_location.h"
#include "ai/stalker/ai_stalker.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_animation_manager.h"
#include "memory_manager.h"
#include "visual_memory_manager.h"
#include "actor.h"
#include "actor_memory.h"
#include "InventoryOwner.h"
#include "inventory.h"
#include "inventory_item.h"
#include "attachable_item.h"
#include "character_info.h"
#include "entitycondition.h"
#include "Torch.h"
#include "Weapon.h"
#include "WeaponStatMgun.h"
#include "level.h"
#include "alife_simulator.h"
#include "script_sound.h"
#include "../xrEngine/IGame_Persistent.h"
#include "../xrEngine/Environment.h"
#include <algorithm>

// The functions of the engine that compiled Lua code calls by itself, see script_trace_calls.h.
//
// Every one was followed to its end in the C++: it reads, writes nothing (also no value computed on demand), logs
// nothing and runs no Lua, for the objects the helper lets through. For all others the function itself logs or answers
// a default, so the helper has no answer. The line above a helper says what the function reads.
//
// Not in the table, although a name looks like it:
//   relation                   remembers the answer (relation_cache.h)
//   has_info                   makes a shared_str of the text: a new text stays in the container of texts for good. And
//                              nearly all scripts ask alife():has_info(0, ...), where alife() creates a userdata
//   id of server objects, squad members   properties of some sixty classes, each script class derived from them included
//   playing of particles       asks the render's object
//   weapon_strapped, _unstrapped, is_weapon_going_to_be_strapped   the first two set the strap mode of the weapon
//   best_enemy, active_item, parent, position, object_by_id ...    create a userdata
//   get_luminocity_hemi        creates the light record of the object; get_luminocity does too, see there
//   section_exist, r_string ...   the ini functions may load a file, and keep what they read

// console variable: 0 as before, 1 on, 2 the interpreter calls the functions and the helpers are compared with them
int lua_trace_engine_calls = 0;

u32 get_time_hours(); // level_script.cpp
u32 get_time_minutes();
bool custom_monster_is_turning(CCustomMonster* monster); // script_game_object4.cpp

namespace script_trace_calls
{
namespace
{
using object = const CScriptGameObject*;

// Null as well for an object that is gone or not of this class
template <class T>
T* as(object o)
{
	CGameObject* const game_object = o ? o->live_object() : nullptr;
	return game_object ? smart_cast<T*>(game_object) : nullptr;
}

template <>
CGameObject* as<CGameObject>(object o)
{
	return o ? o->live_object() : nullptr;
}

// CObject::m_net_id
number id(object o)
{
	const CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	return e->ID().value();
}

// CGameObject::m_script_clsid
number clsid(object o)
{
	const CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	return e->clsid();
}

// shared_str CObject::NameSection. The texts of shared_str are never freed while the game runs
text section(object o)
{
	const CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	return e->cNameSect_str();
}

// shared_str CObject::NameObject
text name(object o)
{
	const CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	return e->cName().c_str();
}

// CAI_ObjectLocation::m_level_vertex_id
number level_vertex_id(object o)
{
	const CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	return e->ai_location().level_vertex_id();
}

// The two positions (npc_distance_to and npc_distance_to_sqr, script_help_export.cpp)
number distance_to(object o, object other)
{
	const CGameObject *const a = as<CGameObject>(o), *const b = as<CGameObject>(other);
	if (!a || !b) return no_answer();
	return a->Position().distance_to(b->Position());
}

number distance_to_sqr(object o, object other)
{
	const CGameObject *const a = as<CGameObject>(o), *const b = as<CGameObject>(other);
	if (!a || !b) return no_answer();
	return a->Position().distance_to_sqr(b->Position());
}

// CLightTrack::approximate. The function creates a missing light record, so without one there is only an answer if the
// object must not have one
number get_luminocity(object o)
{
	CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	IRender_ObjectSpecific* const light = e->renderable.pROS.load(std::memory_order_acquire); // drawing may be making it now
	if (!light)
	{
		if (e->renderable.pROS_Allowed) return no_answer();
		return 0.f;
	}
	return light->get_luminocity();
}

// CEntityCondition::m_fHealth
yes_no alive(object o)
{
	const CEntity* const e = as<CEntity>(o);
	if (!e) return no_answer();
	return !!e->g_Alive();
}

// CEntity::id_Team, id_Squad, id_Group
number team(object o)
{
	const CEntity* const e = as<CEntity>(o);
	if (!e) return no_answer();
	return e->g_Team();
}

number squad(object o)
{
	const CEntity* const e = as<CEntity>(o);
	if (!e) return no_answer();
	return e->g_Squad();
}

number group(object o)
{
	const CEntity* const e = as<CEntity>(o);
	if (!e) return no_answer();
	return e->g_Group();
}

// CEntityCondition: m_fHealth, m_fPower, m_fPsyHealth, m_fRadiation
number health(object o)
{
	CEntityAlive* const e = as<CEntityAlive>(o);
	if (!e) return no_answer();
	return e->conditions().GetHealth();
}

number power(object o)
{
	CEntityAlive* const e = as<CEntityAlive>(o);
	if (!e) return no_answer();
	return e->conditions().GetPower();
}

number psy_health(object o)
{
	CEntityAlive* const e = as<CEntityAlive>(o);
	if (!e) return no_answer();
	return e->conditions().GetPsyHealth();
}

number radiation(object o)
{
	CEntityAlive* const e = as<CEntityAlive>(o);
	if (!e) return no_answer();
	return e->conditions().GetRadiation();
}

// Searches the visible objects of the observer, reads can_be_seen of the other one and, for stalkers, their number in
// the squad. A dead observer is logged by the function
yes_no see(object o, object other)
{
	CGameObject *const e = as<CGameObject>(o), *const seen = as<CGameObject>(other);
	if (!e || !seen) return no_answer();
	const CEntityAlive* const entity = smart_cast<CEntityAlive*>(e);
	if (entity && !entity->g_Alive()) return no_answer();
	if (CScriptEntity* const npc = smart_cast<CScriptEntity*>(e))
		return npc->CheckObjectVisibility(seen);
	CActor* const actor = smart_cast<CActor*>(e);
	if (!actor) return no_answer();
	return actor->memory().visual().visible_now(seen);
}

// Searches the visible, heard and hit memory
number memory_time(object o, object other)
{
	CGameObject *const e = as<CGameObject>(o), *const seen = as<CGameObject>(other);
	if (!e || !seen) return no_answer();
	if (CActor* const actor = smart_cast<CActor*>(e))
		return actor->visual_memory()->memory_time(seen);
	CCustomMonster* const monster = smart_cast<CCustomMonster*>(e);
	if (!monster) return no_answer();
	return monster->memory().memory_time(seen);
}

// The vision parameters for the mental state, or with an enemy
number visibility_threshold(object o)
{
	CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	if (CActor* const actor = smart_cast<CActor*>(e))
		return actor->visual_memory()->visibility_threshold();
	CCustomMonster* const monster = smart_cast<CCustomMonster*>(e);
	if (!monster) return no_answer();
	return monster->memory().visual().visibility_threshold();
}

// CCustomMonster::m_critical_wound_type. Of this class on purpose: critically_wounded() of CAI_Stalker is another
// function, and that one ends the state
yes_no critically_wounded(object o)
{
	CCustomMonster* const monster = as<CCustomMonster>(o);
	if (!monster) return no_answer();
	return monster->critically_wounded();
}

// Current and target angles of body and head
yes_no is_body_turning(object o)
{
	CCustomMonster* const monster = as<CCustomMonster>(o);
	if (!monster) return no_answer();
	return custom_monster_is_turning(monster);
}

// CAI_Stalker::m_wounded
yes_no wounded(object o)
{
	const CAI_Stalker* const stalker = as<CAI_Stalker>(o);
	if (!stalker) return no_answer();
	return stalker->wounded();
}

// The cover of the current movement parameters, and the flag for the way into it
yes_no in_smart_cover(object o)
{
	const CAI_Stalker* const stalker = as<CAI_Stalker>(o);
	if (!stalker) return no_answer();
	return stalker->movement().in_smart_cover();
}

// stalker_movement_params::m_body_state
number body_state(object o)
{
	const CAI_Stalker* const stalker = as<CAI_Stalker>(o);
	if (!stalker) return no_answer();
	return stalker->movement().body_state();
}

// Number of script animations that wait
number animation_count(object o)
{
	CAI_Stalker* const stalker = as<CAI_Stalker>(o);
	if (!stalker) return no_answer();
	return static_cast<int>(stalker->animation().script_animations().size());
}

// CInventoryOwner::m_bTalking. For other objects the function answers false without a message
yes_no is_talking(object o)
{
	CInventoryOwner* const owner = as<CInventoryOwner>(o);
	if (!owner) return no_answer();
	return owner->IsTalking();
}

// CInventoryOwner::m_bAllowTalk
yes_no is_talk_enabled(object o)
{
	CInventoryOwner* const owner = as<CInventoryOwner>(o);
	if (!owner) return no_answer();
	return owner->IsTalkEnabled();
}

// CInventory::m_fTotalWeight, kept up to date when things come and go
number get_total_weight(object o)
{
	CInventoryOwner* const owner = as<CInventoryOwner>(o);
	if (!owner) return no_answer();
	return owner->inventory().TotalWeight();
}

// CCharacterInfo::m_CurrentRank, or CBaseMonster::m_rank
number character_rank(object o)
{
	CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	if (CBaseMonster* const monster = smart_cast<CBaseMonster*>(e))
		return monster->Rank();
	const CInventoryOwner* const owner = smart_cast<CInventoryOwner*>(e);
	if (!owner) return no_answer();
	return owner->Rank();
}

number rank(object o)
{
	const CAI_Stalker* const stalker = as<CAI_Stalker>(o);
	if (!stalker) return no_answer();
	return stalker->Rank();
}

// Number of the community in CCharacterInfo, and its name in the table read at the start
text character_community(object o)
{
	const CInventoryOwner* const owner = as<CInventoryOwner>(o);
	if (!owner) return no_answer();
	return owner->CharacterInfo().Community().id().c_str();
}

// CInventoryItem::m_fCondition
number condition(object o)
{
	const CInventoryItem* const item = as<CInventoryItem>(o);
	if (!item) return no_answer();
	return item->GetCondition();
}

// CHudItem::m_hud_item_state
number get_state(object o)
{
	CGameObject* const e = as<CGameObject>(o);
	if (!e) return no_answer();
	if (CWeapon* const weapon = e->cast_weapon())
		return weapon->GetState();
	CInventoryItem* const item = e->cast_inventory_item();
	CHudItem* const hud_item = item ? item->cast_hud_item() : nullptr;
	return hud_item ? hud_item->GetState() : 65535u;
}

// iAmmoElapsed; the function has no message for other objects, but leave them to it
number get_ammo_in_magazine(object o)
{
	const CWeapon* const weapon = as<CWeapon>(o);
	if (!weapon) return no_answer();
	return static_cast<u32>(weapon->GetAmmoElapsed());
}

// CAttachableItem::m_enabled
yes_no attachable_item_enabled(object o)
{
	const CAttachableItem* const item = as<CAttachableItem>(o);
	if (!item) return no_answer();
	return item->enabled();
}

// CTorch::m_switched_on
yes_no torch_enabled(object o)
{
	const CTorch* const torch = as<CTorch>(o);
	if (!torch) return no_answer();
	return torch->torch_active();
}

// The numbers of a vector
number vector_x(const Fvector* v)
{
	if (!v) return no_answer();
	return v->x;
}

number vector_y(const Fvector* v)
{
	if (!v) return no_answer();
	return v->y;
}

number vector_z(const Fvector* v)
{
	if (!v) return no_answer();
	return v->z;
}

// Device.dwTimeGlobal
number time_global()
{
	return Device.dwTimeGlobal;
}

// The same numbers as methods and properties of device(), which most scripts use. The functions ask the object they get
using device = const CRenderDevice*;

// CRenderDevice::dwTimeGlobal
number device_time_global(device d)
{
	if (!d) return no_answer();
	return d->dwTimeGlobal;
}

number device_time_continual(device d)
{
	if (!d) return no_answer();
	return d->dwTimeContinual;
}

number device_time_delta(device d)
{
	if (!d) return no_answer();
	return d->dwTimeDelta;
}

number device_f_time_delta(device d)
{
	if (!d) return no_answer();
	return d->fTimeDelta;
}

number device_frame(device d)
{
	if (!d) return no_answer();
	return d->dwFrame;
}

number device_precache_frame(device d)
{
	if (!d) return no_answer();
	return d->dwPrecacheFrame;
}

// Has the sound a CSound_emitter
yes_no sound_playing(const CScriptSound* sound)
{
	if (!sound) return no_answer();
	return sound->IsPlaying();
}

// CActor::mstate_real
number actor_moving_state()
{
	if (!g_actor) return no_answer();
	return g_actor->MovingState();
}

// CEnvironment::bWFX
yes_no is_wfx_playing()
{
	if (!g_pGamePersistent) return no_answer();
	return g_pGamePersistent->Environment().IsWFXPlaying();
}

// The clock of the game, computed from Device.dwTimeGlobal
number time_hours()
{
	if (!g_pGameLevel && !ai().get_alife()) return no_answer();
	return get_time_hours();
}

number time_minutes()
{
	if (!g_pGameLevel && !ai().get_alife()) return no_answer();
	return get_time_minutes();
}

table calls;

void complain(const char* name, const char* message)
{
	Msg("! lua_trace_engine_calls: %s %s", name, message);
}
}

void opened()
{
	calls.opened(ai().script_engine().lua(), &complain);
	calls.in_class<CScriptGameObject>();
	for (const entry& e : {
		     method<&id>("id"),
		     method<&clsid>("clsid"),
		     method<&section>("section"),
		     method<&name>("name"),
		     method<&level_vertex_id>("level_vertex_id"),
		     method<&distance_to>("distance_to"),
		     method<&distance_to_sqr>("distance_to_sqr"),
		     method<&get_luminocity>("get_luminocity"),
		     method<&alive>("alive"),
		     method<&team>("team"),
		     method<&squad>("squad"),
		     method<&group>("group"),
		     property<&health>("health"),
		     property<&power>("power"),
		     property<&psy_health>("psy_health"),
		     property<&radiation>("radiation"),
		     method<&see>("see"),
		     method<&memory_time>("memory_time"),
		     method<&visibility_threshold>("visibility_threshold"),
		     method<&critically_wounded>("critically_wounded"),
		     method<&is_body_turning>("is_body_turning"),
		     method<&wounded>("wounded"),
		     method<&in_smart_cover>("in_smart_cover"),
		     method<&body_state>("body_state"),
		     method<&animation_count>("animation_count"),
		     method<&is_talking>("is_talking"),
		     method<&is_talk_enabled>("is_talk_enabled"),
		     method<&get_total_weight>("get_total_weight"),
		     method<&character_rank>("character_rank"),
		     method<&rank>("rank"),
		     method<&character_community>("character_community"),
		     method<&condition>("condition"),
		     method<&get_state>("get_state"),
		     method<&get_ammo_in_magazine>("get_ammo_in_magazine"),
		     method<&attachable_item_enabled>("attachable_item_enabled"),
		     method<&torch_enabled>("torch_enabled"),
	     })
		calls.add(e);
	calls.in_class<Fvector>();
	for (const entry& e : {property<&vector_x>("x"), property<&vector_y>("y"), property<&vector_z>("z")})
		calls.add(e);
	calls.in_class<CRenderDevice>();
	for (const entry& e : {
		     method<&device_time_global>("time_global"),
		     method<&device_time_continual>("time_continual"),
		     property<&device_time_delta>("time_delta"),
		     property<&device_f_time_delta>("f_time_delta"),
		     property<&device_frame>("frame"),
		     property<&device_precache_frame>("precache_frame"),
	     })
		calls.add(e);
	calls.in_class<CScriptSound>();
	calls.add(method<&sound_playing>("playing"));
	for (const entry& e : {function<&time_global>("time_global"), function<&time_hours>("level.get_time_hours"),
	                       function<&time_minutes>("level.get_time_minutes"),
	                       function<&actor_moving_state>("level.actor_moving_state"),
	                       function<&is_wfx_playing>("level.is_wfx_playing")})
		calls.add(e);
	frame();
}

void frame()
{
	if (calls.mode() == lua_trace_engine_calls || calls.state() != ai().script_engine().lua())
		return;
	if (calls.apply(lua_trace_engine_calls))
		Msg("* lua_trace_engine_calls %d: %d functions of the engine", calls.mode(), calls.size());
}

void report()
{
	if (calls.mode() == off)
		return;
	Msg("* lua_trace_engine_calls %d: %d functions, faults caught in them: %u", calls.mode(), calls.size(), faults);
	if (calls.mode() == compare)
	{
		for (int i = 0; i < calls.size(); ++i)
		{
			const counts& c = calls.count(i);
			if (c.same || c.different || c.unknown)
				Msg("%c %8u same %8u different %8u not answered: %s", c.different ? '!' : '*', c.same, c.different,
				    c.unknown, calls.name(i));
		}
		return;
	}
	Msg("* what stopped the compiler, most often first:");
	lua_State* const L = calls.state();
	struct stop { const char* of; const char* name; unsigned count; }; // of: the class
	xr_vector<stop> stops;
	lua_CFunction function;
	const void* key;
	const char* field;
	unsigned count;
	for (int i = 0; luaJIT_hoststop(L, i, &function, &key, &field, &count); ++i)
	{
		const char* name = field;
		const char* of = nullptr;
		if (function == &::luabind::detail::class_rep::function_dispatcher)
		{
			const auto* const m = static_cast<const ::luabind::detail::method_rep*>(key);
			name = m->name;
			of = m->crep ? m->crep->name() : nullptr;
		}
		else if (function == &::luabind::detail::free_functions::function_dispatcher)
			name = static_cast<const ::luabind::detail::free_functions::function_rep*>(key)->name();
		else if (function)
			name = "a C function without a name here";
		stops.push_back({of, name, count});
	}
	std::sort(stops.begin(), stops.end(), [](const stop& a, const stop& b) { return a.count > b.count; });
	for (u32 i = 0; i < stops.size() && i < 40; ++i)
		Msg("* %8u %s%s%s", stops[i].count, stops[i].of ? stops[i].of : "", stops[i].of ? ":" : "", stops[i].name);
}
}
