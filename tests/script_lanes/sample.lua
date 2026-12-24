-- A lane function shaped like the visibility script: facts of both objects, a table keyed by the
-- observer that it reads and replaces ("whom did I see last"), one that others write ("marked"),
-- and a variable most calls overwrite and the others read.
local L = ...
local sqrt = math.sqrt

return {
	kind = "sample",
	version = 1,
	miss_regs = { 1 },
	miss_keys = { 2, 0 },
	judge = function(o, t, a, b)
		local k = L.frame(0)
		if not k then return nil end
		local fo, ft = L.fact(o, 0), L.fact(t, 0)
		if not fo or not ft then return nil end
		local seen = L.reg(1, o)
		if seen == nil then return nil end
		local v = (a * k + fo) / (b + ft + 1)
		if t % 5 == 0 then
			-- "not a living thing": nothing remembered, and the variable is read as the call before left it
			L.add_reg(2, 0)
			return v
		end
		if L.see() then
			if seen ~= t then
				if not L.write(1, o, t) then return nil end
			end
		elseif seen == t then
			local age = L.time() - L.memory_time() + 1
			v = v + 7.5 / (age * age)
		end
		local marked = L.reg(2, o)
		if marked == nil then return nil end
		L.write(2, 0, marked and 50000 or 0)
		return v + sqrt(a)
	end,
}
