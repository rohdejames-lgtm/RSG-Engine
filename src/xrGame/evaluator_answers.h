#pragma once
// Script evaluators that are answered without calling them (ai_evaluator_rules). The rules: script_answer_rules.h, how
// scripts give them: docs/script-help.md, "Answers without a call"
class CScriptGameObject;
struct lua_State;

namespace evaluator_answers
{
	extern int setting; // console variable ai_evaluator_rules. 0 off, 1 on, 2 the script is asked, too, and the two are compared

	// Which rules an evaluator has. In CScriptPropertyEvaluatorWrapper
	struct link
	{
		u32 program = 0; // 0 none
		u32 context = 0;
		u32 generation = 0;

		link() {}
		link(const link&) {}
		link& operator=(const link&) { return *this; }
		~link() { cut(); }
		void cut();
	};

	enum { no, yes, ask };
	int answer(const link& rules, CScriptGameObject* object);
	void compare(const link& rules, int answered, bool script, CScriptGameObject* object);

	void scripts_closing();
	void report(u32 frames); // 0: forget what was counted
}

// A planner first compares the world it planned for with the world as it is and, at the first difference, plans anew. The
// new search asked every evaluator again that the comparison had asked in the same instant
namespace planner_answers
{
	// console variable ai_planner_answers. 0: as before, 1: the search takes the answers of the comparison,
	// 2: the search asks as before, and answers that differ are counted and go to the log
	extern int setting;
	void used(u32 property, bool same, bool value);
	void report(u32 frames); // 0: forget what was counted
}
