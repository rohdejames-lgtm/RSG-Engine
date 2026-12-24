-- Two functions share a variable. The collector has passed one of them (and the variable), not yet the other,
-- when debug.setupvalue stores a new value through the other.
jit.off()
local a, b = {}, {}
for i = 1, 3000 do local v = {0}; a[i] = {function() return v end}; b[i] = {function() v = v; return v end} end
collectgarbage("collect"); collectgarbage("stop")
for round = 1, 40 do
	for i = 1, #a do
		local set = (round % 2 == 0) and a or b
		debug.setupvalue(set[i][1], 1, {round * i})
		if i % 5 == 0 then collectgarbage("step", 0) end
	end
	collectgarbage("stop")
	local junk = {} for i = 1, 6000 do junk[i] = {-1} end
	for i = 1, #a do local t = a[i][1](); assert(type(t) == "table" and t[1] == round * i, "lost value") end
end
print("ok")
