#include "stdafx.h"
#include "script_workers.h"
#include "ai_compare.h"
#include "GameObject.h"
#include "Actor.h"
#include "../xrEngine/device.h"

namespace script_workers
{
	int actor_pairs = 0;
	int max_age_enemy_ms = 200;
	int max_age_script_ms = 50;

	static script_answers::boards the_boards;

	script_answers::boards& boards()
	{
		return the_boards;
	}

	bool answer(int kind, const CGameObject* observer, const CGameObject* target, u32 max_age_ms, float& value, u32& age_ms)
	{
		const script_answers::board* board = the_boards.get(kind);
		if (!board || !observer || !target)
			return false;

		script_answers::answer found;
		if (!board->read(script_answers::make_key(observer->ID(), target->ID()), the_boards.generation(), found))
			return false;
		const u32 now = Device.dwTimeGlobal;
		if (!script_answers::usable(found, now, max_age_ms, observer->spawn_time(), target->spawn_time()))
			return false;

		value = found.value;
		age_ms = now - found.time_ms;
		return true;
	}

	static bool with_actor(const CGameObject* observer, const CGameObject* target)
	{
		return smart_cast<const CActor*>(observer) || smart_cast<const CActor*>(target);
	}

	void compare_enemy(const CGameObject* observer, const CGameObject* target, bool script_result)
	{
		const int kind = the_boards.find("enemy");
		if (kind < 0)
			return; // no worker function for it: nothing to compare with
		if (!actor_pairs && with_actor(observer, target))
			return; // these would not use an answer either

		float value = 0.f;
		u32 age = 0;
		const bool has = answer(kind, observer, target, u32(max_age_enemy_ms), value, age);
		const float old_value = script_result ? 1.f : 0.f;
		ai_compare::add(ai_compare::kind_enemy, nullptr, observer, target, old_value, value, has,
		                !has || ai_compare::same(ai_compare::kind_enemy, old_value, value), age,
		                observer->Position().distance_to(target->Position()), 0, 0);
	}

	void on_level_unload()
	{
		the_boards.next_generation();
	}

	void on_script_reload()
	{
		the_boards.next_generation();
	}
}
