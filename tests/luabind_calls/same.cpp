// What scripts can see of the calls between Lua and C++, printed: results, errors, nil and wrong arguments, inheritance,
// Lua classes from engine classes, overloads, coroutines, changed classes. run.sh compares the output with same.expected,
// recorded with the tree before the shortcuts (luaJIT_setindex, direct calls, remembered casts).
#include "game.h"
#include <luabind/functor.hpp>

struct base_a { int a = 10; virtual ~base_a() {} int get_a() const { return a; } virtual int who() const { return 1; } };
struct base_b { int b = 20; virtual ~base_b() {} int get_b() const { return b; } int name_b(const char* s) { return int(strlen(s)) + b; } };
struct both : base_a, base_b { int c = 30; int get_c() const { return c; } int who() const override { return 2; } };
struct deeper : both { int d = 40; };
struct unrelated { int u = 1; };

static int take_b(base_b* b) { return b ? b->b : -1; }
static int take_b_const(const base_b& b) { return b.b; }
static int over(int) { return 1; }
static int over_s(const char*) { return 2; }
static int over_b(base_b*) { return 3; }
static int over_a(const base_a*) { return 4; }
static int over_2(int, int) { return 5; }

struct chooser
{
	int f(int) { return 1; }
	int f(const char*) { return 2; }
	int f(base_a*) { return 3; }
	int f(base_b*) const { return 4; }
	int f(int, bool) { return 5; }
	int f(const vec&) { return 6; }
	int g() { return 7; }
	int g() const { return 8; }
	const chooser* as_const() const { return this; }
	int one(int a, const char* s, base_b* b) { return a + (s ? int(strlen(s)) : 0) + (b ? b->b : 0); }
	int prop = 5;
	int get_prop() const { return prop * 2; }
	void set_prop(int v) { prop = v; }
	void push(luabind::object o) { o["seen"] = 1; }
};

struct worker
{
	static inline int calls = 0;
	virtual ~worker() {}
	virtual int update(int dt) { ++calls; return dt; }
	virtual const char* name() { return "engine"; }
};
struct worker_wrapper : worker, luabind::wrap_base
{
	int update(int dt) override { return luabind::call_member<int>(this, "update", dt); }
	static int update_static(worker* w, int dt) { return w->worker::update(dt); }
	const char* name() override { return luabind::call_member<const char*>(this, "name"); }
	static const char* name_static(worker* w) { return w->worker::name(); }
};
static int run_worker(worker* w, int dt) { return w->update(dt); }
static worker* same_worker(worker* w) { return w; }
static std::string worker_name(worker* w) { return w->name(); }

static const char script[] = R"lua(
local function show(x) local t = type(x) if t == "userdata" then return tostring(x) elseif t == "function" or t == "table" then return t end return tostring(x) end
local function try(name, f, ...)
	local r, n = {pcall(f, ...)}, 0
	for i = 1, 8 do if r[i] ~= nil then n = i end end
	for i = 1, n do r[i] = show(r[i]) end
	print(name, table.concat(r, " "))
end
-- Everything twice and more: the first use of a class builds its tables
for round = 1, 3 do
	print("round", round)
	local o, v, d, c = object_by_id(1), vector():set(1, 2, 3), deeper(), chooser()
	try("missing member", function() return o.nothing, v.nothing, d.nothing, c.nothing end)
	try("missing method", function() return o:nothing() end)
	try("odd keys", function() return o[1], o[1.5], v["x\0y"], v["x"], v["\0"], v[""], o["1"] end)
	try("boolean key", function() return o[nil] end)
	try("ok", function() return o.__ok, v.__ok, d.__ok, o["__ok\0a"] end)
	try("ok set", function() o.__ok = 5 return o.__ok end)
	try("fields", function() v.x = 7 v.own = "own" return v.x, v.own, v.y, vector().own end)
	try("field hides method", function() local p = o:position() p.set = 3 return p.set, v.set end)
	try("field over property", function() local p = vector() p.x = 4 p.y = "5" return p.x, p.y end)
	try("inherited property", function() return d.a, d.b, d.c, d.d end)
	try("inherited set", function() d.a = 1 d.b = 2 d.c = 3 d.d = 4 return d.a, d.b, d.c, d.d, d:get_a(), d:get_b(), d:get_c() end)
	try("read only", function() d.ro = 9 return d.ro end)
	try("property function", function() c.prop = 21 return c.prop end)
	try("inherited call", function() return d:who(), d:name_b("four"), base_a():who() end)
	try("casts", function() return take_b(d), take_b(nil), take_b_const(d), take_b(both()) end)
	try("wrong object", function() return take_over(unrelated()) end)
	try("overloads", function() return take_over(1), take_over("s"), take_over(base_b()), take_over(base_a()), take_over(1, 2) end)
	try("overload ambiguous", function() return take_over(both()) end)
	try("overload nil", function() return take_over(nil) end)
	try("overload none", function() return take_over({}) end)
	try("overload count", function() return take_over(1, 2, 3) end)
	try("methods", function() return c:f(1), c:f("a"), c:f(base_a()), c:f(base_b()), c:f(1, true), c:f(v) end)
	try("method number string", function() return c:f("12") end)
	try("method ambiguous", function() return c:f(d) end)
	try("method nil", function() return c:f(nil) end)
	try("method wrong", function() return c:f({}) end)
	try("method wrong object", function() return c:f(unrelated()) end)
	try("method count", function() return c:f(1, 2, 3, 4) end)
	try("method no self", function() return c.f(1) end)
	try("const", function() return c:g(), c:as_const():g() end)
	try("const only", function() return c:as_const():f(1) end)
	try("single nil", function() return c:one(1, nil, nil), c:one(1, "ab", nil), c:one(1, "ab", d), c:one(nil, "a", nil) end)
	try("single fewer", function() return base_b():name_b("ab", 1, 2), v:set() end)
	try("single more", function() return c:one(1, "a", nil, 4, 5) end)
	try("object argument", function() local t = {} c:push(t) return t.seen end)
	try("enum", function() return kinds.one, kinds.two, kinds.big, kinds.minus end)
	try("enum missing", function() return kinds.three end)
	try("enum odd", function() return kinds["one\0"], kinds[1], kinds.kinds end)
	try("class function", function() return type(chooser.f), type(chooser.g), chooser.nothing end)
	try("static form", function() return chooser.g(c) end)
	try("class set", function() kinds.added = 3 kinds.two = 22 return kinds.added, kinds.two, kinds().added end)
	try("class unset", function() kinds.added = nil kinds.two = nil return kinds.added, kinds.two end)
	try("class patched", function() game_object.extra = function(self, n) return self:id() + n end return o:extra(5), object_by_id(2):extra(1) end)
	try("class method replaced", function()
		local old = base_b.get_b rawset(_G, "count_b", 0)
		local first = base_b():get_b()
		base_b.get_b = function(self) count_b = count_b + 1 return 77 end
		return first, base_b():get_b(), count_b, d:get_b() end)
	try("operators", function() return v == v, tostring(o), now() == now() end)
	try("operator missing", function() return o + 1 end)
	try("index chain", function() local t = setmetatable({}, {__index = o}) return type(t.id), t.nothing end)
	try("index chain property", function() local t = setmetatable({}, {__index = v}) return t.x, type(t.set) end)
	try("getmetatable", function() local m = getmetatable(o) return m.__luabind_class, type(m.__index), m == getmetatable(v) end)
	try("foreign userdata", function() return take_over(newproxy(true)) end)
	try("foreign marked", function() local p = newproxy(true) getmetatable(p).other = true return c:f(p) end)
end
class "my_worker" (worker)
function my_worker:__init(n) super() self.n = n self.log = {} end
function my_worker:update(dt) self.n = self.n + dt return self.n end
class "my_worker2" (my_worker)
function my_worker2:__init(n) super(n) end
function my_worker2:name() return "lua " .. my_worker.name(self) end
class "my_plain"
function my_plain:__init(n) self.n = n end
function my_plain:get() return self.n, self.missing end
function my_plain:__add(o) return my_plain(self.n + o.n) end
class "my_vec" (vector)
function my_vec:__init(x) super() self:set(x, 0, 0) end
class "my_deeper" (deeper)
function my_deeper:__init() super() end
function my_deeper:get_c() return -1 end
for round = 1, 3 do
	local a, b, w = my_worker(5), my_worker2(6), worker()
	try("lua class", function() return a:update(1), run_worker(a, 2), run_worker(b, 1), run_worker(w, 9) end)
	try("lua class default", function() return worker_name(a), worker_name(b), worker_name(w), a:name(), b:name() end)
	try("same object", function() return same_worker(a) == a, same_worker(a).n, rawequal(same_worker(b), b) end)
	try("lua class members", function() return a.n, a.missing, a.log, b.n, a.__ok, a[1], a[nil] end)
	try("lua class number key", function() a[1] = "one" return a[1], a["1"] end)
	try("instance method", function() a.update = function(self, dt) return dt * 100 end return a:update(2), run_worker(a, 2) end)
	try("class changed", function() my_worker.extra = function() return "extra" end return a.extra(), b.extra end)
	try("plain", function() local p, q = my_plain(1), my_plain(2) return p:get(), (p + q).n, q.missing end)
	try("plain nil", function() return my_plain(1):nothing() end)
	try("on data", function() local p = my_vec(4) p.y = 2 return p.x, p.y, use_vec(p), p.nothing, p:distance_to(vector():set(0, 0, 0)) end)
	try("on hierarchy", function() local p = my_deeper() return p.a, p.d, p:get_c(), deeper.get_a(p), take_b(p), p:who() end)
	try("statics", function() return my_plain.get, my_plain.nothing, type(my_worker.update) end)
	try("lua error in callback", function() a.update = nil my_worker2.bad = function() error("bad") end return b:bad() end)
	try("wrong self", function() return my_worker.update({n = 1}, 2) end)
end
-- Loops hot enough for the trace compiler, with members that the shortcut finds, misses, and calls
try("hot", function()
	local s, o, v, a = 0, object_by_id(2), vector():set(1, 2, 3), my_worker(0)
	for i = 1, 5000 do
		s = s + o:id() + v.x + (o.nothing and 1 or 0) + kinds.two + (unknown_global and 1 or 0)
		a.n = i s = s + a.n + (a.missing and 1 or 0)
	end
	return s end)
try("hot changing", function()
	local s, list = 0, {object_by_id(1), vector():set(1, 2, 3), my_plain(3), {id = 5, x = 6, n = 7}, my_worker(8)}
	for i = 1, 5000 do local e = list[i % 5 + 1] s = s + (type(e.id) == "number" and e.id or 0) + (e.x or 0) + (e.n or 0) end
	return s end)
try("hot functions", function()
	local f, s = {}, 0
	for i = 1, 300 do f[i] = loadstring("return function(o) local s = 0 for i = 1, 3 do s = s + o:id() * " .. i .. " end return s end")() end
	local o = object_by_id(1)
	for r = 1, 400 do for i = 1, 300 do s = s + f[i](o) end end
	return s end)
local co = coroutine.wrap(function(x) while true do x = coroutine.yield(x:id(), x.nothing, kinds.one, my_worker(x:id()).n) end end)
try("coroutine", function() return co(object_by_id(1)) end)
try("coroutine again", function() return co(object_by_id(2)) end)
try("dofile", function() local f = setfenv(function() return pairs, nothing_here, kinds.two end, setmetatable({}, {__index = _G})) return f() end)
)lua";

int main(int argc, char** argv)
{
	using namespace luabind;
	for (int i = 0; i < 3; ++i)
		objects().push_back(new game_object(i));
	for (int state = 0; state < 2; ++state)
	{
		lua_State* L = new_game();
		module(L)[
			class_<base_a>("base_a").def(constructor<>()).def_readwrite("a", &base_a::a).def("get_a", &base_a::get_a).def("who", &base_a::who),
			class_<base_b>("base_b").def(constructor<>()).def_readwrite("b", &base_b::b).def("get_b", &base_b::get_b).def("name_b", &base_b::name_b),
			class_<both, bases<base_a, base_b>>("both").def(constructor<>()).def_readwrite("c", &both::c).def_readonly("ro", &both::c).def("get_c", &both::get_c),
			class_<deeper, both>("deeper").def(constructor<>()).def_readwrite("d", &deeper::d),
			class_<unrelated>("unrelated").def(constructor<>()),
			class_<chooser>("chooser").def(constructor<>())
				.def("f", (int (chooser::*)(int)) &chooser::f).def("f", (int (chooser::*)(const char*)) &chooser::f)
				.def("f", (int (chooser::*)(base_a*)) &chooser::f).def("f", (int (chooser::*)(base_b*) const) &chooser::f)
				.def("f", (int (chooser::*)(int, bool)) &chooser::f).def("f", (int (chooser::*)(const vec&)) &chooser::f)
				.def("g", (int (chooser::*)()) &chooser::g).def("g", (int (chooser::*)() const) &chooser::g)
				.def("as_const", &chooser::as_const).def("one", &chooser::one).def("push", &chooser::push)
				.property("prop", &chooser::get_prop, &chooser::set_prop),
			class_<worker, worker_wrapper>("worker").def(constructor<>())
				.def("update", &worker::update, &worker_wrapper::update_static).def("name", &worker::name, &worker_wrapper::name_static),
			def("take_b", &take_b), def("take_b_const", &take_b_const),
			def("take_over", &over), def("take_over", &over_s), def("take_over", &over_b), def("take_over", &over_a), def("take_over", &over_2),
			def("run_worker", &run_worker), def("same_worker", &same_worker)
		];
		struct kinds {};
		module(L)[class_<kinds>("kinds").def(constructor<>()).enum_("kinds")[value("one", 1), value("two", 2), value("big", 1000000), value("minus", -7)]];
		lua_pushcfunction(L, [](lua_State* L) -> int {
			object o(L);
			lua_pushvalue(L, 1);
			o.set();
			lua_pushstring(L, worker_name(object_cast<worker*>(o)).c_str());
			return 1; });
		lua_setglobal(L, "worker_name");
		if (argc > 1)
		{
			lua_gc(L, LUA_GCSETPAUSE, 1);
			lua_gc(L, LUA_GCSETSTEPMUL, 100000);
		}
		run(L, script);
		lua_close(L);
		printf("closed: evaluators %d calls %d errors %d\n", evaluator::alive, worker::calls, failed_calls);
	}
}
