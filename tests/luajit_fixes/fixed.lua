-- Faults of LuaJIT 2.0.4 that upstream's branch v2.0 has fixed. Every line must say ok; 2.0.4 crashes in "sub overflow" and
-- gives a wrong result in "select text". arg[1]: only this case. Each function runs often enough to be compiled; the right answer is what the interpreter gives.
jit.opt.start("hotloop=2", "hotexit=2")
local bad, only = 0, tonumber(arg and arg[1])
local count = 0
local function case(name, f)
	count = count + 1 if only and only ~= count then return end
	jit.off(f, true) local ok, want = pcall(f) want = tostring(want)
	jit.on(f, true) jit.flush() local ok2, got = pcall(f) got = tostring(got)
	if ok ~= ok2 or want ~= got then bad = bad + 1 print("FAIL", name, "interpreter " .. want:sub(1, 60), "compiled " .. got:sub(1, 60)) else print("ok", name) end
end
case("key -0", function()		-- compiled code made a second key "-0" beside 0
	local n = 0
	for i = 1, 60 do local t, z = {a = 1}, (i * 0.3 - i * 0.3) * -1 t[z] = i for k in pairs(t) do if k == 0 and 1 / k < 0 then n = n + 1 end end if t[0] ~= i then n = n + 1000 end end
	return n
end)
case("key NaN", function() local e = 0 local function put(t, k) t[k] = 1 end local nan = 0 / 0 for i = 1, 60 do local ok = pcall(put, {}, i < 40 and i + 0.5 or nan) if not ok then e = e + 1 end end return e end)
case("x - -0", function() local s, m = 0, tonumber("-0.0") for i = 1, 60 do local z = (i * 0.3 - i * 0.3) * -1 local y = z - m if 1 / y > 0 then s = s + 1 end end return s end)
case("sub limits", function() local s = "" for i = 1, 60 do local a = i < 40 and 2 or -2147483648 s = s .. #(("abcdef"):sub(a, i < 40 and 3 or 2147483647)) end return s end)
case("sub overflow", function() local n = 0 for i = 1, 60 do n = n + #(("abc"):sub(2147483647, -2147483648)) + #(("abc"):sub(-2147483648, 2147483647)) end return n end)
case("open upvalue", function()		-- the same function, once for a variable of this level and once of another
	local r = {}
	local function set(n) local x = 0 local function inc(d) for i = 1, d do x = x + 1 end return x end
		if n > 0 then local y = set(n - 1) return inc(5) + x + y end return inc(3) + x end
	for i = 1, 60 do r[#r + 1] = set(i % 4) end return table.concat(r, ",") end)
case("upvalue of caller", function()
	local s = 0 local x = 0 local function g() for i = 1, 3 do x = x + 1 end return x end
	local function h(k) local a, b, c = 1, 2, 3 if k % 2 == 0 then return g() + a end return (g()) end
	for i = 1, 90 do s = s + h(i) + x end return s end)
case("select name", function() local n = 0 local function f(...) local c = 0 for i = 1, 3 do c = c + (select(i, ...) or 0) end return c end for i = 1, 60 do n = n + f(i, 2, 3) end return n end)
case("select text", function() local n = 0 local function f(...) local c = 0 for i = 1, 60 do c = c + select(i % 3 == 0 and "2" or "1", ...) end return c end return f(3, 5, 7) end)
case("for start", function() local n = 0 for j = 1, 60 do local a = j < 30 and 1 or 1.5 for i = a, 4 do n = n + i end end return n end)
case("for limits", function() local n = 0 for j = 1, 60 do for i = 2147483646, 2147483647 do n = n + 1 end end return n end)
case("mod signs", function() local s = 0 for i = -60, 60 do for _, m in ipairs{3, -3, 0.5, 2 ^ 31, -2 ^ 31} do s = s * 3 % 1000003 + i % m end end return s end)
case("mod by 2^n", function() local s = 0 for i = -2147483648, -2147483588 do s = s + i % 8 + i % 2147483648 end return s end)
case("pow", function() local s = 0 for i = -30, 30 do s = s + 2 ^ i + (-2) ^ i + 1.5 ^ i + i ^ 2 + i ^ 65536 * 0 end return s end)
case("pow text", function() local s = 0 for i = 1, 60 do s = s + ("2") ^ i + i ^ "2" end return s end)
case("neg divide", function() local s = 0 for i = 1, 60 do s = s + -i / -3 + -(i / 7) + (0 - i) / (0 - 2) end return s end)
case("tobit", function() local s = 0 for i = 1, 60 do s = bit.bxor(s, bit.tobit(i * 2 ^ 26 + 0.5), bit.lshift(i, i), bit.rshift(-i, i), bit.ror(i, i + 32)) end return s end)
case("abc", function() local n = 0 local t = {} for i = 1, 100 do t[i] = i end for j = 1, 60 do for i = 1, 100 + j % 3 do n = n + (t[i] or 7) end end return n end)
case("abc negative", function() local n = 0 local t = {} for i = 1, 100 do t[i] = i end for j = 1, 60 do for i = -3, 3 do n = n + (t[i] or 5) + (t[i + 98] or 3) end end return n end)
case("next after set", function() local n = 0 for j = 1, 60 do local t = {} for i = 1, 20 do t["k" .. i] = i t["k" .. i - 3] = nil n = n + (t["k" .. i] or 100) end end return n end)
case("setmetatable", function() local n = 0 local mt = {__index = {x = 5}} for i = 1, 60 do local t = setmetatable({}, i % 5 == 0 and mt or nil) n = n + (t.x or 1) end return n end)
case("tail calls", function() local function a(n, s) if n == 0 then return s end return a(n - 1, s + n) end local r = 0 for i = 1, 60 do r = r + a(i, 0) end return r end)
case("varargs", function() local function f(...) local a, b, c = ... return (a or 0) + (b or 10) + (c or 100) end local n = 0 for i = 1, 60 do n = n + f(i) + f(i, 1) + f(i, 1, 2, 3) + f() end return n end)
case("pcall in loops", function() local n = 0 for i = 1, 90 do local ok, r = pcall(function(x) if x % 7 == 0 then error("e") end return x end, i) n = n + (ok and r or 1000) end return n end)
case("max nan", function() local s = "" for i = 1, 60 do local x = i > 50 and 0 / 0 or i s = s .. tostring(math.max(x, 3) == 3) .. tostring(math.min(3, x) == 3) end return s end)
case("text order", function() local n = 0 for i = 1, 90 do local a, b = "a" .. i, "a\0" .. i if a < b then n = n + 1 end if b <= a then n = n + 100 end if a .. "" == "a" .. i then n = n + 7 end end return n end)
os.exit(bad == 0 and 0 or 1)
