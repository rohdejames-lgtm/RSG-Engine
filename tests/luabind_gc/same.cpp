// Everything a script can see of engine objects, printed. run.sh compares the output of the tree with the
// recorded output of the state before the userdata without finalizers (same.expected), also with a collector under stress.
#include "game.h"
#include <luabind/functor.hpp>

static const char script[] = R"lua(
stress = stress or function() end
local function try(name, f, ...)
	local r = {pcall(f, ...)}
	for i = 1, table.maxn(r) do r[i] = tostring(r[i]) end
	print(name, table.concat(r, " "))
	stress()
end
local v, w, o = vector():set(1, 2, 3), vector():set(1, 2, 3), object_by_id(1)
try("fields", function() v.x = v.x + 1 return v.x, v.y, v.z, use_vec(v) end)
try("chain", function() return rawequal(v:set(5, 6, 7), v), v:add(w).y, v:set(w).z end)
try("copy", function() local p = o:position() p.x = 99 return p.x, o:position().x end)
try("reference", function() return o:position_ref().x, use_vec(o:position_ref()) end)
try("type", function() return type(v), type(o), type(v.set), v.nothing, o.nothing end)
try("tostring", function() return tostring(v), tostring(o), tostring(task("a")), tostring(CTime()) end)
try("same metatable", function() return getmetatable(v) == getmetatable(o), getmetatable(v) == getmetatable(task("b")) end)
try("gc in metatable", function() return type(getmetatable(v).__gc), type(getmetatable(o).__gc) end)
try("metatable hook", function() getmetatable(CTime()).__persist = function(t) return "saved" .. t:value() end
	return getmetatable(now()).__persist(now()), type(getmetatable(v).__persist) end)
try("not equal", function() return rawequal(object_by_id(1), object_by_id(1)), rawequal(o, o), o == o end)
try("eq without operator", function() return object_by_id(1) == object_by_id(1) end)
try("eq vectors", function() return v == w end)
try("eq operator", function() return now() == now(), CTime() == now(), CTime(3) < now(), CTime(3) == CTime(3) end)
try("table keys", function() local t = {} t[object_by_id(1)] = 1 t[o] = 2 t[v] = 3
	local n = 0 for k in pairs(t) do n = n + 1 end return t[object_by_id(1)], t[o], t[v], t[w], n end)
try("own fields", function() o.mine = 5 v.mine = {1, 2} stress() return o.mine, #v.mine, object_by_id(1).mine, w.mine end)
try("field again", function() o.mine = nil o.other = "x" return o.mine, o.other end)
try("nil key", function() return v[nil], o[1] end)
try("concat", function() return o .. "a" end)
try("arithmetic", function() return v + w end)
try("call", function() return o() end)
try("length", function() return #o end)
try("const", function() return o:const_self():id() end)
try("const to nonconst", function() return o:const_self():see(o, v) end)
try("missing argument", function() return object_by_id(99), object_by_id(2):section() end)
try("many", function() local s = 0 for i = 1, 3000 do local a = object_by_id(i % 3) s = s + a:position():add(w).x + a:see(a, a:position()) end return s end)
try("kept", function()
	local keep = {} for i = 1, 500 do keep[i] = vector():set(i, i, i) keep[i].tag = {i} keep[-i] = object_by_id(i % 3) end stress()
	local s = 0 for i = 1, 500 do s = s + keep[i].x + keep[i].tag[1] + keep[-i]:id() end return s end)
try("weak keys", function() local t = setmetatable({}, {__mode = "k"}) t[vector()] = 1 t[o] = 2 collectgarbage() collectgarbage() collectgarbage()
	local n = 0 for k in pairs(t) do n = n + 1 end return n end)
try("weak values", function() local t = setmetatable({}, {__mode = "v"}) t[1] = vector() t[2] = o t[3] = object_by_id(2) t[4] = task("w") collectgarbage() collectgarbage()
	return t[1], t[2] == o, t[3], t[4] end)
try("fields die", function() local t = setmetatable({}, {__mode = "v"}) do local a = vector() a.t = {} t[1] = a.t local b = object_by_id(2) b.t = {} b.u = {} t[2] = b.t t[3] = b.u end
	collectgarbage() collectgarbage() collectgarbage() return t[1], t[2], t[3] end)
try("fields live", function() local t = setmetatable({}, {__mode = "v"}) local a = vector() a.t = {} t[1] = a.t
	collectgarbage() collectgarbage() collectgarbage() return type(t[1]), t[1] == a.t end)
try("tasks", function() for i = 1, 200 do local t = task("t" .. i) t.note = i end return task("x"):get(), task(task("y")):get() end)

try("dependencies", function() local t, a = setmetatable({}, {__mode = "v"}), object_by_id(1) for i = 1, 5 do t[i] = vector() a:look_at(t[i]) end t[6] = vector()
	a.f = vector() t[7] = a.f collectgarbage() collectgarbage() collectgarbage() local n = 0 for k in pairs(t) do n = n + 1 end a:id() a = nil
	collectgarbage() collectgarbage() collectgarbage() local m = 0 for k in pairs(t) do m = m + 1 end return n, m end)

class "looks" (property_evaluator)
function looks:__init(name) super() self.name = name end
function looks:evaluate() stress() return self.name == "yes" and self.object ~= nil and self.object:id() == 1 end
function looks:__finalize() finalized = (finalized or 0) + 1 end
class "looks_more" (looks)
function looks_more:__init(name) looks.__init(self, name) super(name) end
class "place" (vector)
function place:__init(x) super() self:set(x, x, x) end
try("lua class", function() local e = looks("yes") e:setup(o) return e:evaluate(), e.name, tostring(e), e.object:id() end)
try("lua class on plain data", function() local p = place(4) p.k = 1 return p.x, use_vec(p), p.k, p:distance_to(w) end)
plan = planner()
try("handed over", function() for i = 1, 20 do local e = looks(i % 2 == 0 and "yes" or "no") e:setup(o) plan:add_evaluator(i, e) end end)
try("constructed wrapped", function() local e = property_evaluator() return e:evaluate() end)
coroutine.wrap(function() try("coroutine", function() local a = object_by_id(2) co = a return a:position().x end) end)()
try("after coroutine", function() stress() return co:id() end)
)lua";

static int stress(lua_State* L)
{
	lua_gc(L, LUA_GCCOLLECT, 0);
	return 0;
}

int main(int argc, char** argv)
{
	const bool hard = argc > 1 && !strcmp(argv[1], "hard");
#ifdef USERDATA_SLOT
	luabind::userdata_slot::enabled = getenv("OBJECT_CACHE") != nullptr;
#endif
	for (int i = 0; i < 3; ++i)
		objects().push_back(new game_object(i));
	for (int round = 0; round < 2; ++round)
	{
		lua_State* L = new_game();
		if (hard)
		{
			// A collection every few allocations
			lua_gc(L, LUA_GCSETPAUSE, 1);
			lua_gc(L, LUA_GCSETSTEPMUL, 100000);
			lua_pushcfunction(L, &stress);
			lua_setglobal(L, "stress");
		}
		run(L, script);

		// The engine's calls
		float sum = 0;
		int yes = 0;
		run(L, "function on_see(a, b, at, d) stress() at.x = at.x + 1 return a:id() * 100 + b:position().y + at.x + d end");
		lua_getglobal(L, "on_see");
		luabind::detail::lua_reference ref;
		ref.set(L);
		{
			luabind::functor<float> on_see(L, ref);
			for (int i = 0; i < 1000; ++i)
			{
				const vec at = {float(i), 0, 0};
				sum += on_see(objects()[i % 3], objects()[(i + 1) % 3], at, 0.5f);
			}
		}
		{
			luabind::object globals = luabind::get_globals(L);
			planner* p = luabind::object_cast<planner*>(globals["plan"]);
			for (int i = 0; i < 50; ++i)
				for (evaluator* e : p->list)
					yes += e->evaluate();
			// back references: the same Lua object comes back
			luabind::object same = luabind::object(L, p->list[1]);
			printf("engine: sum %.1f yes %d name %s\n", sum, yes, luabind::object_cast<const char*>(same["name"]));
		}
		run(L, "plan = nil collectgarbage() collectgarbage() collectgarbage() print('finalized', finalized)");
		printf("tasks alive %d\n", task::alive);
		ref.reset();
		lua_close(L);
		printf("closed: tasks %d evaluators %d errors %d\n", task::alive, evaluator::alive, failed_calls);
	}
}
