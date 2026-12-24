-- Kinds that go wrong, each in its own way
local L = ...
local kind = L.frame(63) -- the test says which one this load shall be
if kind == 1 then
	return { kind = "raises", judge = function(o, t) if t == 7 then error("seven") end return o + t end }
elseif kind == 2 then
	return { kind = "endless", judge = function(o, t) local n = 0 while t == 7 do n = n + 1 end return n end }
elseif kind == 3 then
	-- Makes garbage: the keeper has to collect it
	return { kind = "garbage", judge = function(o, t)
		local list = {}
		for i = 1, 200 do list[i] = { o, t, i, tostring(i) } end
		return #list
	end }
elseif kind == 4 then
	return { kind = "greedy", judge = function(o, t)
		for i = 1, 5 do if not L.write(3, i, i) then return nil end end
		return 1
	end }
elseif kind == 5 then
	local text, version = L.blob(2)
	return { kind = "blob", judge = function(o, t)
		local now, v = L.blob(2)
		if v ~= version then text, version = now, v end
		return loadstring("return " .. text)()[t]
	end }
end
return "not a table"
