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
