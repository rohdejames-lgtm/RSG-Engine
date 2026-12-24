// evaluator_answers.cpp and script_property_evaluator_wrapper.cpp, with evaluators that are classes of Lua as in the game
#include "engine.h"
#include "script_property_evaluator_wrapper.cpp"
#include "evaluator_answers.cpp"
#include <chrono>
#include <functional>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

CScriptActionPlanner* script_action_planner(CScriptGameObject* o) { return &o->planner; }
void evaluator_answers_register(lua_State* L);

struct small_planner
{
	std::vector<CScriptPropertyEvaluator*> list;
	void add(CScriptPropertyEvaluator* e) { list.push_back(e); }
	void clear() { for (CScriptPropertyEvaluator* e : list) luabind::luabind_delete(e); list.clear(); }
};
static small_planner planner_of_npc;
static small_planner* get_planner() { return &planner_of_npc; }

static int calls(lua_State* L)
{
	lua_getglobal(L, "calls");
	const int n = int(lua_tointeger(L, -1));
	lua_pop(L, 1);
	return n;
}

static const char* const scripts = R"lua(
	db = { storage = { [5] = { flag = true } } }
	calls = 0
	class "first" (property_evaluator)
	function first:__init() super() end
	function first:evaluate()
		calls = calls + 1
		if not self.k then
			self.k = { id = 5 }
			attached = evaluator_answer_by(self, number, self.k)
		end
		return db.storage[5].flag == true
	end
	class "second" (property_evaluator)
	function second:__init() super() end
	function second:evaluate() calls = calls + 1 return false end
	number = evaluator_answers("first", { { true, "S.flag == true" }, { false, "S.flag == false" } }, first, _G, db)
	assert(number == 1)
	get_planner():add(first())
	get_planner():add(second())
)lua";

int main(int argc, char**)
{
	using namespace luabind;
	lua_State* L = new_game();
	lua_pushnil(L);
	lua_setglobal(L, "property_evaluator");
	module(L)[
		class_<CScriptPropertyEvaluator, CScriptPropertyEvaluatorWrapper>("property_evaluator")
			.def(constructor<>())
			.def("setup", &CScriptPropertyEvaluator::setup, &CScriptPropertyEvaluatorWrapper::setup_static)
			.def("evaluate", &CScriptPropertyEvaluator::evaluate, &CScriptPropertyEvaluatorWrapper::evaluate_static),
		class_<small_planner>("small_planner").def("add", &small_planner::add, adopt<2>()),
		def("get_planner", &get_planner)
	];
	evaluator_answers_register(L);
	run(L, scripts);

	CScriptGameObject npc, enemy_script;
	CAI_Stalker stalker, enemy;
	npc.game.stalker = &stalker;
	npc.id = stalker.id = 5;
	stalker.script = &npc;
	CScriptPropertyEvaluator* first = planner_of_npc.list[0];
	CScriptPropertyEvaluator* second = planner_of_npc.list[1];
	first->m_object = second->m_object = &npc;

	// Off: the script. It attaches itself with its first call
	CHECK(evaluator_answers::setting == 0);
	CHECK(first->evaluate() && calls(L) == 1);
	run(L, "assert(attached == true)");
	CHECK(first->evaluate() && calls(L) == 2);

	evaluator_answers::setting = 1;
	if (argc > 1)
	{
		// The add-on's evaluator "weapon as wanted" for an NPC that fires: six engine calls and three objects
		CScriptGameObject rifle;
		rifle.id = 70;
		npc.active = npc.best = &rifle;
		npc.unstrapped = true;
		module(L)[ class_<CScriptGameObject>("script_object")
			.def("active_item", &CScriptGameObject::GetActiveItem).def("best_weapon", &CScriptGameObject::best_weapon).def("id", &CScriptGameObject::ID)
			.def("is_weapon_going_to_be_strapped", &CScriptGameObject::is_weapon_going_to_be_strapped)
			.def("weapon_unstrapped", &CScriptGameObject::weapon_unstrapped) ];
		luabind::object(L, &npc).pushvalue();
		lua_setglobal(L, "npc");
		run(L, R"lua(
			class "armed" (property_evaluator)
			function armed:__init() super() end
			function armed:evaluate()
				local m = self.gp
				if not m then
					m = { id = 5, npc = npc, def = { weapon = "fire" } }
					self.gp = m
					evaluator_answer_by(self, armed_rules, m)
				end
				local want = m.def.weapon
				if not want then return true end
				local npc = m.npc
				local active = npc:active_item()
				if active == nil and (want == "none" or want == "drop" or want == "strapped") then return true end
				if not active then return false end
				if want ~= "strapped" and want ~= "unstrapped" and want ~= "fire" and want ~= "sniper_fire" then return false end
				local best = npc:best_weapon()
				if not best or active:id() ~= best:id() then return false end
				return not npc:is_weapon_going_to_be_strapped(best) and npc:weapon_unstrapped() or false
			end
			armed_rules = evaluator_answers("armed", {
				{ true, "not k.def.weapon" },
				{ true, "@item == nil", "k.def.weapon == 'none'" },
				{ true, "@item == nil", "k.def.weapon == 'drop'" },
				{ true, "@item == nil", "k.def.weapon == 'strapped'" },
				{ false, "@item == nil" },
				{ false, "k.def.weapon ~= 'strapped'", "k.def.weapon ~= 'unstrapped'", "k.def.weapon ~= 'fire'", "k.def.weapon ~= 'sniper_fire'" },
				{ false, "@weapon == nil" },
				{ false, "@item ~= @weapon" },
				{ "ask", "k.def.weapon == 'strapped'" },
				{ false, "@weapon_strapping" },
				{ true, "@unstrapped" },
				otherwise = false,
			}, armed, _G, db)
			get_planner():add(armed())
		)lua");
		CScriptPropertyEvaluator* armed = planner_of_npc.list.back();
		armed->m_object = &npc;
		CHECK(armed->evaluate() && armed->evaluate());
		for (int s : { 1, 0 })
		{
			evaluator_answers::setting = s;
			static volatile bool sink;
			const auto at = std::chrono::steady_clock::now();
			for (int i = 0; i < 1000000; ++i)
				sink = armed->evaluate();
			printf("%7.1f ns  the add-on's 'weapon' while firing, %s, garbage collection included\n",
			       std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - at).count() / 1e6, s ? "by rules" : "the script");
		}
		for (int s : { 1, 0 })
		{
			evaluator_answers::setting = s;
			std::vector<double> t;
			static volatile bool sink;
			for (int r = 0; r < 200; ++r)
			{
				const auto at = std::chrono::steady_clock::now();
				for (int i = 0; i < 1000; ++i)
					sink = first->evaluate();
				t.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - at).count() / 1000);
			}
			std::sort(t.begin(), t.end());
			printf("%7.1f ns  evaluate(), %s\n", t[100], s ? "by rules" : "the script (compares one field)");
		}
		return 0;
	}
	CHECK(first->evaluate() && calls(L) == 2);
	run(L, "db.storage[5].flag = false");
	CHECK(!first->evaluate() && calls(L) == 2);
	run(L, "db.storage[5].flag = nil");
	CHECK(!first->evaluate() && calls(L) == 3); // no rule: the script
	run(L, "db.storage[5].flag = true");
	CHECK(!second->evaluate() && calls(L) == 4); // has none

	// Not a stalker, no object: the script
	npc.game.stalker = nullptr;
	CHECK(first->evaluate() && calls(L) == 5);
	npc.game.stalker = &stalker;

	// Another class cannot have them, nor a number that is none, nor something that is no table
	run(L, R"lua(
		local s = second()
		assert(evaluator_answer_by(s, number, { id = 5 }) == false)
		assert(evaluator_answer_by(first(), 7, { id = 5 }) == false)
		assert(evaluator_answer_by(first(), 0, { id = 5 }) == false)
		assert(evaluator_answer_by(first(), number, 5) == false)
	)lua");

	// The class gets another function, as a mod does it: that one runs
	run(L, "old = first.evaluate function first:evaluate() calls = calls + 100 return false end");
	CHECK(!first->evaluate() && calls(L) == 105);
	run(L, "first.evaluate = old");
	CHECK(first->evaluate() && calls(L) == 105);

	// Compared: both run, the script's answer counts, a difference is written
	evaluator_answers::setting = 2;
	messages.clear();
	CHECK(first->evaluate() && calls(L) == 106 && messages.empty());
	run(L, "function second:evaluate() calls = calls + 1 return false end "
	       "local n = evaluator_answers('wrong', { { true, '@alive' } }, second, _G, db) "
	       "local s = second() assert(evaluator_answer_by(s, n, { id = 5 })) get_planner():add(s)");
	CScriptPropertyEvaluator* wrong = planner_of_npc.list[2];
	wrong->m_object = &npc;
	CHECK(!wrong->evaluate() && messages.size() == 1 && messages[0].find("wrong") != std::string::npos);
	evaluator_answers::setting = 1;
	CHECK(wrong->evaluate());
	messages.clear();
	evaluator_answers::report(10);
	CHECK(messages.size() == 3 && messages[0].find("different (ai_evaluator_rules 2): 1") != std::string::npos);
	evaluator_answers::report(0);
	messages.clear();
	evaluator_answers::report(10);
	CHECK(messages.empty());

	// Rules that cannot be read
	run(L, "assert(evaluator_answers('bad', { { true, 'S.flag = 3' } }, first, _G, db) == nil) assert(evaluator_answers('bad', 5, first, _G, db) == nil)"
	       "assert(evaluator_answers('bad', {}, {}, _G, db) == nil)");
	CHECK(messages.size() == 3);

	// Every fact: { condition, how the world has to be for it }
	run(L, "facts = { names = { bandit_a = true } }");
	CScriptGameObject weapon, pistol;
	CObject touched;
	touched.visual = "bandit_a";
	weapon.id = 70; weapon.cls = 9; weapon.item_state = 5; pistol.id = 71; pistol.cls = 10;
	enemy.id = 8; enemy.script = &enemy_script; enemy.position.x = 3;
	const struct { const char* condition; std::function<void(bool)> make; } facts[] = {
		{"@alive", [&](bool v) { stalker.alive = v; }},
		{"@enemy == 8", [&](bool v) { stalker.m_memory.enemies.object = v ? &enemy : nullptr; }},
		{"@enemy", [&](bool v) { stalker.m_memory.enemies.object = &enemy; enemy.script = v ? &enemy_script : nullptr; }},
		{"@enemy_alive", [&](bool v) { stalker.m_memory.enemies.object = &enemy; enemy.script = &enemy_script; enemy.alive = v; }},
		{"@enemy_seen", [&](bool v) { npc.sees = v; }},
		{"@enemy_wounded", [&](bool v) { enemy.is_wounded = v; }},
		{"@enemy_distance_sqr < 9.5", [&](bool v) { enemy.position.x = v ? 3 : 4; }},
		{"@danger", [&](bool v) { stalker.m_memory.dangers.object = v ? &enemy : nullptr; }},
		{"@critically_wounded", [&](bool v) { stalker.critical = v; }},
		{"@smart_cover", [&](bool v) { stalker.m_movement.cover = v; }},
		{"@turning", [&](bool v) { npc.turning = v; }},
		{"@companion", [&](bool v) { stalker.companion = v; }},
		{"@community == 'zombied'", [&](bool v) { npc.community = v ? "zombied" : "bandit"; }},
		{"@item == 70", [&](bool v) { npc.active = v ? &weapon : &pistol; }},
		{"@item ~= nil", [&](bool v) { npc.active = v ? &weapon : nullptr; }},
		{"@item_class == 9", [&](bool v) { npc.active = v ? &weapon : &pistol; }},
		{"@item_state == 5", [&](bool v) { npc.active = &weapon; weapon.item_state = v ? 5 : 0; }},
		{"@item_strapping", [&](bool v) { npc.going = v; }},
		{"@weapon == @item", [&](bool v) { npc.active = &weapon; npc.best = v ? &weapon : &pistol; }},
		{"@weapon_class == 10", [&](bool v) { npc.best = v ? &pistol : &weapon; }},
		{"@weapon_strapping", [&](bool v) { npc.going = v; }},
		{"@strapped", [&](bool v) { npc.strapped = v; }},
		{"@unstrapped", [&](bool v) { npc.unstrapped = v; }},
		{"@action ~= nil", [&](bool v) { npc.planner.ready = v; }},
		{"@action == 12", [&](bool v) { npc.planner.ready = true; npc.planner.action = v ? 12 : 13; }},
		{"@time >= 1000", [&](bool v) { Device.dwTimeGlobal = v ? 1000 : 999; }},
		{"touches_not g.names", [&](bool v) { stalker.feel_touch.clear(); stalker.feel_touch.push_back(nullptr); if (!v) stalker.feel_touch.push_back(&touched); }},
	};
	for (const auto& f : facts)
	{
		lua_pushstring(L, f.condition);
		lua_setglobal(L, "condition");
		run(L, "class 'one' (property_evaluator) function one:__init() super() end function one:evaluate() error('called') end "
		       "local n = assert(evaluator_answers('one', { { true, condition }, otherwise = false }, one, facts, db)) "
		       "local e, k = one(), { id = 5 } e.k = k assert(evaluator_answer_by(e, n, k)) get_planner():add(e)");
		CScriptPropertyEvaluator* e = planner_of_npc.list.back();
		e->m_object = &npc;
		for (bool v : { true, false, true })
		{
			f.make(v);
			if (e->evaluate() != v)
			{
				printf("%s: not %d\n", f.condition, v);
				return 1;
			}
		}
	}
	CHECK(failed_calls == 0);
	// A dead NPC asking whether it sees somebody writes an error in the game: left to the script
	stalker.alive = false;

	// Evaluators go, others take their numbers
	run(L, "for i = 1, 200 do local e = first() e.k = { id = 5 } assert(evaluator_answer_by(e, number, e.k)) end collectgarbage() collectgarbage()");
	run(L, "for i = 1, 50 do local e = first() e.k = { id = 5 } assert(evaluator_answer_by(e, number, e.k)) assert(evaluator_answer_by(e, number, e.k)) end collectgarbage()");
	CHECK(first->evaluate());

	// The scripts are loaded anew: old evaluators ask the script, and take nothing of the new tables with them
	const int before = calls(L);
	evaluator_answers::scripts_closing();
	CHECK(first->evaluate() && calls(L) == before + 1);
	run(L, "number = evaluator_answers('first', { { true, 'S.flag == true' } }, first, _G, db) assert(number == 1) "
	       "local e = first() e.k = { id = 5 } assert(evaluator_answer_by(e, number, e.k)) fresh = e get_planner():add(e)");
	CScriptPropertyEvaluator* fresh = planner_of_npc.list.back();
	fresh->m_object = &npc;
	planner_of_npc.list.pop_back();
	planner_of_npc.clear();
	run(L, "collectgarbage() collectgarbage()");
	CHECK(fresh->evaluate() && calls(L) == before + 1);
	lua_gc(L, LUA_GCCOLLECT, 0);
	planner_of_npc.list.push_back(fresh);
	planner_of_npc.clear();
	lua_close(L);
	printf("evaluator_answers: ok, %d facts\n", int(sizeof(facts) / sizeof(facts[0])));
	return 0;
}
