-- before_save of the scripts, called as the engine does, with listeners of save_state that kept an object the game has removed:
-- dead scripts save_listeners.lua <axr_main.script> <alife_storage_manager.script> <folder for saves> [<add-on's gamedata/scripts>]
-- The scripts are the real ones. Only what they need of the game is a stand-in.
local axr, storage, saves, addon = ...
local lines = {}
local function said(what) local n = 0 for _, l in ipairs(lines) do if l:find(what, 1, true) then n = n + 1 end end return n end
function printf(f, ...) lines[#lines + 1] = select("#", ...) > 0 and f:format(...) or f end
printe = printf
function callstack() end
CALLBACKS_PRE, CALLBACKS_NORMAL, CALLBACKS_POST = 1, 2, 3
USE_MARSHAL, GAME_VERSION = true, "test"
function ini_file_ex() return { section_exist = function() return true end } end
function getFS() return { update_path = function() return saves end } end
function is_empty(t) return next(t) == nil end
lfs = { mkdir = function() end }
db = { storage = {} }
marshal = { encode = function(t)
	local names, text = {}, {}
	for k in pairs(t) do names[#names + 1] = k end
	table.sort(names)
	for i, k in ipairs(names) do if type(t[k]) ~= "table" then text[#text + 1] = k .. "=" .. tostring(t[k]) end end
	return table.concat(text, " ")
end }
-- With the engine's header (script_storage.cpp): the add-on knows functions by their byte code, which depends on it
local header = 'local function script_name() return "%s" end local this = {} %s = this setmetatable(this, {__index = _G}) setfenv(1, this) '
local function load_script(name, path)
	local f = assert(io.open(path, "rb"))
	local text = f:read("*a")
	f:close()
	assert(loadstring(header:format(name, name) .. text, "@" .. path))()
	return _G[name]
end
load_script("axr_main", axr)
function SendScriptCallback(name, ...) axr_main.make_callback(name, ...) if axr_main[name] then axr_main[name](...) end end
load_script("alife_storage_manager", storage)
if addon then
	load_script("gamma_perf_known", addon .. "/gamma_perf_known.script")
	local core = load_script("gamma_perf_core", addon .. "/gamma_perf_core.script")
	core.add_slot = function(_, where, name, new) where[name] = new end
	gamma_perf_answers = { shared = {} }
	gamma_perf_filter = { listeners_changed = function() end }
	gamma_perf_known.functions.SendScriptCallback = { [core.fingerprint(SendScriptCallback)] = "test" } -- a stand-in here
	local before = axr_main.make_callback
	assert(load_script("gamma_perf_callbacks", addon .. "/gamma_perf_callbacks.script").install(), table.concat(lines, "\n"))
	assert(axr_main.make_callback ~= before)
end

local function written(name) local f = io.open(saves .. name .. ".scoc", "rb") if not f then return end local s = f:read("*a") f:close() return s end
local n = spawn()
local kept, order, round = object_by_id(n), {}, 0
local function listener(name, uses_it)
	return function(data, more)
		assert(type(data) == "table" and more == nil)
		order[#order + 1] = name
		data[name .. "_a"] = round
		if uses_it then data.id = kept:id() end
		data[name .. "_b"] = round
	end
end
local first, bad, last = listener("first"), listener("bad", true), listener("last")
local object = { save_state = function(self, data) assert(self.me == 7) order[#order + 1] = "object" data.object = round end, me = 7 }
local bad_object = { save_state = function(self, data) order[#order + 1] = "bad_object" data.id2 = kept:id() end }
for _, l in ipairs { first, bad, object, bad_object, last } do axr_main.callback_set("save_state", l) end
local function save(name)
	round, order, lines = round + 1, {}, {}
	return engine_calls("alife_storage_manager", "CALifeStorageManager_before_save", name .. ".scop"), table.concat(order, " ")
end
local all = "first bad object bad_object last"
local failed, who = save("one") -- the object lives
assert(not failed and who == all and #lines == 0 and written("one"):find("bad_b=1", 1, true))
destroy(n)
for _, name in ipairs { "one", "one", "New Name", "player - autosave" } do -- two in a row, a new name, the save of a level change
	failed, who = save(name)
	local text = written(name:lower())
	assert(not failed, "before_save ended at " .. who)
	assert(who == all, who)
	for _, part in ipairs { "first_b", "bad_a", "object", "last_b" } do assert(text:find(part .. "=" .. round, 1, true), part .. ": " .. text) end
	assert(text:find("bad_b=1", 1, true), text) -- what it has not come to is as it was
	assert(said("save_state: the listener") == 2 and said("save_listeners.lua:") == 2, table.concat(lines, "\n"))
end
-- Removed by itself while the callback runs, and another one by it
local once once = function() order[#order + 1] = "once" axr_main.callback_unset("save_state", once) axr_main.callback_unset("save_state", last) kept:id() end
axr_main.callback_unset("save_state", last) axr_main.callback_set("save_state", once) axr_main.callback_set("save_state", last)
failed, who = save("one") assert(not failed and who == "first bad object bad_object once", who)
failed, who = save("one") assert(not failed and who == "first bad object bad_object", who)
-- Every other error ends the callback as before, also behind one of ours
local wrong = function() order[#order + 1] = "wrong" local x = nil + 1 end
axr_main.callback_set("save_state", wrong) axr_main.callback_set("save_state", last)
os.remove(saves .. "one.scoc")
failed, who = save("one") assert(failed and who == "first bad object bad_object wrong" and not written("one"), who)
axr_main.callback_unset("save_state", wrong)
-- Other callbacks are as they were
axr_main.callback_set("load_state", function() order[#order + 1] = "load" kept:id() end)
axr_main.callback_set("load_state", function() order[#order + 1] = "not reached" end)
order = {} assert(not pcall(axr_main.make_callback, "load_state", {}) and #order == 1)
-- An engine without call_apart
local apart = call_apart call_apart = nil
failed, who = save("one") assert(failed and who == "first bad", who)
call_apart = apart
failed, who = save("one") assert(not failed and who == "first bad object bad_object last", who)
