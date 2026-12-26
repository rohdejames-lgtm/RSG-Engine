// lua_near_tables: the same steps in two states, one with the switch at 0, one with it flipped at random, give the same
// text. Fields, properties, methods and globals of all kinds, classes that scripts change, functions called by the engine.
#include "game.h"
#include <random>

struct base
{
	int number = 1;
	int hidden = 5;
	int get_two() const { return two; }
	void set_two(int v) { two = v * 2; }
	int two = 2;
	virtual ~base() {}
	virtual int ask(int a) { return a + 1000; }
	virtual int other() { return -1; }
};
struct base_wrapper : base, luabind::wrap_base
{
	int ask(int a) override { return luabind::call_member<int>(this, "ask", a); }
	static int ask_static(base* b, int a) { return b->base::ask(a); }
	int other() override { return luabind::call_member<int>(this, "other"); }
	static int other_static(base* b) { return b->base::other(); }
};
static int engine_asks(base* b, int a) { return b->ask(a) * 10 + b->other(); }

static const char* const script = R"lua(
	log = {}
	local function say(...)
		local t = {...}
		for i = 1, select("#", ...) do
			local v = t[i]
			t[i] = (type(v) == "function" or type(v) == "table" or type(v) == "userdata") and type(v) or tostring(v)
		end
		log[#log + 1] = table.concat(t, " ")
	end
	class "one" (base)
	function one:__init() super() end
	function one:ask(a) self.asked = (self.asked or 0) + a return self.asked end
	function one:plain() return self.number + self.two end
	class "two" (one)
	function two:__init() super() self.early = 3 end
	function two:other() return self.early or 0 end
	class "alone"
	function alone:__init(v) self.v = v end
	function alone:plain() return self.v end

	some_global = 17
	hidden_global = nil
	local chain = setmetatable({in_chain = 1, off = false}, {__index = _G})
	local env = setmetatable({mine = 2}, {__index = chain})
	local asked = setmetatable({}, {__index = function(t, k) return "asked " .. tostring(k) end})
	local mixed = setmetatable({}, {__index = setmetatable({x = 1}, {__index = asked})})
	local empty_meta = setmetatable({}, {})
	local over_object
	local ring_a, ring_b = {}, {}
	setmetatable(ring_a, {__index = ring_b}) setmetatable(ring_b, {__index = ring_a})
	local long = {deep = "found"}
	for i = 1, 97 do long = setmetatable({}, {__index = long}) end
	local longer = setmetatable({}, {__index = setmetatable({}, {__index = setmetatable({}, {__index = long})})})

	local objects = {}
	local kinds = setmetatable({}, {__mode = "k"})
	local names = {"number", "two", "hidden", "asked", "early", "v", "plain", "ask", "other", "field_a", "field_b", "read_only",
		"number\0x", "field_a\0x", "", "__ok", "__init", "late"}
	local globals = {"some_global", "in_chain", "mine", "off", "missing", "print", "hidden_global", "deep", "x"}
	local tables = {env, chain, mixed, asked, empty_meta, long, longer, ring_a}
	local function new(r)
		local k = r(4)
		local o = k == 1 and one() or k == 2 and two() or k == 3 and alone(r(9)) or base()
		kinds[o] = k == 3 and "alone" or nil
		if #objects < 20 then objects[#objects + 1] = o else objects[r(20)] = o end
	end
	local function safe(f, ...)
		local r = {pcall(f, ...)}
		if not r[1] then r[2] = "error " .. tostring(r[2]):gsub("^.-:%d+: ", "") end
		say(unpack(r, 1, 2))
	end
	local function read(o, k) return o[k] end
	local function write(o, k, v) o[k] = v end
	local set_a, set_number, get_a = function(o, v) o.field_a = v end, function(o, v) o.number = v end, function(o) return o.field_a end
	local reader = setfenv(function() return some_global, mine, in_chain, off, missing end, env)
	function step(r)
		for i = 1, 5 do new(r) end
		for i = 1, 200 do
			local o, what = objects[r(#objects)], r(16)
			if what <= 3 then safe(read, o, names[r(#names)])
			elseif what <= 5 then
				local k = names[r(#names)]
				local v = r(50)
				if k == "ask" or k == "plain" or k == "other" or k == "__init" then v = nil end
				safe(write, o, k, v)
			elseif what == 6 then safe(write, o, r(5), "by number")  safe(read, o, r(5))
			elseif what == 7 then safe(set_a, o, r(9)) safe(get_a, o)
			elseif what == 8 then safe(set_number, o, r(9)) safe(read, o, "number")
			elseif what == 9 then local n = r(9) if kinds[o] ~= "alone" then safe(engine_asks, o, n) end
			elseif what == 10 then safe(read, tables[r(#tables)], globals[r(#globals)])
			elseif what == 11 then say(reader())
			elseif what == 12 then for i = 1, 3 do objects[r(#objects)] = nil objects[#objects + 1] = one() end
				local n = {} for _, x in pairs(objects) do n[#n + 1] = 0 end say(#n)
				local kept = {} for i = 1, 40 do if objects[i] ~= nil then kept[#kept + 1] = objects[i] end end objects = kept
			elseif what == 13 then some_global = r(9) chain.off = r(2) == 1 env.mine = r(3) > 1 and r(9) or nil
			elseif what == 14 then
				local n = r(9)
				if r(2) == 1 then one.ask = function(self, a) return a * n end else two.ask = nil two.other = function() return n end end
			elseif what == 15 then two.late = r(3) == 1 and r(9) or nil safe(read, o, "late")
			else collectgarbage() end
		end
		local text = table.concat(log, "\n")
		log = {}
		return text
	end
)lua";

static lua_State* make()
{
	using namespace luabind;
	lua_State* L = new_game();
	module(L)[
		class_<base, base_wrapper>("base").def(constructor<>())
			.def_readwrite("number", &base::number).def_readonly("read_only", &base::hidden)
			.property("two", &base::get_two, &base::set_two)
			.def("ask", &base::ask, &base_wrapper::ask_static).def("other", &base::other, &base_wrapper::other_static),
		def("engine_asks", &engine_asks)
	];
	run(L, script);
	return L;
}

static std::mt19937 numbers[2], flips(3);
static bool flipping = false;
template<int N> static int number(lua_State* L)
{
	if (flipping && flips() % 4 == 0)
		luabind::detail::near_tables = flips() % 2;
	lua_pushinteger(L, 1 + int(numbers[N]() % unsigned(luaL_checkint(L, 1))));
	return 1;
}

int main()
{
	luabind::set_error_callback([](lua_State*) {});
	luabind::set_pcall_callback(nullptr);
	size_t lines = 0, errors = 0;
	for (int round = 0; round < 40; ++round)
	{
		std::string text[2][50];
		for (int n = 0; n < 2; ++n)
		{
			numbers[n].seed(round);
			flipping = n == 1;
			luabind::detail::near_tables = n;
			lua_State* L = make();
			if (round % 2)
				run(L, "jit.off()");
			for (std::string& t : text[n])
			{
				lua_getglobal(L, "step");
				lua_pushcfunction(L, n ? &number<1> : &number<0>);
				if (lua_pcall(L, 1, 1, 0))
				{
					printf("step failed: %s\n", lua_tostring(L, -1));
					return 1;
				}
				t = lua_tostring(L, -1);
				lua_pop(L, 1);
			}
			lua_close(L);
		}
		for (int i = 0; i < 50; ++i)
		{
			if (text[0][i] != text[1][i])
			{
				size_t at = 0;
				while (text[0][i][at] == text[1][i][at])
					++at;
				at = at > 200 ? at - 200 : 0;
				printf("round %d step %d differs\n--- without\n%.400s\n--- with\n%.400s\n", round, i, &text[0][i][at], &text[1][i][at]);
				return 1;
			}
			for (size_t at = 0; at != std::string::npos; at = text[0][i].find('\n', at + 1))
			{
				++lines;
				errors += !text[0][i].compare(at + 1, 6, "false ");
			}
		}
	}
	printf("near: %zu answers the same with and without, %zu of them errors\n", lines, errors);
}
