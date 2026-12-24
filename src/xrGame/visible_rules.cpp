#include "pch_script.h"
#include "visible_rules.h"
#include "visible_rules_core.h"
#include "ai_compare.h"
#include "ai_space.h"
#include "script_engine.h"
#include "GameObject.h"
#include "entity_alive.h"
#include "CustomMonster.h"
#include "memory_manager.h"
#include "visual_memory_manager.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "attachable_item.h"
#include "../xrEngine/device.h"
#include "../xrEngine/Render.h"
#include <luabind/detail/pcall.hpp>

namespace visible_rules
{
	int setting = 0;

	static rules the_rules;
	static u32 answered_count = 0, asked_count = 0, compared_count = 0, different_count = 0, light_count = 0;
	static float worst = 0.f;
	static float compared_value = 0.f; // the engine's answer, and what it was made of
	static double compared_light = 0;
	static question compared_question;

	// Each as the function the script calls (script_game_object*.cpp)
	class pair_world
	{
	public:
		pair_world(const CCustomMonster* observer, const CGameObject* target)
			: m_observer(const_cast<CCustomMonster*>(observer)), m_target(const_cast<CGameObject*>(target))
		{
		}

		uint32_t time() const { return Device.dwTimeGlobal; }
		uint32_t observer_id() const { return u32(m_observer->ID()); }
		uint32_t target_id() const { return u32(m_target->ID()); }
		int observer_class() const { return int(m_observer->clsid()); }
		int target_class() const { return int(m_target->clsid()); }
		bool observer_alive() const { return !!m_observer->g_Alive(); }
		bool target_alive() const
		{
			CEntityAlive* entity = m_target->cast_entity_alive();
			return entity && entity->g_Alive();
		}
		bool sees() const { return m_observer->memory().visual().visible_now(m_target); }
		double memory_time() const { return double(m_observer->memory().memory_time(m_target)); }
		double threshold() const { return double(m_observer->memory().visual().visibility_threshold()); }
		double target_luminocity() const
		{
			return m_target->renderable_ROS() ? double(m_target->renderable_ROS()->get_luminocity()) : 0.0;
		}
		bool observer_torch() const
		{
			CInventoryOwner* owner = m_observer->cast_inventory_owner();
			CInventoryItem* item = owner ? owner->inventory().GetItemFromInventory("device_torch") : nullptr;
			CGameObject* object = item ? smart_cast<CGameObject*>(item) : nullptr;
			CAttachableItem* attachable = object ? smart_cast<CAttachableItem*>(object) : nullptr;
			return attachable && attachable->enabled();
		}

	private:
		CCustomMonster* m_observer;
		CGameObject* m_target;
	};

	reply visible(const CCustomMonster* observer, const CGameObject* target, float time_quant, float luminocity,
	              float velocity_factor, float velocity, float distance, float object_distance, float& value)
	{
		if (!setting || !the_rules.there())
			return reply_none;
		lua_State* L = ai().script_engine().lua();
		if (!L || !observer || !target)
			return setting == 1 ? reply_script : reply_none;
		// What waits to be written into the scripts' tables comes first, as in front of a call (docs/script-lanes.md)
		if (const auto before = ::luabind::detail::pcall_before)
			before(L);
		question q;
		q.time_quant = time_quant;
		q.luminocity = luminocity;
		q.velocity_factor = velocity_factor;
		q.velocity = velocity;
		q.distance = distance;
		q.object_distance = object_distance;
		const bool alone = setting == 1;
		pair_world world(observer, target);
		double number = 0;
		switch (the_rules.answer(L, world, q, alone, number))
		{
		case answered:
			++answered_count;
			if (!alone)
			{
				compared_value = float(number);
				compared_light = the_rules.brightness();
				compared_question = q;
				return reply_compare;
			}
			value = float(number);
			return reply_value;
		case broken:
			Msg("! ai_visible_native: error in the script's functions, the script is called from now on: %s", the_rules.error().c_str());
			return reply_none;
		default:
			++asked_count;
			return alone ? reply_script : reply_none;
		}
	}

	void compare(const CCustomMonster* observer, const CGameObject* target, float script_value)
	{
		pair_world world(observer, target);
		double again = 0;
		const verdict found = the_rules.compare(ai().script_engine().lua(), world, compared_question, compared_value, compared_light, script_value,
			[](double a, double b) { return ai_compare::same(ai_compare::kind_visible, float(a), float(b)); }, again);
		const bool equal = found != different_number;
		++compared_count;
		if (found == light_changed)
		{
			++light_count;
			compared_value = float(again);
		}
		if (!equal)
		{
			const float difference = _abs(script_value - compared_value);
			if (difference > worst)
				worst = difference;
			if (different_count++ < 5)
				Msg("! ai_visible_native: [%s] looks at [%s]: rules %f, script %f, brightness %f, now %f", *observer->cName(),
				    *target->cName(), compared_value, script_value, compared_light, world.target_luminocity());
		}
		if (ai_compare::enabled)
			ai_compare::add(ai_compare::kind_visible, "native_visible", observer, target, script_value, compared_value, true, equal, 0,
			                observer->Position().distance_to(target->Position()), 0, 0);
	}

	void scripts_closing()
	{
		the_rules.forget(); // the Lua state goes, and the add-on gives them again in the next one
	}

	void report(u32 frames)
	{
		if (frames && (answered_count || asked_count))
			Msg("*   visible value: %.1f by the engine, %.1f left to the script a frame; compared (ai_visible_native 2): %u, different %u, "
			    "by up to %f; brightness renewed between the two questions, same with the new one: %u", float(answered_count) / frames,
			    float(asked_count) / frames, compared_count, different_count, worst, light_count);
		answered_count = asked_count = compared_count = different_count = light_count = 0;
		worst = 0.f;
	}

	// visible_value_rules(t): true if taken. nil takes the rules away
	static int take(lua_State* L)
	{
		lua_settop(L, 1);
		bool good = false;
		if (!lua_istable(L, 1))
			the_rules.drop(L);
		else
		{
			good = the_rules.take(L, 1);
			if (!good)
				Msg("! visible_value_rules: wrong %s", the_rules.error().c_str());
		}
		lua_pushboolean(L, good);
		return 1;
	}
}

#pragma optimize("s",on)
void visible_rules_register(lua_State* L)
{
	lua_register(L, "visible_value_rules", &visible_rules::take);
}
