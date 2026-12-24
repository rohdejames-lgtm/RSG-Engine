-- Random programs, each run by the interpreter and compiled: the results must be the same. arg: first seed, programs.
-- SRC=1 prints the ones that differ.
-- Left out, because LuaJIT leaves them open or compiled code always differed: bit.* with fractions or beyond 2^51,
-- math.max and min with NaN, the sign of zero (n adds 0), fractional positions for sub (compiled code rounds them, the
-- interpreter cuts them off). Prints one sum over all results, so that two versions of LuaJIT can be compared as well.
local first, programs = tonumber(arg[1] or 1), tonumber(arg[2] or 300)
jit.opt.start("hotloop=3", "hotexit=2", "maxtrace=4000")
local seed
local function rnd(n) seed = (seed * 16807) % 2147483647 return seed % n + 1 end
local function pick(t) return t[rnd(#t)] end
local num, str
local vars = {"a", "b", "c", "i", "u"}
local function atom() local r = rnd(8)
	if r <= 5 then return pick(vars) elseif r == 6 then return pick{"0", "1", "-1", "2", "3.5", "-0.25", "255", "2147483647", "-2147483648", "1e10", "0.1"}
	elseif r == 7 then return "t[" .. pick{"i % 8 + 1", "1", "8", "(a % 5) - (a % 5) % 1", "9", "b"} .. "]" else return "t." .. pick{"x", "y", "z"} end end
function num(d)
	if d <= 0 then return "n(" .. atom() .. ")" end
	local r, a, b = rnd(16), num(d - 1 - rnd(2) + 1), num(d - 2)
	if r <= 6 then return "(" .. a .. pick{" + ", " - ", " * ", " + ", " - "} .. b .. ")" elseif r == 7 then return "(" .. a .. " / " .. b .. ")" elseif r == 8 then return "(" .. a .. " % " .. b .. ")"
	elseif r == 9 then return "(- " .. a .. ")" elseif r == 10 then return "bit." .. pick{"band", "bor", "bxor", "lshift", "rshift", "arshift", "rol", "ror"} .. "(w(" .. a .. "), w(" .. b .. "))"	-- w: undefined for fractions and beyond 2^51
	elseif r == 11 then return "math." .. pick{"floor", "abs"} .. "(" .. a .. ")" elseif r == 12 then return "math." .. pick{"max", "min"} .. "(n(" .. a .. "), n(" .. b .. "))"	-- n: open for NaN
	
	elseif r == 13 then return "#" .. str(1) elseif r == 14 then return "f" .. rnd(3) .. "(" .. a .. ", " .. b .. ")" elseif r == 15 then return "n(tonumber(" .. str(1) .. "))"
	else return "(" .. a .. pick{" < ", " <= ", " == ", " ~= ", " > "} .. b .. " and " .. num(d - 2) .. " or " .. num(d - 2) .. ")" end end
function str(d) local r = rnd(6)
	if r <= 2 then return "s" elseif r == 3 then return "tostring(n(" .. num(d - 1) .. "))" elseif r == 4 then return "s:sub(w(" .. num(0) .. "), w(" .. num(0) .. "))" elseif r == 5 then return "(s:sub(1, 9) .. " .. num(0) .. ")" else return '("k" .. i % 7)' end end
local function block(d, depth)
	local o = {}
	for _ = 1, 1 + rnd(4) do
		local r = rnd(13)
		if r <= 4 then o[#o + 1] = pick{"a", "b", "c", "u"} .. " = " .. num(3)
		elseif r == 5 then o[#o + 1] = "s = " .. str(2) .. " s = s:sub(1, 30)" elseif r == 6 then o[#o + 1] = "t[n(" .. atom() .. ") % 12] = " .. num(2) elseif r == 7 then o[#o + 1] = "t." .. pick{"x", "y", "z"} .. " = " .. pick{num(2), "nil", num(1)}
		elseif r == 8 and depth > 0 then o[#o + 1] = "if " .. num(1) .. pick{" < ", " == ", " >= "} .. num(1) .. " then\n" .. block(d, depth - 1) .. "\nelse\n" .. block(d, depth - 1) .. "\nend"
		elseif r == 9 and depth > 0 then o[#o + 1] = "for j = " .. pick{"1, 6", "5, 1, -1", "1, i % 9", "0.5, 4", "-2, 2"} .. " do a = a + j t[j] = " .. num(1) .. "\n" .. block(d, depth - 1) .. "\nend"
		elseif r == 10 then o[#o + 1] = "for k, v in pairs(t) do if type(v) == 'number' then c = n(c + v % 7) end end" elseif r == 11 then o[#o + 1] = "for k, v in ipairs(t) do c = c + n(v) % 5 end"
		elseif r == 12 then o[#o + 1] = "t[s] = i if i % 5 == 0 then t[s] = nil end" else o[#o + 1] = "do local g = function(x) u = u + x return u end b = n(g(" .. num(1) .. ")) end" end
	end
	return table.concat(o, "\n")
end
local h1, h2, bad, errors = 0, 0, 0, 0
for p = first, first + programs - 1 do
	seed = p * 7919 + 1
	local src = [[local out, t, a, b, c, s, u = {}, {1, 2, 3, 4, x = 1, y = 2.5}, 1, 2, 3, "7", 0
local function n(v) v = tonumber(v) or 1 if v ~= v or v > 1e15 or v < -1e15 then return 3 end return v + 0 end
local function w(v) v = n(v) return v - v % 1 end
local function f1(x, y) if x > y then return x - y end return u + 1 end
local function f2(x, y) u = n(u + x) return y end
local function f3(...) local q = select("#", ...) return q + n((select(1 + u % 2 - u % 1, ...))) end
for i = 1, 60 do
]] .. block(3, 2) .. "\na, b, c, u = n(a), n(b), n(c), n(u) out[#out + 1] = ('%.14g %.14g %.14g %.14g %s'):format(a, b, c, u, s)\nend\nreturn table.concat(out, '\\n')"
	local f = assert(loadstring(src, "=p")) jit.off(f, true) local ok1, r1 = pcall(f)
	f = loadstring(src, "=p") jit.flush() local ok2, r2 = pcall(f)
	if ok1 ~= ok2 or r1 ~= r2 then bad = bad + 1 print("program " .. p .. ": interpreter and compiler differ") if os.getenv("SRC") then print(src) print(r1) print(r2) end end
	if not ok1 then errors = errors + 1 end
	for i = 1, #r1 do h1 = (h1 * 31 + r1:byte(i)) % 1000000007 h2 = (h2 * 131 + r1:byte(i)) % 998244353 end
end
print(("programs %d, stopped by an error %d, differing %d, sum %d %d"):format(programs, errors, bad, h1, h2))
os.exit(bad == 0 and 0 or 1)
