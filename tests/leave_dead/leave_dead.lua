-- The add-on's look at everyone with zones (gamma_perf_enemy.script: zone_frame, watch), cut out of the script by run.sh:
-- the dead are left after at most 16 looks and are not claimed again, the living are looked at every frame and a change is
-- told at once, one that lives again is watched again, and with 0 everyone is looked at as before.
local source = io.open(arg[1]):read("*a")
local f = assert(loadstring([[
local F, zones_on, zone_slots, zone_config, known_enemy_callback = world.F, true, {1, 2}, {}, 1
local core = { is_active = function() return true end }
local xr_combat_ignore = { action_process_enemy = { enemy_callback = 1 }, safe_zone_npcs = {}, fighting_with_actor_npcs = world.fighting }
local gamma_perf_callbacks = { only_replaced = function() return true end }
local db = { storage = world.storage }
local axr_task_manager = { hostages_by_id = {} }
local function surge() return false end
local function new_frame(t) F.t = t end
local function row(o, id) world.rows = world.rows + 1 return { stalker = true, id = id, se = true, group = 7, friend = false, comm = "stalker" } end
local function has_server_object(r) return r.se end
local function is_friend(r) return r.friend end
local function community(r) return r.comm end
local function has_story() return false end
local function not_quiet() end
local function value(v) return v end
local actor_id, call, max = 0, 0, math.max
local zone_time, zone_why = -1
local function enemy_answers_changed() end
local time_global = function() return world.time end
]] .. source .. [[
known_enemy_callback, guard_post, phantom, noted = 1, {}, {}, world.storage
return zone_frame, claim_zones, watched, function() return watched_n, watched_ids end, left
]], "cut"))
local on = true
local world = { F = {}, storage = {}, fighting = {}, rows = 0, time = 0 }
_G.world, _G.enemy_answers_facts = world, function(ids, n, out)
	for i = 1, n do
		assert(ids[i])
		out[i * 5 - 4], out[i * 5 - 3], out[i * 5 - 2], out[i * 5 - 1], out[i * 5] = true, 7, true, false, "stalker"
	end
	return true, on
end
local look, claim, watched, list, left = f()
local function npc(id)
	local o = { live = true, changed = 0, claims = 0 }
	function o:id() return id end
	function o:alive() return self.live end
	function o:enemy_answers_changed() self.changed = self.changed + 1 end
	function o:enemy_answer_holds() self.claims = self.claims + 1 return true end
	world.storage[id] = { object = o }
	return o
end
local function frame() world.time = world.time + 16 look() end
local function check()
	local n, ids = list()
	local seen = {}
	for i = 1, n do assert(ids[i] and watched[ids[i]] and not seen[ids[i]]) seen[ids[i]] = true end
	for id in pairs(watched) do assert(seen[id]) end
	assert(ids[n + 1] == nil)
	return n
end
local c = { memoryDistance = 60, maxElevation = 20 }
debug.setupvalue(claim, (function() for i = 1, 60 do if debug.getupvalue(claim, i) == "zone_config" then return i end end end)(), c)
local all = {}
for id = 1, 450 do all[id] = npc(id) end
frame()
for id = 1, 450 do claim(all[id], all[id % 450 + 1], c, true) end
assert(all[1].claims == 1 and check() == 450)
for id = 156, 450 do all[id].live = false end
world.rows = 0 frame() assert(world.rows >= 400)
for _ = 1, 17 do frame() end
assert(check() == 155) -- the living only
world.rows = 0 frame() assert(world.rows == 155)
for id = 156, 450 do assert(all[id].changed == 1 and left[id]) end
claim(all[1], all[200], c, false) claim(all[200], all[1], c, false)
assert(all[1].claims == 1 and all[200].claims == 1 and check() == 155)
world.fighting[3] = true frame() assert(all[3].changed == 1) frame() assert(all[3].changed == 1)
-- lives again: the first answer watches it again
all[200].live = true claim(all[1], all[200], c, true)
assert(all[1].claims == 2 and check() == 156)
frame() local was = all[200].changed world.fighting[200] = true frame() assert(all[200].changed == was + 1)
-- one goes, the switch goes off, on and off
world.storage[300], world.storage[2] = nil, nil
on = false frame() assert(check() == 448 and next(left) == nil)
world.rows = 0 for _ = 1, 17 do frame() end assert(world.rows == 448 * 17 and check() == 448)
claim(all[1], all[201], c, false) assert(check() == 448)
on = true for _ = 1, 17 do frame() end assert(check() == 155)
print("leave_dead: ok")
