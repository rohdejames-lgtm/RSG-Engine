// The rules of script_answer_rules.h against Lua: random conditions over random tables, each also run as Lua code. An answer
// has to be Lua's; "ask" is always allowed, but has to be the only answer where Lua raises an error or a metatable has a
// say. Then the parser's refusals, the numbers of the context tables, and that an exchanged function ends the answers.
#include "../luabind_calls/game.h"
#include <algorithm>
#include "script_answer_rules.h"
#include <chrono>
#include <random>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
using namespace answer_rules;

static std::mt19937 rnd(7);
static int pick(int n) { return int(rnd() % unsigned(n)); }

// The facts are the fields of the Lua table F, "community" as a text the engine has
struct facts_of_lua
{
	lua_State* L;
	value get(fact what)
	{
		lua_getglobal(L, "F");
		lua_getfield(L, -1, fact_names()[what]);
		value v;
		static std::string text;
		switch (lua_type(L, -1))
		{
		case LUA_TNIL: break;
		case LUA_TBOOLEAN: v = value::of(!!lua_toboolean(L, -1)); break;
		case LUA_TNUMBER: v = value::of(double(lua_tonumber(L, -1))); break;
		default: text = lua_tostring(L, -1); v = value::of_text(text.c_str());
		}
		lua_pop(L, 2);
		return v;
	}
	bool touches(lua_State* L, int table)
	{
		lua_getglobal(L, "touched");
		bool found = false;
		for (int i = 1; !found && i <= int(lua_objlen(L, -1)); ++i)
		{
			lua_rawgeti(L, -1, i);
			lua_rawget(L, table);
			found = !!lua_toboolean(L, -1);
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		return found;
	}
};

static context_table contexts;

static bool make(lua_State* L, const char* rules, program& p, std::string& error)
{
	const int top = lua_gettop(L);
	lua_getglobal(L, "g");
	lua_getglobal(L, "db");
	lua_getglobal(L, "class_table");
	lua_getfield(L, -1, "evaluate");
	push_constants(L, top + 1, top + 2, top + 3, top + 4, contexts);
	if (luaL_loadstring(L, (std::string("return ") + rules).c_str()) || lua_pcall(L, 0, 1, 0))
	{
		printf("%s\n", lua_tostring(L, -1));
		exit(1);
	}
	lua_insert(L, -2);
	const bool good = compiler(L, p).run(lua_gettop(L) - 1, error);
	if (good)
		p.constants = script_own_ref::add(L);
	lua_settop(L, top);
	return good;
}

static uint32_t context(lua_State* L)
{
	lua_getglobal(L, "k");
	const uint32_t n = contexts.add(L);
	lua_pop(L, 1);
	return n;
}

static answer ask_rules(lua_State* L, const program& p, uint32_t k)
{
	facts_of_lua facts{L};
	const int top = lua_gettop(L);
	const answer a = runner<facts_of_lua>(L, p, facts).run(k);
	CHECK(lua_gettop(L) == top);
	return a;
}

static const char* const world = R"lua(
	class_table = { evaluate = function() end }
	local names = { "a", "b", "id", "x" }
	local r = math.random
	local with_index = { __index = function() return 5 end }
	local with_eq = { __eq = function() return true end }
	local shared = {}
	local function thing(depth)
		local n = r(1, 14)
		if n <= 2 then return nil elseif n == 3 then return true elseif n == 4 then return false
		elseif n == 5 then return r(1, 3) elseif n == 6 then return "nil" elseif n == 7 then return "camper"
		elseif n == 8 then return shared elseif n == 9 then return print
		elseif n == 10 and depth > 0 then return setmetatable({}, with_index)
		elseif n == 11 then return setmetatable({}, with_eq)
		elseif depth > 0 then
			local t = {}
			for _, k in ipairs(names) do t[k] = thing(depth - 1) end
			t[1], t[2] = thing(0), thing(0)
			return t
		end
		return {}
	end
	local function some_table() local t repeat t = thing(3) until type(t) == "table" and not getmetatable(t) return t end
	function new_world()
		k = some_table()
		k.id = r(1, 4)
		db = { storage = { some_table(), some_table() } }
		if r(1, 20) == 1 then setmetatable(db.storage, with_index) end
		if r(1, 20) == 1 then db.storage = nil end
		db.storage = db.storage or r(1, 2) == 1 and {} or nil
		g = some_table()
		g.set = { camper = true, [2] = true }
		F = { alive = r(1, 2) == 1, enemy = r(1, 2) == 1 and r(1, 3) or nil, community = r(1, 2) == 1 and "camper" or "nil", time = r(1, 3) }
		touched = r(1, 2) == 1 and { "camper", "x" } or r(1, 2) == 1 and { "y" } or {}
	end
	-- a condition as Lua code
	function as_lua(c)
		c = c:gsub("@", "F."):gsub("%f[%w]S%f[%W]", "db.storage[k.id]")
		local t = c:match("^empty (.*)")
		if t then return "next(" .. t .. ") == nil" end
		t = c:match("^touches_not (.*)")
		if t then return "not touches(" .. t .. ")" end
		return c
	end
	function touches(t) for _, v in ipairs(touched) do if t[v] then return true end end return false end
	function by_lua(rules)
		for _, rule in ipairs(rules) do
			local all = true
			for i = 2, #rule do
				if not assert(loadstring("return " .. as_lua(rule[i])))() then all = false break end
			end
			if all then return rule[1] end
		end
		return rules.otherwise
	end
	function lua_says(text)
		local ok, v = pcall(by_lua, loadstring("return " .. text)())
		if not ok then return "error" end
		return v
	end
)lua";

static std::string operand_text()
{
	static const char* const facts[] = {"@alive", "@enemy", "@community", "@time"};
	static const char* const fixed[] = {"nil", "true", "false", "1", "2", "'nil'", "'camper'", "-1.5"};
	static const char* const keys[] = {".a", ".b", ".id", ".x", "[@enemy]", "[@time]", ".set"};
	const int n = pick(10);
	if (n < 2) return facts[pick(4)];
	if (n < 4) return fixed[pick(8)];
	std::string s = n < 6 ? "k" : n < 8 ? "S" : "g";
	for (int i = 1 + pick(3); i > 0; --i)
		s += keys[pick(7)];
	return s;
}

static std::string condition_text()
{
	static const char* const two[] = {" == ", " ~= ", " >= ", " < "};
	const int n = pick(10);
	if (n < 2) return operand_text();
	if (n < 4) return "not " + operand_text();
	if (n == 4) return "empty " + std::string(pick(2) ? "g.set" : "S.a");
	if (n == 5) return "touches_not " + std::string(pick(4) ? "g.set" : "k.a");
	const std::string left = operand_text();
	return left + two[pick(10) < 7 ? pick(2) : 2 + pick(2)] + operand_text();
}

static std::string rules_text()
{
	static const char* const answers[] = {"true", "false", "'ask'"};
	std::string s = "{ ";
	for (int i = 1 + pick(3); i > 0; --i)
	{
		s += std::string("{ ") + answers[pick(3)];
		for (int c = 1 + pick(2); c > 0; --c)
			s += ", \"" + condition_text() + "\"";
		s += " }, ";
	}
	return s + "otherwise = " + answers[pick(3)] + " }";
}

static void bench(lua_State* L)
{
	run(L, R"lua(
		k = { id = 3, a = { section = "logic" }, def = { weapon = "fire" } }
		db = { storage = { [3] = { active_section = "logic", danger_flag = false, pstor = { wounded_state = "nil" } } } }
		g, F = {}, { alive = true, enemy = 7, time = 5 }
	)lua");
	const uint32_t n = context(L);
	struct plain_facts
	{
		value get(fact f) { return f == fact_enemy ? value::of(7.0) : value::of(true); }
		bool touches(lua_State*, int) { return false; }
	} facts;
	for (const char* text : {"{ { false, '@enemy' } }", "{ { false, 'S.danger_flag == true' }, { true, 'S.active_section == k.a.section' }, otherwise = false }",
	                         "{ { true, \"k.def.weapon == 'fire'\" } }"})
	{
		program p;
		std::string error;
		CHECK(make(L, text, p, error));
		std::vector<double> t;
		static volatile int sink;
		for (int r = 0; r < 200; ++r)
		{
			const auto at = std::chrono::steady_clock::now();
			for (int i = 0; i < 1000; ++i)
				sink = runner<plain_facts>(L, p, facts).run(n);
			t.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - at).count() / 1000);
		}
		std::sort(t.begin(), t.end());
		printf("%7.1f ns  %s\n", t[t.size() / 2], text);
	}
}

int main(int argc, char**)
{
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	run(L, world);
	run(L, "new_world()");
	if (argc > 1)
	{
		bench(L);
		return 0;
	}

	int answered = 0, asked = 0, errors = 0;
	for (int n = 0; n < 60000; ++n)
	{
		run(L, "new_world()");
		const uint32_t k = context(L);
		const std::string text = rules_text();
		program p;
		std::string error;
		if (!make(L, text.c_str(), p, error))
		{
			printf("not read: %s in %s\n", error.c_str(), text.c_str());
			return 1;
		}
		const answer a = ask_rules(L, p, k);
		lua_getglobal(L, "lua_says");
		lua_pushstring(L, text.c_str());
		CHECK(!lua_pcall(L, 1, 1, 0));
		const bool plain = lua_isboolean(L, -1);
		const bool right = a == ask || (plain && (a == yes) == !!lua_toboolean(L, -1));
		if (!right)
		{
			printf("rules say %d, Lua %s: %s\n", a, plain ? (lua_toboolean(L, -1) ? "true" : "false") : lua_tostring(L, -1), text.c_str());
			return 1;
		}
		errors += lua_type(L, -1) == LUA_TSTRING && !strcmp(lua_tostring(L, -1), "error");
		lua_pop(L, 1);
		++(a == ask ? asked : answered);
		script_own_ref::remove(L, p.constants);
		contexts.remove(L, k);
		if (n % 1000 == 0)
			lua_gc(L, LUA_GCCOLLECT, 0);
	}
	printf("random rules: %d answered as Lua does, %d left to the script, %d of them errors in Lua\n", answered, asked, errors);
	CHECK(answered > 10000 && asked > 5000 && errors > 1000);

	// It does decide what it should
	run(L, R"lua(
		k = { id = 3, a = { section = "logic", timer = 10 } }
		db = { storage = { [3] = { active_section = "logic" } } }
		g = { set = { camper = true }, none = {} }
		F = { alive = true, enemy = 7, community = "stalker", time = 12, item_class = 4 }
		touched = { "camper" }
	)lua");
	const uint32_t k = context(L);
	const struct { const char* text; answer expected; } known[] = {
		{"{ { true, 'S.active_section == k.a.section' }, otherwise = false }", yes},
		{"{ { true, 'S.active_section ~= k.a.section' }, otherwise = false }", no},
		{"{ { false, '@enemy', '@time >= k.a.timer' }, otherwise = true }", no},
		{"{ { false, 'S.pstor.x' }, otherwise = true }", ask},
		{"{ { false, 'not S.pstor' }, otherwise = true }", no},
		{"{ { 'ask', '@alive' }, otherwise = true }", ask},
		{"{ { true, 'empty g.none' } }", yes},
		{"{ { true, 'touches_not g.none' } }", yes},
		{"{ { true, 'touches_not g.set' }, otherwise = false }", no},
		{"{ { true, \"@community == 'stalker'\" }, otherwise = false }", yes},
		{"{ { true, 'k.id == 3' } }", yes},
		{"{ { true, 'k.id == 4' } }", ask},
	};
	for (const auto& c : known)
	{
		program p;
		std::string error;
		CHECK(make(L, c.text, p, error));
		const answer a = ask_rules(L, p, k);
		if (a != c.expected)
		{
			printf("%s: %d\n", c.text, a);
			return 1;
		}
	}

	// Nothing half read
	for (const char* text : {"{ { true, 'z.a' } }", "{ { true, '@nothing' } }", "{ { true, 'k' } }", "{ { true, 'k.' } }", "{ { true, 'k..a' } }", "{ { true, 'k.a = 3' } }",
	                         "{ { true, 'k.a ==' } }", "{ { true, 'k.a[1]' } }", "{ { 5, 'k.a' } }", "{ { true, 5 } }", "{ 3 }", "{ otherwise = 'x' }",
	                         "{ { true, \"k.a == 'b\" } }", "{ { true, 'k.a == 5x' } }"})
	{
		program p;
		std::string error;
		if (make(L, text, p, error) || error.empty())
		{
			printf("read, but wrong: %s\n", text);
			return 1;
		}
	}

	// Another function in the class: ask. The old one back: answers again
	{
		program p;
		std::string error;
		CHECK(make(L, "{ { true, '@alive' } }", p, error));
		CHECK(ask_rules(L, p, k) == yes);
		run(L, "old = class_table.evaluate class_table.evaluate = function() end");
		CHECK(ask_rules(L, p, k) == ask);
		run(L, "class_table.evaluate = old");
		CHECK(ask_rules(L, p, k) == yes);

		// The table is held weakly, and its number is not given twice
		run(L, "watch = setmetatable({ k }, { __mode = 'v' }) k = nil collectgarbage() collectgarbage() assert(watch[1] == nil)");
		CHECK(ask_rules(L, p, k) == ask);
		run(L, "k = { id = 3 }");
		const uint32_t other = context(L);
		CHECK(other != k && ask_rules(L, p, k) == ask && ask_rules(L, p, other) == yes);
		contexts.remove(L, k);
		CHECK(context(L) == k && ask_rules(L, p, k) == yes);
	}
	lua_close(L);
	printf("answer_rules: ok, %d answered as Lua does, %d left to the script (%d errors in Lua)\n", answered, asked, errors);
	return 0;
}
