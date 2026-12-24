-- Random scripts over the engine of engine.h. The same seed gives the same scripts and the same events; what they give
-- must not depend on lua_trace_engine_calls. Returns the transcript as a table of lines.
local seed, rounds = ...
math.randomseed(seed)
local rnd = math.random
local function pick(t) return t[rnd(#t)] end
local out = {}
local function note(...) out[#out + 1] = table.concat({...}, " ") end

-- a is mostly an object, b too, v a vector, n a number, s a text, l a list of objects
local objects = { "a", "a", "a", "b", "b", "l[i % #l + 1]", "l[n % #l + 1]" }
local function num(o)
	return pick {
		function() return o .. ":id()" end, function() return o .. ":id()" end, function() return o .. ":light()" end,
		function() return o .. ":memory_time(" .. pick(objects) .. ")" end, function() return o .. ":distance_to(" .. pick(objects) .. ")" end,
		function() return o .. ":plus(" .. pick { "i", "n", "3", "-7", "i * 0.5", "'12'", "n + 0.25", "2^31" } .. ")" end,
		function() return o .. ".health" end, function() return "v." .. pick { "x", "y", "z" } end,
		function() return "time_global()" end, function() return "level.hours()" end, function() return "#" .. o .. ":section()" end,
		function() return o .. ":moody()" end, function() return "game_object.enemy" end,
		function() return "v:distance_to(v)" end, function() return "(" .. o .. ".extra or 1)" end,
	}()
end
local function cond(o)
	return pick {
		function() return o .. ":alive()" end, function() return o .. ":see(" .. pick(objects) .. ")" end,
		function() return o .. ":see(s)" end, function() return o .. ":wounded()" end, function() return o .. ":is(s)" end,
		function() return o .. ":is(" .. o .. ":section())" end, function() return o .. ":section() == s" end,
		function() return o .. ".nothing" end, function() return num(o) .. " > " .. num(pick(objects)) end,
		function() return o .. " and " .. o .. ":alive()" end, function() return "game_object.nothing" end,
	}()
end
local odd = {
	"r = r + (a:id(1) or 0)", "r = r + (a:memory_time() or 0)", "a:wounded(i % 2 == 0)",
	"r = r + a:memory_time(v)", "r = r + time_global(1)", "r = r + a:plus(nil)", "r = r + (v:id() or 0)", "a:see(5)",
	"t[#t + 1] = a:section()", "r = r + #(a:section() .. i)", "a.extra = i", "b.health = i % 4", "v.x = i", "t[1], t[2], t[3] = a:id(), b:alive(), a.health",
}
local function block(depth)
	local lines = {}
	for i = 1, rnd(3) do
		local o, k = pick(objects), rnd(20)
		if k <= 8 or depth > 2 then lines[i] = "r = r + " .. num(o) .. pick { "", " * 0.5", " - " .. num(o) }
		elseif k <= 14 then lines[i] = "if " .. cond(o) .. " then " .. block(depth + 1) .. (rnd(2) == 1 and " else " .. block(depth + 1) or "") .. " end"
		elseif k <= 16 then lines[i] = "for i = 1, " .. rnd(4) .. " do " .. block(depth + 1) .. " end"
		elseif k == 17 then lines[i] = "t.last = " .. cond(o)
		elseif k == 18 then lines[i] = pick(odd)
		else lines[i] = "r = r + helper(" .. o .. ", " .. pick(objects) .. ")" end
	end
	return table.concat(lines, "\n")
end
function helper(a, b)
	if a:alive() and a:see(b) then return a:memory_time(b) end
	return b:id()
end
local functions, texts = {}, {}
for i = 1, 14 do
	local text = "local a, b, v, n, s, l = ...\nlocal r, t = 0, {}\nfor i = 1, n do\n" .. block(0) ..
		"\nend\nreturn r, #t, tostring(t[1]), tostring(t.last)"
	functions[i] = assert(loadstring(text, "=f" .. i))
	texts[i] = text
end

class "special" (game_object)
function special:__init(id) super(id) self.extra = id end
function special:light() return 5 end

local all, dead = {}, {}
for i = 1, 30 do all[i] = object_by_id(i) end
all[31], all[32] = special(3), special(26)
local v = vector():set(1, 2, 3)
local methods = class_info(all[1]).methods
local names = { "id", "alive", "light", "memory_time", "section", "nothing" }
local original = {}
for _, name in ipairs(names) do original[name] = methods[name] end
local replaced = { function(self) return 1 end, function(self, o) return 2 end, function(self) return original.id(self) + 1 end, false }

for round = 1, rounds do
	if rnd(12) == 1 then
		local e, i = rnd(11), rnd(30)
		note("event", e, i)
		if e == 1 then destroy(i)
		elseif e == 2 then local n = pick(names) rawset(methods, n, pick(replaced) or original[n])
		elseif e == 3 then local n = pick(names) game_object[n] = pick(replaced) or original[n]
		elseif e == 4 then pcall(function() all[i][pick(names)] = pick(replaced) or nil end)
		elseif e == 5 then pcall(function() all[i].extra = rnd(9) end)
		elseif e == 6 then pcall(function() all[i].health = rnd(3) - 1 end)
		elseif e == 7 then advance(rnd(500))
		elseif e == 8 then all[i] = object_by_id(i)
		elseif e == 9 then collectgarbage()
		elseif e == 10 then for _, n in ipairs(names) do rawset(methods, n, original[n]) end
		else v = vector():set(rnd(9), rnd(9), rnd(9)) end
	end
	local f, l = rnd(#functions), {}
	for i = 1, 5 do l[i] = all[rnd(#all)] end
	local a, b = all[rnd(#all)], all[rnd(#all)]
	local k = rnd(60)
	if k == 1 then a = nil elseif k == 2 then b = nil elseif k == 3 then b = 7 elseif k == 4 then a = v elseif k == 5 then l[2] = false end
	local n = rnd(40)
	local results = { pcall(functions[f], a, b, k == 6 and all[1] or v, n, "sim_" .. rnd(0, 5), l) }
	for i = 1, #results do results[i] = tostring(results[i]):gsub("0x%x+", "ptr") end
	note(round, "f" .. f, n, table.concat(results, " "), take_log())
end
return out, texts
