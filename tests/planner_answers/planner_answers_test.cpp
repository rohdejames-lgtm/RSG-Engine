// The planner's own files (problem_solver, operator_abstract, condition_state, operator_condition) in random worlds that
// change from step to step. Every plan must be the one of the code before.
#include "stand_in.h"
#include "random_part.h"
#include "operator_condition.h"
#include "operator_abstract.h"
#include "solver_part.h"

typedef COperatorConditionAbstract<u32, bool> condition;
typedef CConditionState<condition> state;
long asked = 0;
bool world[24]; int moody = -1;
struct evaluator_t { u32 id; bool evaluate() { ++asked; if (int(id) == moody) world[id] = !world[id]; return world[id]; } };
struct action : COperatorAbstract<condition, u16>
{
	u16 cost = 1; typedef u16 _edge_value_type;
	u16 weight(const state&, const state&) const override { return cost; } u16 min_weight() const { return 0; }
};
typedef CProblemSolver<condition, state, action, evaluator_t, u32> planner;

int main(int argc, char** argv)
{
#ifndef OLD
	planner_answers::setting = argc > 1 ? std::atoi(argv[1]) : 0;
#endif
	moody = argc > 2 ? std::atoi(argv[2]) : -1;
	// mt_npc_act 2: 1 = the answers are asked ahead of solve(); 2 = ahead of the changes of the world too, with the compare mode
	const int ahead = argc > 3 ? std::atoi(argv[3]) : 0;
#ifndef OLD
	planner_ahead::compare = ahead == 2;
#endif
	std::mt19937 random(3);
	for (int round = 0; round < 300; ++round)
	{
		planner p; const u32 properties = 6 + random() % 18;
		for (u32 i = 0; i < properties; ++i) { world[i] = random() % 2; if (random() % 40) p.add_evaluator(i, new evaluator_t{ i }); } // some are missing
		for (u32 i = 0, n = 4 + random() % 14; i < n; ++i)
		{
			action* a = new action; a->cost = 1 + random() % 9;
			for (u32 k = 0; k < properties; ++k) { if (random() % 4 == 0) a->add_condition(condition(k, random() % 2)); if (random() % 5 == 0) a->add_effect(condition(k, random() % 2)); }
			p.add_operator(i, a);
		}
		state goal; for (u32 k = 0; k < properties; ++k) if (random() % 5 == 0) goal.add_condition(condition(k, random() % 2));
		p.set_target_state(goal);
		for (int step = 0; step < 30; ++step)
		{
#ifndef OLD
			if (ahead == 2) p.answers_ahead();
#endif
			for (u32 i = 0; i < properties; ++i) if (random() % 12 == 0) world[i] = !world[i];
#ifndef OLD
			if (ahead == 1) p.answers_ahead();
#endif
			p.solve();
			std::printf("%d.%d:", round, step);
			for (u32 e : p.solution()) std::printf(" %u", e);
			std::printf(" |"); for (auto& c : p.current_state().conditions()) std::printf(" %u%c", c.condition(), c.value() ? '+' : '-');
			std::printf("%s\n", p.actual() ? "" : " old");
		}
	}
#ifndef OLD
	std::fprintf(stderr, "ai_planner_answers %d: %ld questions, %u known, %u different\n", planner_answers::setting, asked, planner_answers::known, planner_answers::different);
	if (ahead) std::fprintf(stderr, "ahead %d: %u answers used, %u changed\n", ahead, planner_ahead::used.load(), planner_ahead::different.load());
#else
	std::fprintf(stderr, "before: %ld questions\n", asked);
#endif
}
