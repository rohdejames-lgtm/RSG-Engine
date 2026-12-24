-- The game's scripts of the glue test: the "original" of glue_visible.lua with its tables, and the part that
-- tells the lanes about them (what zzzzzzzzzzz_gamma_perf_lanes.script is in the game).
seen, marked, actor_marked = {}, {}, 0
local fact, k = {}, 1
local objects = 0
break_sync, break_write = false, false

function setup(count)
	objects = count
	for id = 1, count do fact[id] = (id * 37 % 100) / 3 end
end

function new_frame(frame)
	k = 1 + (frame % 5) / 4
end

-- another script, at any moment of a frame
function mark(id)
	marked[id] = true
end

function forget_seen(id)
	seen[id] = nil
end

function original(o, t, a, b)
	local v = (a * k + fact[o]) / (b + fact[t] + 1) + e_luminocity(t) + e_threshold(o)
	if e_torch(o) then v = v + 10 end
	if not (e_alive(o) and e_alive(t)) then
		return v + actor_marked
	end
	if e_see(o, t) then
		if seen[o] ~= t then seen[o] = t end
	elseif seen[o] == t then
		local age = (e_time() - e_memory_time(o, t)) / 1000 + 1
		v = v + 7.5 / (age * age)
	end
	actor_marked = marked[o] and 50000 or 0
	return v + actor_marked
end

function state()
	local out = {}
	for id = 1, objects do out[#out + 1] = tostring(seen[id]) .. (marked[id] and "m" or "") end
	return table.concat(out, ",") .. " " .. actor_marked
end

local kind
local told_seen, told_mark, told_actor_marked, published = {}, {}, nil, {}
local epoch
lua_lanes.on_sync(function()
	if break_sync then error("sync broke") end
	kind = kind or lua_lanes.kind("visible")
	if kind < 0 then return end
	if epoch ~= lua_lanes.epoch() then
		epoch = lua_lanes.epoch()
		told_seen, told_mark, told_actor_marked, published = {}, {}, nil, {}
	end
	local id = lua_lanes.wanted()
	while id >= 0 do
		lua_lanes.fact(id, 0, fact[id])
		published[id] = true
		told_seen[id], told_mark[id] = nil, nil
		id = lua_lanes.wanted()
	end
	lua_lanes.frame(0, k)
	lua_lanes.begin_sync()
	for id in pairs(published) do
		local now = seen[id] or false
		if now ~= told_seen[id] then
			told_seen[id] = now
			if now then lua_lanes.reg(1, id, now) else lua_lanes.no_reg(1, id) end
		end
		now = marked[id] or false
		if now ~= told_mark[id] then
			told_mark[id] = now
			if now then lua_lanes.reg(2, id, 1) else lua_lanes.no_reg(2, id) end
		end
	end
	if told_actor_marked ~= actor_marked then
		told_actor_marked = actor_marked
		lua_lanes.reg(2, 0, actor_marked)
	end
	lua_lanes.kind_on(kind, true)
end)

lua_lanes.on_write(function(reg, key, has, value, told_only)
	if break_write then error("write broke") end
	if reg == 1 then
		if not told_only then seen[key] = value end
		told_seen[key] = value
	elseif reg == 2 and key == 0 then
		if not told_only then actor_marked = value end
		told_actor_marked = value
	end
end)
