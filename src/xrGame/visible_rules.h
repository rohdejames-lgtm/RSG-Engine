#pragma once
// ai_visible_native: the engine works out visual_memory_manager.get_visible_value itself. The formula: visible_rules_core.h,
// how scripts allow it: docs/script-help.md, "The visible value". Main thread only, as the script.
class CCustomMonster;
class CGameObject;
struct lua_State;

namespace visible_rules
{
	extern int setting; // console variable ai_visible_native. 0 off, 1 on, 2 the script is asked, too, decides, and the two are compared

	enum reply
	{
		reply_none, // no rules: go on as without them
		reply_value,
		reply_script, // rules, but the script has to answer this one
		reply_compare // as reply_none, then compare() with what came out
	};
	reply visible(const CCustomMonster* observer, const CGameObject* target, float time_quant, float luminocity,
	              float velocity_factor, float velocity, float distance, float object_distance, float& value);
	void compare(const CCustomMonster* observer, const CGameObject* target, float script_value);

	void scripts_closing();
	void report(u32 frames); // 0: forget what was counted
}
