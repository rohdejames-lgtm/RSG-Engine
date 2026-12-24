-- Runs the example scripts beside the files they are copies of, with made-up game objects, and
-- compares results and side effects. The originals are not part of this repository.
-- luajit examples_test.lua <repository> <GAMMA modpack_addons> <unpacked Anomaly scripts>
local root, gamma, anomaly = arg[1], arg[2], arg[3]
local examples = root .. "/examples/lua_workers/"

local function read(path)
	local file = assert(io.open(path, "rb"))
	local text = file:read("*a")
	file:close()
	return text
end

-- As the game does it: every script has a table of its own with the globals behind it
local function script(text, name, world)
	local env = setmetatable({}, {__index = function(_, key)
		local value = world[key]
		if value == nil then value = _G[key] end
		return value
	end})
	setfenv(assert(loadstring(text, "@" .. name)), env)()
	return env
end

local rnd = math.random
local function chance(n) return rnd(n) == 1 end

local function vector(x, y, z)
	return {x = x, y = y, z = z, distance_to_sqr = function(a, b)
		return (a.x - b.x) ^ 2 + (a.y - b.y) ^ 2 + (a.z - b.z) ^ 2
	end}
end

-- ---- visual_memory_manager ----

local function vision_world()
	local w = {time = 0, objects = {}, cfg = {}, callbacks = {}, state = {}}
	local function object(id, kind)
		local o = {n = id, kind = kind, living = true, sees = {}, lum = 0.5, memory = 0, torch_on = false, scheme = nil}
		o.id = function() return id end
		o.alive = function() return o.living end
		o.see = function(_, other) return o.sees[other.n] or false end
		o.get_luminocity = function() return o.lum end
		o.memory_time = function() return o.memory end
		o.visibility_threshold = function() return 35 end
		o.object = function() return {attachable_item_enabled = function() return o.torch_on end} end
		return o
	end
	local actor = object(0, "actor")
	actor.weight, actor.slots = 40, {}
	actor.item_in_slot = function(_, slot) return actor.slots[slot] end
	actor.active_detector = function() return w.detector end
	actor.get_total_weight = function() return actor.weight end
	w.objects[0] = actor
	for i = 1, 12 do w.objects[i] = object(i, i % 3 == 0 and "monster" or "stalker") end
	w.db = {actor = actor, storage = {}}
	w.IsStalker = function(o) return o.kind ~= "monster" end
	w.IsMonster = function(o) return o.kind == "monster" end
	w.IsMoveState = function(name) return w.state[name] end
	w.IsOutfit = function(o) return o ~= nil and o.outfit end
	w.get_console_cmd = function() return w.renderer end
	w.clamp = function(v, a, b) return v < a and a or (v > b and b or v) end
	w.stealth_mcm = {get_config = function(key) return w.cfg[key] end}
	w.level = {
		get_time_hours = function() return w.hour end, get_time_minutes = function() return w.minute end,
		object_by_id = function(id) return w.objects[id] end
	}
	w.level_weathers = {}
	w.camp_lum = {luminocity_inc = 0}
	w.weather = {get_value_vector = function(name) return w[name] end}
	w.time_global = function() return w.time end
	w.ini_sys = {r_string_ex = function(_, s) return s end, line_exist = function() return true end, r_float = function() return w.camo end}
	w.get_object_squad = function(o)
		if o.n > 6 then return nil end
		return {commander_id = 1, squad_members = function()
			local i = 0
			return function() i = i + 1 return i <= 3 and {id = i} or nil end
		end}
	end
	w.RegisterScriptCallback = function(name, f) w.callbacks[name] = f end
	return w
end

local function next_frame(w)
	w.time = w.time + rnd(10, 60)
	w.hour, w.minute = rnd(0, 23), rnd(0, 59)
	w.sun_color = vector(rnd(), rnd(), rnd())
	w.hemisphere_color = vector(rnd(), rnd(), rnd())
	w.camp_lum.luminocity_inc = rnd() * 0.3
	w.level_weathers.bLevelUnderground = chance(5)
	w.detector = chance(2)
	w.state.mcCrouch, w.state.mcAccel = chance(2), chance(2)
	for _, key in ipairs({"memory", "luminocity", "distance", "velocity", "weight", "crouch", "low_crouch"}) do
		w.cfg[key] = rnd() * 2 + 0.1
	end
	w.cfg.michiko_patch = chance(2)
	w.camo = rnd() * 3
	local a = w.db.actor
	a.weight = rnd(5, 90)
	local torch = chance(2)
	a.slots[10] = chance(3) and {torch_enabled = function() return torch end} or nil
	a.slots[9] = chance(2) and {section = function() return "device_flashlight" end} or nil
	a.slots[7] = {outfit = true, section = function() return "o_heavy" end}
	for i = 0, 12 do
		local o = w.objects[i]
		o.living, o.lum, o.memory, o.torch_on = not chance(6), rnd(), w.time - rnd(1, 60000), chance(2)
		for k = 0, 12 do o.sees[k] = chance(3) end
		if chance(4) then w.db.storage[i] = nil else w.db.storage[i] = {active_scheme = chance(3) and "guard" or "walker"} end
	end
end

local function same_vision(folder, variant)
	math.randomseed(7)
	local text = read(examples .. "gamma_stealth/gamedata/scripts/visual_memory_manager.script")
	local count
	text, count = text:gsub('local VARIANT = "atmospherics"', 'local VARIANT = "' .. variant .. '"')
	assert(count == 1)
	local marks, calls = 0, 0
	for _, renderer in ipairs({"renderer_r1", "renderer_r4"}) do
		local w = vision_world()
		w.renderer = renderer
		next_frame(w)
		local old = script(read(gamma .. "/" .. folder .. "/gamedata/scripts/visual_memory_manager.script"), folder, w)
		old.on_game_start()
		local old_callbacks = w.callbacks
		w.callbacks = {}
		local new = script(text, "example", w)
		new.on_game_start()
		for name in pairs(old_callbacks) do assert(w.callbacks[name], name) end
		for name in pairs(w.callbacks) do assert(old_callbacks[name], name) end
		for _ = 1, 3000 do
			next_frame(w)
			if chance(20) then
				local item = w.db.actor.slots[7]
				old_callbacks.actor_item_to_slot(item)
				w.callbacks.actor_item_to_slot(item)
			end
			if chance(300) then
				local victim, hit = w.objects[rnd(1, 12)], {draftsman = w.objects[chance(4) and 1 or 0]}
				old_callbacks.npc_on_before_hit(victim, hit)
				w.callbacks.npc_on_before_hit(victim, hit)
			end
			for _ = 1, 10 do
				local n = rnd(1, 12)
				local t = (n + rnd(1, 12)) % 13
				local d = rnd() * 150
				local args = {w.objects[n], w.objects[t], rnd() * 0.1, 0.02, rnd() - 0.1, 0.5, chance(2) and 0 or rnd() * 5,
				              chance(20) and 0 or 60 + rnd() * 100, d, 1}
				local a, b = old.get_visible_value(unpack(args)), new.get_visible_value(unpack(args))
				if a ~= b then error(string.format("%s: %s in the original, %s in the example", folder, a, b)) end
				marks, calls = marks + (a > 40000 and 1 or 0), calls + 1
			end
		end
	end
	assert(marks > 100 and marks < calls)
	return calls
end

-- ---- is_enemy ----

local function combat_world()
	local w = {time = 200000, objects = {}, log = {}, callbacks = {}, vars = {}, story = {}, printf = function() end}
	w.AC_ID = 0
	w.clsid = {crow = 1}
	w.game_object = {enemy = 2}
	w.db = {storage = {}}
	w.device = function() return {precache_frame = w.precache} end
	w.time_global = function() return w.time end
	w.level = {get_time_hours = function() return w.hour end, rain_factor = function() return w.rain end, name = function() return w.map end}
	w.xr_conditions = {surge_started = function() return w.surge end}
	w.character_community = function(o) return o.comm end
	w.IsStalker = function(o) return o.kind ~= "monster" end
	w.IsMonster = function(o) return o.kind == "monster" end
	w.get_object_story_id = function(id) return w.story[id] end
	w.get_object_squad = function(o) return o.squad and {id = o.squad} or nil end
	w.load_var = function(o, name, default) local v = w.vars[o.n] if v == nil then return default end return v end
	w.SendScriptCallback = function(name, a, b, flags)
		w.log[#w.log + 1] = name .. a.n .. "," .. b.n
		flags.override, flags.result = w.override, w.override_result
	end
	w.xr_bribe = {at_peace = function() return w.peace end}
	w.xr_gulag = {get_npc_smart = function(o) return o.smart end}
	w.axr_task_manager = {hostages_by_id = {}}
	w.alife = function() return {object = function(_, id) return w.objects[id].server end} end
	w.xr_logic = {pick_section_from_condlist = function(_, _, list) return list end}
	w.ini_sys = {}
	w.class = function(name) w[name] = {} return function() end end -- luabind; the classes are not used here
	w.property_evaluator, w.action_base = {}, {}
	w.RegisterScriptCallback = function(name, f) w.callbacks[name] = f end
	w.lua_workers = {
		loaded = function() return true end, comparing = function() return w.comparing end, compare = function() end,
		answer = function() return false, 0, 0 end, publish = function() end, publish_frame = function() end
	}
	return w
end

local function shuffle_combat(w)
	w.time = w.time + 100
	w.precache = chance(50) and 5 or 0
	w.hour, w.rain, w.surge = rnd(0, 23), chance(2) and 0 or rnd(), chance(4)
	w.map = chance(2) and "l01_escape" or "l02_garbage"
	w.override, w.override_result = chance(20), chance(2)
	w.peace, w.comparing = chance(10), chance(2)
	w.objects, w.db.storage, w.vars, w.story, w.axr_task_manager.hostages_by_id = {}, {}, {}, {}, {}
	for i = 0, 5 do
		local o = {n = i, kind = i == 0 and "actor" or (chance(4) and "monster" or "stalker")}
		o.comm = ({"army", "stalker", "zombied", "bandit"})[rnd(4)]
		o.squad = chance(2) and 100 + i or nil
		o.server = not chance(10) and {group_id = o.squad or 65535} or nil
		local at = vector(rnd(0, 130), chance(4) and rnd(0, 50) or 0, 0)
		local info = {npcx_is_companion = chance(8), npcx_beh_substate_stealth = chance(2)}
		local memory, sees, relation, wounded, living = w.time - rnd(-500000, 500000), chance(2), rnd(0, 2), chance(20), not chance(20)
		if chance(2) then memory = w.time - rnd(0, 1000) end
		local class = chance(50) and 1 or 2
		o.id = function() return i end
		o.clsid = function() return class end
		o.alive = function() return living end
		o.critically_wounded = function() return wounded end
		o.position = function() return at end
		o.memory_time = function() return memory end
		o.see = function() return sees end
		o.has_info = function(_, name) return info[name] end
		o.relation = function() return relation end
		o.section = function() return "x" end
		if chance(4) then
			local task = vector(rnd(0, 130), 0, 0)
			o.smart = {npc_info = {[i] = {job = {job_type_id = rnd(1, 2), alife_task = {position = function() return task end}}}}}
		end
		w.objects[i] = o
		w.db.storage[i] = {heli_enemy_flag = true, overrides = chance(3) and {combat_ignore = chance(2) and {condlist = chance(2) and "true" or "nil"} or nil} or nil}
		if chance(8) then w.vars[i] = false end
		if chance(8) then w.story[i] = "s" end
		if chance(8) then w.story[100 + i] = "s" end
		if chance(8) then w.axr_task_manager.hostages_by_id[i] = true end
	end
end

local function same_enemies(original, example, name)
	math.randomseed(11)
	local w = combat_world()
	local function put(module, zones, fighting)
		for k in pairs(module.safe_zone_npcs) do module.safe_zone_npcs[k] = nil end
		for k, v in pairs(zones) do module.safe_zone_npcs[k] = v end
		for k in pairs(module.fighting_with_actor_npcs) do module.fighting_with_actor_npcs[k] = nil end
		for k in pairs(fighting) do module.fighting_with_actor_npcs[k] = true end
	end
	-- The numbers drawn at load are the same for both files here
	w.math = setmetatable({random = function(a, b) return math.floor((a + b) / 2) end, randomseed = function() end}, {__index = math})
	local module = script(read(original), name, w)
	w.xr_combat_ignore = module
	local old = module.is_enemy
	script(read(examples .. example), example, w).on_game_start()
	local new = module.is_enemy
	assert(old ~= new, name .. ": the add-on did not put its function in")
	local yes, calls = 0, 0
	for _ = 1, 40000 do
		shuffle_combat(w)
		local zones, fighting = {}, {}
		for i = 1, 5 do
			if chance(10) then zones[i] = w.time - rnd(0, 16000) end
			if chance(10) then zones[100 + i] = w.time - rnd(0, 16000) end
			if chance(3) then fighting[i] = true end
		end
		local n = rnd(1, 5)
		local t = (n + rnd(1, 5)) % 6
		local no_memory = chance(3) and true or nil
		local function run(f)
			put(module, zones, fighting)
			w.log = {}
			for i = 0, 5 do w.db.storage[i].enemy_id, w.db.storage[i].heli_enemy_flag = nil, true end
			local result = f(w.objects[n], w.objects[t], no_memory)
			local after = {tostring(result), table.concat(w.log, ";"), tostring(w.db.storage[n].enemy_id), tostring(w.db.storage[n].heli_enemy_flag)}
			for i = 1, 105 do after[#after + 1] = tostring(module.safe_zone_npcs[i]) end
			return table.concat(after, "|"), result
		end
		local a, result = run(old)
		local b = run(new)
		if a ~= b then error(name .. ": differs\n" .. a .. "\n" .. b) end
		yes, calls = yes + (result and 1 or 0), calls + 1
	end
	assert(yes > calls / 20 and yes < calls * 0.95)
	return calls
end

local function exists(path)
	local file = io.open(path, "rb")
	if file then file:close() end
	return file ~= nil
end

local stealth = gamma .. "/45- Stealth Overhaul - xcvb/gamedata/scripts/xr_combat_ignore.script"
if exists(stealth) then
	for folder, variant in pairs({
		["290- Atmospherics Shaders Weathers and Reshade Latest - Hippobot"] = "atmospherics",
		["G.A.M.M.A. Stealth Crash Fix"] = "crash_fix",
		["45- Stealth Overhaul - xcvb"] = "stealth_overhaul"
	}) do
		print(string.format("visual_memory_manager, %s = %s: %d calls, no difference", variant, folder, same_vision(folder, variant)))
	end
	print(string.format("is_enemy, gamma_stealth = 45- Stealth Overhaul: %d calls, no difference",
		same_enemies(stealth, "gamma_stealth/gamedata/scripts/lw_gamma_enemy_range.script", "stealth_overhaul")))
else
	print("SKIPPED: no G.A.M.M.A. add-ons at " .. gamma)
end
if exists(anomaly .. "/xr_combat_ignore.script") then
	print(string.format("is_enemy, anomaly_enemy_range = Anomaly: %d calls, no difference",
		same_enemies(anomaly .. "/xr_combat_ignore.script", "anomaly_enemy_range/gamedata/scripts/lw_enemy_range.script", "anomaly")))
else
	print("SKIPPED: no unpacked Anomaly scripts at " .. anomaly)
end
