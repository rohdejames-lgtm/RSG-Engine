-- Prints what scripts can see of LuaJIT: numbers, texts, tables, errors. visible.txt holds the same from 2.0.4.
-- arg[1]: "off" without the compiler. The same text comes out with and without it.
if arg[1] == "off" then jit.off() else jit.on() jit.opt.start("hotloop=2", "hotexit=2") end
io.stdout:setvbuf("no")
local seed = 42
local function rnd(n) seed = (seed * 16807) % 2147483647 return seed % n end
local h1, h2, count = 0, 0, 0
local function add(s)			-- running sum over many results
	for i = 1, #s do h1 = (h1 * 31 + s:byte(i)) % 1000000007 h2 = (h2 * 131 + s:byte(i)) % 998244353 end
	count = count + 1
end
local function sum(name) print(name, count, h1, h2) h1, h2, count = 0, 0, 0 end
local function err(name, f, ...)
	local function all(...) local r = {...} for i = 1, select("#", ...) do r[i] = tostring(r[i]):gsub("0x%x+", "ADDR") end print(name, unpack(r)) end
	all(pcall(f, ...))
end

-- numbers from texts and back
for _, s in ipairs{"-0", "-0.0", " -0 ", "0x10", "-0x0", "1e400", "1e-400", "1e1048576", "0e99999999", "-1e2000000",
	"5e-324", "1.7976931348623157e308", "9007199254740993", "", " ", "1e", ".5", "5.", "0x", "1e+5", "nan", "inf", "0x1p4",
	"12345678901234567890", "1_0", "١"} do print("tonumber", s, tonumber(s), type(tonumber(s))) end
for i = 1, 40000 do
	local s = rnd(10 ^ (1 + rnd(9))) .. (rnd(2) == 0 and "." .. rnd(10 ^ (1 + rnd(9))) or "")
	if rnd(2) == 0 then s = s .. "e" .. (rnd(600) - 320) end
	if rnd(3) == 0 then s = "-" .. s end
	local n = tonumber(s)
	add(tostring(n)) add(("%.17g"):format(n))
	add(tostring(tonumber(s:reverse()))) add(tostring(tonumber(s, 16)))
end
sum("numbers")
print(-0, 0 * -1, tostring(-0.0), 1 / tonumber("-0"), 1 / -0.0, "0" * -1, "-0" + 0, 10 / "4", "3" ^ 2, "7" % 4, -7 % 4, 7 % -4)

-- math
local function m(f, name, ...) local r = {} for i = 1, select("#", ...) do r[i] = tostring(f((select(i, ...)))) end print(name, unpack(r)) end
local xs = {0.4, 0.5, 0.9, 1, 1.5, -0.4, -0.5, -0.9, -1, -1.5, 2 ^ 31, -2 ^ 31 - 0.5, 2 ^ 52 + 0.5, 1e300, -1e300, 1 / 0, -1 / 0}
m(math.floor, "floor", unpack(xs)) m(math.sqrt, "sqrt", 0, 2, -1, 1 / 0)
jit.off(true) jit.off(m) m(math.ceil, "ceil", unpack(xs))
for i = 1, 60 do assert(tostring(math.ceil(-0.9)) == "0") end
for i = 1, 20000 do
	local a, b = (rnd(20001) - 10000) / 8, (rnd(2001) - 1000) / 4
	add(tostring(math.floor(a)) .. tostring(math.ceil(a) + 0) .. math.max(a, b, 3) .. math.min(a, b) .. tostring(a % b) .. math.abs(a))
	add(tostring(a * b) .. tostring(a / b) .. tostring(a ^ 2) .. tostring(math.fmod(a, b == 0 and 1 or b)) .. tostring(a - b))
	add(bit.tohex(a) .. bit.bxor(a, b) .. bit.lshift(a, b) .. bit.arshift(a, 3) .. bit.rol(a, b) .. bit.bswap(a))
end
sum("math") jit.on(true)
if arg[1] == "off" then jit.off() end
local acc = 0
for i = 1, 30000 do
	local a, b = (i * 7919 % 20001 - 10000) / 8, (i * 104729 % 2001 - 1000) / 4 + 0.125
	acc = acc + math.floor(a) + math.max(a, b, 3) - math.min(a, b) + a % b + (i % 7) - (-i % 7) + a ^ 2 + (a - 0) + math.abs(b) + bit.band(i, 255)
	if a > b and i % 3 ~= 0 or not (a <= -b) then acc = acc - i end
end
print("loop", ("%.17g"):format(acc))
print("random", math.randomseed(1), math.random(), math.random(10), math.random(5, 9), math.random(1, 100000))

-- texts
print(("%d %5.2f %g %s %q %x %X %o %e %i %u %c%c|%-5s|%5s|%05d|%+d|%%"):format(3.0, 1.005, 1e20, "a", 'q"\n\\\r\0z', 255, 255, 8, 12345.678, -3, 7, 72, 105, "ab", "cd", 42, 5))
print(#("%c"):format(0), #("a%cb"):format(0), #("%s"):format("a\0b"), ("%s|%s|%s"):format(nil, true, 1.5), ("%.3s|%.0f"):format("abcdef", 0.5))
print(("hello world"):find("o w"), ("hello"):find("l+"), ("hello"):find("xyz"), ("a.b"):find(".", 1, true), ("abc"):find("", 10), ("k=v; x=y"):gsub("(%w+)=(%w+)", "%2=%1"))
print(("abc"):sub(-2), ("abc"):sub(2, -2), ("abc"):sub(0), ("abc"):sub(5), ("abc"):sub(-100, 100), ("abc"):byte(1, -1), ("x"):rep(3), ("x"):rep(-1), ("aBc"):upper(), ("aBc"):lower(), ("abc"):reverse(), ("abc"):len())
for i = 1, 20000 do
	local s = ("w%d_%x"):format(rnd(99999), rnd(9999))
	local a, b = rnd(14) - 6, rnd(14) - 6
	add(s:sub(a, b)) add(s:sub(a)) add(tostring((s:byte(a)))) add(s .. a .. b / 4) add(tostring(s:find("_", 1, true)))
	add(tostring(s < "w5") .. tostring(s == "w1_1") .. s:gsub("%d", {["1"] = "one", ["2"] = false}) .. (s:match("_(%x+)") or ""))
end
sum("texts")

-- tables: order of pairs, length, removal, sorting
local function order(t) for k, v in pairs(t) do add(tostring(k) .. "=" .. tostring(v)) end end
for round = 1, 300 do
	local t = {}
	for i = 1, rnd(200) do
		local k = rnd(4)
		if k == 0 then t[rnd(50)] = i elseif k == 1 then t["k" .. rnd(300)] = i elseif k == 2 then t[rnd(1000) / 8] = i
		else local d = "k" .. rnd(300) t[d] = nil end
		if i % 50 == 0 then order(t) add(tostring(#t)) end
	end
	order(t) add(tostring(#t)) add(tostring(next(t)))
	for k in pairs(t) do if rnd(2) == 0 then t[k] = nil end end
	if round % 10 == 0 then collectgarbage() end
	order(t)
	for i = 1, 20 do t["n" .. rnd(100)] = i end
	order(t)
end
sum("pairs")
do	-- keys whose text was collected and comes back while the table still holds the dead one
	local t, lost = {}, 0
	for round = 1, 200 do
		for i = 1, 64 do t["dead" .. round .. "_" .. i] = i end
		for i = 1, 64 do t["dead" .. round .. "_" .. i] = nil end
		collectgarbage("step", 50)
		for i = 1, 40 do local k = "dead" .. math.max(1, round - rnd(3)) .. "_" .. (1 + rnd(64)) t[k] = i if t[k] ~= i then lost = lost + 1 end end
		local seen = {} for k in pairs(t) do if seen[k] then lost = lost + 1 end seen[k] = true end
	end
	print("lost keys", lost)
end
print(#{1, 2, nil, 4}, #{nil, nil, 3}, #{n = 1}, #{1, 2, 3, nil}, table.maxn{1, 2, [10] = 3}, select("#", unpack({1, nil, 3}, 1, 3)))
local t = {5, 3, 8, 1} table.sort(t, function(a, b) return a > b end) table.insert(t, 2, 9) table.insert(t, 0) print(table.concat(t, ","), table.remove(t, 1), table.remove(t), table.remove({}), #t)
for round = 1, 200 do local s = {} for i = 1, rnd(60) do s[i] = rnd(40) end table.sort(s) add(table.concat(s, ",")) table.sort(s, function(a, b) return a % 7 < b % 7 end) add(table.concat(s, ",")) end
sum("sort")
local ctor = {a = 1, b = rnd(5), c = "x", [1] = 2, d = {}, e = nil, f = print and 1} for k, v in pairs(ctor) do add(k .. type(v)) end sum("constructor")

-- calls and closures
local function va(...) local a, b = ... return select("#", ...), a, b, (select(-1, ...)) end
print(va(1), va(1, nil), va(nil, nil, nil))
local fs = {} for i = 1, 100 do local x = i fs[i] = function(d) x = x + d return x end end
for r = 1, 5 do for i = 1, 100 do add(tostring(fs[i](i % 3))) end end sum("closures")
do local i = 1 repeat local u = i local f = function() return u end i = i + 1 if u % 7 == 3 then add(tostring(f())) end until f() >= 200 end sum("upvalues")
local mt = setmetatable({}, {__index = function(_, k) return k .. "!" end, __add = function(a, b) return 7 end, __eq = function() return true end,
	__lt = function() return true end, __le = function() return false end, __concat = function() return "cat" end, __call = function(_, x) return x end,
	__unm = function() return "neg" end, __tostring = function() return "obj" end, __len = function() return 99 end})
print(mt.foo, mt + 1, 1 + mt, mt < mt, mt <= mt, mt .. "x", "x" .. mt, mt(4), -mt, tostring(mt), #mt, rawequal(mt, {}))
local co = coroutine.wrap(function(a) for i = 1, 3 do a = coroutine.yield(a + i) end return "end" end) print(co(1), co(2), co(3), co(4)) err("dead", co)

-- errors
local nothing
err("index", function() return nothing.x end) err("index2", function() local q = {} return q.a.b end) err("call", function() nothing() end)
err("arith", function() return {} + 1 end) err("concat", function() return "a" .. {} end) err("compare", function() return 1 < "2" end)
err("compare2", function() return {} < {} end) err("len", function() return #nothing end) err("newindex", function() nothing.x = 1 end)
err("nil key", function() local q = {} q[nil] = 1 end) err("nan key", function() local q = {} q[0 / 0] = 1 end) err("text", error, "plain") err("text0", error, "plain", 0)
err("table", function() error({}) end) err("nil", error) err("assert", assert, false) err("assert2", assert, nil, "msg") err("assert3", assert, 1, 2)
err("tonumber", tonumber, "z", 99) err("tonumber2", tonumber) err("floor", math.floor, "x") err("max", math.max, "x") err("floor2", math.floor, {}) err("rep", string.rep) err("format", string.format, "%d", "x")
err("format2", string.format, "%y", 1) err("format3", string.format, "%d") err("find", string.find, "a", "[") err("gsub", string.gsub, "a", "a", "%2") err("concat2", table.concat, {1, {}, 3})
err("insert", table.insert, {}, 1, 2, 3) err("insert2", table.insert, nil, 1) err("sort", table.sort, {3, 1, "x"}) err("ipairs", ipairs) err("pairs", pairs, nil) err("next", next, {}, "nokey") err("setmt", setmetatable, 1, {})
err("select", select, 0) err("unpack", unpack, {}, 1, 1e7) err("random", math.random, 0) err("random2", math.random, 2, 1) err("char", string.char, 256) err("date", os.date, "*t", 86400 * 365)
err("getfenv", getfenv, 50) err("setfenv", setfenv, 50, {}) err("wrap", coroutine.wrap, 1) err("resume", coroutine.resume, 1) err("loadstring", loadstring, "x =") err("loadstring2", loadstring, "for") err("loadstring3", loadstring, "goto x")
err("loadstring4", loadstring, "x = 'abc") err("loadstring5", loadstring, "return 1 1") err("loadstring6", loadstring, "break") err("open", io.open, "/no/such/file") err("open2", io.open, "x", "zz") err("lines", io.lines, "/no/such/file") print("require", pcall(require, "no_such_module_x") == false)
err("proxy", newproxy, 1) err("gc", collectgarbage, "zz") err("gcstep", collectgarbage, "isrunning") err("time", os.time, {year = 2020, month = 5}) err("time2", os.time, {year = 2020, month = 5, day = 1, hour = 12}) err("bad arg", ("x").rep, "x", {}) err("self", function() return ("x"):bad() end)
local depth = 0 local function deep() depth = depth + 1 return 1 + deep() end
jit.off(deep) err("overflow", deep) print("depth", depth)
local function big(a) local b, c, d, e, f, g, h, i, j, k = a, a, a, a, a, a, a, a, a, a return big(a) + b + c + d + e + f + g + h + i + j + k end
local function many(...) return 1 + many(1, ...) end
local function meta() local q = setmetatable({}, {__index = function(t, k) return t[k .. "x"] end}) return q.a end
local function sorted() table.sort({3, 2, 1}, function(a, b) return sorted() < 1 end) end
for name, f in pairs{big = big} do err(name, f) end
err("many", many) err("meta", meta) err("sort in sort", sorted) err("unpack2", function() return unpack({}, 1, 70000) end) err("big in thread", coroutine.wrap(function() return big(1) end))
print("handler", xpcall(big, function(e) return "H:" .. e .. " " .. (debug.traceback("", 1):match("visible.lua") or "") end)) print("handler2", (xpcall(big, function(e) return big(e) end)))
for i = 1, 3 do err("big again", big) end
print("again", pcall(string.rep, "x", -1), select(2, xpcall(function() nothing.y = 1 end, function(e) return "H:" .. e end)))
local s = string.dump(function(a) local q = {x = a, y = 2, z = "t"} return q.x + q.y, q end, true) print("dump", #s) print((loadstring(s)(3)))
local info = debug.getinfo(1, "Sl") print(info.what, info.currentline > 0, debug.traceback("tb", 1):match("^[^\n]*"))
