-- A lane file for the engine's "visible" route with rules of its own (not the game's): every accessor of
-- script_workers_lanes.cpp, a table per observer, a variable every living pair overwrites.
local L = ...
return {
	kind = "visible",
	version = 1,
	miss_regs = { 1 },
	miss_keys = { 2, 0 },
	judge = function(o, t, a, b)
		local k = L.frame(0)
		if not k then return nil end
		-- a case the lane leaves to the original, all through the game
		if a > 135 then return nil end
		local fo, ft = L.fact(o, 0), L.fact(t, 0)
		if not fo or not ft then return nil end
		local v = (a * k + fo) / (b + ft + 1) + L.luminocity() + L.threshold()
		if L.torch() then v = v + 10 end
		if not (L.alive(0) and L.alive(1)) then
			L.add_reg(2, 0)
			return v
		end
		local seen = L.reg(1, o)
		if seen == nil then return nil end
		if L.see() then
			if seen ~= t then
				if not L.write(1, o, t) then return nil end
			end
		elseif seen == t then
			local age = (L.time() - L.memory_time()) / 1000 + 1
			v = v + 7.5 / (age * age)
		end
		local marked = L.reg(2, o)
		if marked == nil then return nil end
		local actor_marked = marked and 50000 or 0
		L.write(2, 0, actor_marked)
		return v + actor_marked
	end,
}
