-- See addon.cpp. The random world is the add-on's own (tests/equality/world.lua); its records get engine objects here
local folder = arg[0] .. "/"
package.path = folder .. "?.lua;" .. folder .. "../../tools/?.lua;" .. package.path
-- Listeners of one event are kept by function, so they run in the order of their addresses, another one in every run. Here:
-- in the order of their places in the scripts
do
	local pairs, next, getinfo = pairs, next, debug.getinfo
	local function place(f) local i = getinfo(f, "S") return i.source .. string.format("%06d", i.linedefined) end
	_G.pairs = function(t)
		if type(t) ~= "table" or type((next(t))) ~= "function" then return pairs(t) end
		local keys, places = {}, {}
		for k in pairs(t) do
			keys[#keys + 1] = k
			places[k] = type(k) == "function" and place(k) or tostring(k)
		end
		table.sort(keys, function(x, y) return places[x] < places[y] end)
		local i = 0
		return function() i = i + 1 return keys[i], t[keys[i]] end
	end
end
-- Scripts draw random limits while they load, with the clock as the seed
os.time, os.clock = function() return 1700000000 end, function() return 1 end
math.randomseed(1)
local W = require("world")
local M, chance, pick = W.M, W.chance, W.pick
local rnd = math.random
local paths = {}
for line in io.lines(arg[1]) do
	local name, path = line:match("^(.-)\t(.*)$")
	paths[name] = path
end
local seed, frames = tonumber(arg[2]), tonumber(arg[3])

local G = W.new(paths)
W.patch(paths)
G.time_global = engine_time_global
G.level.get_time_hours, G.level.get_time_minutes = engine_level.get_time_hours, engine_level.get_time_minutes
local function load_addon(...)
	for _, name in ipairs({ ... }) do
		local _, ok, err = M.load(folder .. "../../gamedata/scripts/" .. name .. ".script", name)
		assert(ok, err)
	end
end
load_addon("gamma_perf_config", "gamma_perf_known", "gamma_perf_core", "gamma_perf_callbacks", "gamma_perf_object", "gamma_perf_answers", "gamma_perf_enemy",
	"gamma_perf_vision", "gamma_perf_friend", "gamma_perf_misc", "gamma_perf_measure", "zzzzzzzzzz_gamma_perf")
for _, name in ipairs({ "gamma_perf_state", "gamma_perf_evaluators", "gamma_perf_hear", "gamma_perf_filter" }) do
	G[name] = { install = function() end, listeners_changed = function() end }
end
G.printf, G.callstack = function() end, function() end
math.randomseed(seed)
W.populate(40, 9)
for _, name in ipairs({ "on_enemy_eval", "npc_on_update", "bullet_on_impact", "npc_on_net_destroy", "monster_on_net_destroy",
	"game_object_on_net_destroy", "on_option_change", "actor_on_first_update", "test_event" }) do
	pcall(G.axr_main.callback_add, name)
end
local wanted = { on_enemy_eval = true, npc_on_update = true, bullet_on_impact = true }
local register, unregister = G.RegisterScriptCallback, G.UnregisterScriptCallback
G.RegisterScriptCallback = function(name, f, ...) if wanted[name] then register(name, f, ...) end end
G.UnregisterScriptCallback = function() end
for _, name in ipairs({ "arszi_psy", "gameplay_disguise", "gameplay_peace_zone", "gameplay_silent_kills", "gameplay_silent_kills_option_cache",
	"grok_sin_allied_to_mutants", "guards_spawner", "he_is_with_me", "momo_multihit_fix", "xcv_phantoms", "z_idiots_patches" }) do
	if paths[name] then G[name].on_game_start() end
end
G.RegisterScriptCallback, G.UnregisterScriptCallback = register, unregister
W.options = {}
G.axr_main.config = setmetatable({ save = function() end,
	line_exist = M.engine(function(_, _, k) return W.options[k] ~= nil end), section_exist = M.engine(function() return true end),
	r_string = M.engine(function(_, _, k) return W.options[k] end), w_string = M.engine(function(_, _, k, v) W.options[k] = v end) },
	{ __index = function(_, k) return G.ini_file_ex[k] end })
kept_mcm_get = paths.ui_mcm and G.ui_mcm.get
G.zzzzzzzzzz_gamma_perf.on_game_start()
local core = G.gamma_perf_core

-- Engine objects for the records. What the engine of this test does not have asks the record
local engine_of, record_of, item_of = {}, {}, {}
local function to_engine(v) return type(v) == "table" and engine_of[v] or v end
local function to_record(v) return type(v) == "userdata" and record_of[v:id()] or v end
local function item(record, name)
	local key = record._id .. name
	if not item_of[key] then
		item_of[key] = new_engine_object()
		item_of[key].set_id = 5000 + record._id
	end
	return item_of[key]
end
for name, f in pairs(W.Object) do
	if type(f) == "function" and not engine_object[name] then
		engine_object[name] = function(self, a, b) return to_engine((f(to_record(self), to_record(a), b))) end
	end
end
engine_object.object = function(self, name)
	local r = to_record(self)
	local v = r._items and r._items[name]
	if not v then return end
	local o = item(r, name)
	o.set_on = v.attachable_item_enabled() or false
	return o
end
engine_object.item_in_slot = function(self, n)
	local r = to_record(self)
	local v = r._slots[n]
	if not v then return end
	local o = item(r, "slot" .. n)
	if v.torch_enabled then o.set_on = v.torch_enabled() or false end
	if v.section then o:set_text(v.section(), "") end
	return o
end
engine_object.give_info_portion = function() end
for _, r in ipairs(W.all) do
	local o = new_engine_object()
	engine_of[r], record_of[r._id] = o, r
	o.set_id, o.set_clsid = r._id, r._clsid
	G.db.storage[r._id].object = o
end
local by_id = {}
for id, r in pairs(record_of) do by_id[id] = engine_of[r] end
G.level.object_by_id = function(id) return by_id[id] end
local actor_record = W.all[1]
local function shuffle(spread)
	G.db.actor = actor_record
	W.shuffle(spread)
	G.db.actor = engine_of[actor_record]
	set_engine_time(W.time, W.hours, W.minutes)
	for _, r in ipairs(W.all) do
		local o = engine_of[r]
		o.set_alive, o.set_wounded, o.set_cover = r._alive, r._critically_wounded, r._in_smart_cover
		o.set_light, o.set_threshold, o.set_weight = r._get_luminocity, r._visibility_threshold, r._get_total_weight or 0
		o:set_text(r._section, r._comm)
		for _, e in ipairs(W.all) do
			o:set_see(e._id, r._sees[e._id] or false)
			o:set_memory(e._id, r._memory[e._id] or 0)
		end
	end
end
M.strict = true

local out = {}
local function show(v) return type(v) == "number" and string.format("%.17g", v) or tostring(v) end
local vmm, combat, ff = G.visual_memory_manager, G.xr_combat_ignore, G.rx_ff.evaluator_dont_shoot
local kept = {}
core.enable("visibility", false)
local original = vmm.get_visible_value
core.enable("visibility", true)
local function set_up(name, v)
	kept[#kept + 1] = v or false
	local i = core.upvalue_index(original, name)
	if i then debug.setupvalue(original, i, v) else getfenv(original)[name] = v end
end
local parts = { "callback_lists", "object_class", "enemy_check", "enemy_listeners", "visibility", "friendly_fire" }
local errors, failed = 0, {}
local function ask(name, f, ...)
	local ok, a = pcall(f, ...)
	if not ok then errors = errors + 1 failed[name .. ": " .. tostring(a)] = true end
	out[#out + 1] = name .. " " .. show(a)
end
for f = 1, frames do
	shuffle(pick({ 30, 120, 300 }))
	if f % 10 == 1 then
		local on = f % 20 == 1 -- the add-on's functions, or the ones GAMMA brings
		for _, p in ipairs(parts) do if core.installed[p] then core.enable(p, on) end end
	end
	W.mcm = { michiko_patch = chance(0.5), memory = rnd() * 3, distance = rnd() * 3, velocity = rnd() * 3, weight = rnd() * 3, luminocity = rnd() * 3,
		crouch = rnd(), low_crouch = rnd(), debugx = false }
	set_up("pewpewmult", pick({ 0, 7 }))
	set_up("get_camo_k", pick({ 0, 5, 30 }))
	set_up("jacketmult", pick({ 1, 1.35, 4.5 }))
	set_up("is_r1", chance(0.1))
	for _ = 1, 60 do
		local a, b = engine_of[pick(W.npcs)], engine_of[pick(W.all)]
		ask("visible", vmm.get_visible_value, a, b, 30, 0.01 + rnd() * 0.2, pick({ 0, rnd() }), 0.5, pick({ 0, rnd() * 5 }),
			chance(0.05) and 0 or rnd() * 200, pick({ rnd() * 25, rnd() * 100, 30 }), 1)
	end
	for _ = 1, 40 do ask("enemy", combat.is_enemy, engine_of[pick(W.npcs)], engine_of[pick(W.all)], chance(0.2) or nil) end
	for _ = 1, 20 do
		local flags = { override = false, result = false }
		ask("event", G.SendScriptCallback, "on_enemy_eval", engine_of[pick(W.npcs)], engine_of[pick(W.all)], flags)
		out[#out + 1] = tostring(flags.override) .. tostring(flags.result)
	end
	for _ = 1, 4 do
		local r = W.objects[rnd(1, 40)]
		if r._best_enemy then
			local s = { object = engine_of[r], st = {}, check_in_los = ff.check_in_los }
			ask("in line", ff.check_all_in_los, s)
			out[#out + 1] = tostring(s.st.friend_id)
		end
	end
	if f % 50 == 0 then collectgarbage() end
end
if errors > 0 then
	local t = {}
	for k in pairs(failed) do t[#t + 1] = k end
	error(errors .. " questions failed:\n" .. table.concat(t, "\n", 1, math.min(#t, 8)), 0)
end
return out
