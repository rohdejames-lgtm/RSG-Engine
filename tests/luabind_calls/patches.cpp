// Loads the real scripts of the game and of all mods the way the engine does (namespaces, auto_load) with stand-ins for
// the engine's classes, so all their classes, derivations and patches of classes, methods, _G and metatables run. Then
// prints, for every script class, which function each member is, read through the class and through an object, patches every
// member once more, and calls everything. patches.sh compares the output of two source trees.
// patches <first|last> <folder>...: which of several files with the same name counts
#include "game.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

typedef const char* LPCSTR;
static lua_State* state;
static std::map<std::string, std::string> files;
static std::string lower(std::string s) { for (char& c : s) c = char(tolower((unsigned char)c)); return s; }
static int loaded, broken;

struct CScriptEngine
{
	std::set<std::string> no_files;
	lua_State* lua() { return state; }
	bool no_file_exists(LPCSTR name) { return no_files.count(name) != 0; }
	void process_file_if_exists(LPCSTR name, bool)
	{
		if (no_files.count(name) || !*name)
			return;
		lua_getglobal(state, "_G");
		lua_pushstring(state, name);
		lua_rawget(state, -2);
		const bool known = !lua_isnil(state, -1);
		lua_pop(state, 2);
		if (known)
			return;
		const auto file = files.find(lower(name));
		if (file == files.end())
		{
			no_files.insert(name);
			return;
		}
		load(name, file->second);
	}
	void load(const std::string& name, const std::string& path)
	{
		std::ifstream in(path, std::ios::binary);
		const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		const std::string header = name == "_G" ? "local this = _G " :
			"local function script_name() return \"" + name + "\" end local this = {} rawset(_G, \"" + name + "\", this) setmetatable(this, {__index = _G}) setfenv(1, this) ";
		const std::string all = header + text;
		if (luaL_loadbuffer(state, all.data(), all.size(), ("@" + lower(name)).c_str()) || lua_pcall(state, 0, 0, 0))
		{
			++broken;
			const char* e = lua_tostring(state, -1);
			printf("load %s: %s\n", name.c_str(), e ? e : "?");
			lua_pop(state, 1);
		}
		else
			++loaded;
	}
	void setup_auto_load();
};
struct space { CScriptEngine engine; CScriptEngine& script_engine() { return engine; } };
static space& ai() { static space s; return s; }
#include "auto_load.inl"

static int load_all(lua_State*)
{
	for (auto& f : files)
		if (f.first != "_g")
			ai().engine.process_file_if_exists(f.first.c_str(), false);
	return 0;
}

// The engine's classes from which scripts derive
template<int N> struct stub
{
	int id = N, object = 7;
	virtual ~stub() {}
	virtual void Update() {}
	virtual bool evaluate() { return N & 1; }
	virtual void execute() {}
	virtual int Close() { return N; }
	virtual void net_destroy() {}
	virtual int Reset() { return N; }
	int Show(bool b) { return b ? N : 0; }
	int GetWidth() const { return N; }
	int section_name() const { return N; }
};
template<int N> struct stub_wrapper : stub<N>, luabind::wrap_base
{
	void Update() override { luabind::call_member<void>(this, "Update"); }
	static void Update_static(stub<N>* s) { s->stub<N>::Update(); }
	bool evaluate() override { return luabind::call_member<bool>(this, "evaluate"); }
	static bool evaluate_static(stub<N>* s) { return s->stub<N>::evaluate(); }
	void execute() override { luabind::call_member<void>(this, "execute"); }
	static void execute_static(stub<N>* s) { s->stub<N>::execute(); }
	int Close() override { return luabind::call_member<int>(this, "Close"); }
	static int Close_static(stub<N>* s) { return s->stub<N>::Close(); }
	void net_destroy() override { luabind::call_member<void>(this, "net_destroy"); }
	static void net_destroy_static(stub<N>* s) { s->stub<N>::net_destroy(); }
};

static const char* const names[] = {"CUIScriptWnd", "property_evaluator_", "action_base", "object_binder", "CUIListBoxItem", "CUIWindow",
	"cse_alife_online_offline_group", "cse_alife_smart_zone", "sound_object", "effector", "cse_zone_visual", "cse_torrid_zone",
	"cse_anomalous_zone", "cse_alife_trader", "cse_alife_stmgun", "cse_alife_space_restrictor", "cse_alife_object_projector",
	"cse_alife_object_physic", "cse_alife_object_hanging_lamp", "cse_alife_mounted_weapon", "cse_alife_monster_base",
	"cse_alife_level_changer", "cse_alife_item_weapon_shotgun", "cse_alife_item_weapon_magazined_w_gl", "cse_alife_item_weapon_magazined",
	"cse_alife_item_weapon_auto_shotgun", "cse_alife_item_weapon", "cse_alife_item_torch", "cse_alife_item_pda", "cse_alife_item_helmet",
	"cse_alife_item_grenade", "cse_alife_item_explosive", "cse_alife_item_detector", "cse_alife_item_custom_outfit", "cse_alife_item_ammo",
	"cse_alife_item", "cse_alife_inventory_box", "cse_alife_helicopter", "cse_alife_car", "cse_alife_human_stalker", "CUIListItemEx",
	"CUIActorMenu", "CUIMainIngameWnd", "ini_file", "cse_smart_cover", "cse_alife_item_artefact", "cse_alife_creature_actor",
	"cse_alife_monster_zombie", "cse_custom_zone"};
constexpr int name_count = sizeof(names) / sizeof(names[0]);

template<int N> void export_stub(lua_State* L)
{
	using namespace luabind;
	typedef stub<N> s;
	typedef stub_wrapper<N> w;
	module(L)[class_<s, w>(names[N]).def(constructor<>())
		.def_readwrite("id", &s::id).def_readonly("object", &s::object)
		.def("Update", &s::Update, &w::Update_static).def("evaluate", &s::evaluate, &w::evaluate_static)
		.def("execute", &s::execute, &w::execute_static).def("Close", &s::Close, &w::Close_static)
		.def("net_destroy", &s::net_destroy, &w::net_destroy_static)
		.def("Reset", &s::Reset).def("Show", &s::Show).def("GetWidth", &s::GetWidth).def("section_name", &s::section_name)
		.enum_("kinds")[value("first", N), value("second", N + 1)]];
	if constexpr (N + 1 < name_count)
		export_stub<N + 1>(L);
}

static const char before[] = R"lua(
-- Anything else of the engine: every use gives the same thing again
local mt = {}
magic = setmetatable({}, mt)
mt.__index = function() return magic end
mt.__call = function() return magic end
mt.__newindex = function() end
for _, op in ipairs{"__add", "__sub", "__mul", "__div", "__mod", "__unm", "__pow"} do mt[op] = function() return 1 end end
mt.__concat = function() return "magic" end
mt.__lt = function() return false end
mt.__le = mt.__lt
mt.__tostring = function() return "magic" end
local time = CTime
for name in ([[level alife relation_registry actor_stats weather main_menu get_console time_global device getFS
	user_name clsid key_bindings ui_events stalker_ids callback MonsterSpace task snd_type move look anim object hit bit_and bit_or
	particles_object patrol cond Frect Fvector2 vector2 CScriptXmlInit DIK_keys GetARGB game_graph GetFontMedium GetFontSmall
	GetFontLetterica16Russian GetFontLetterica18Russian GetFontGraffiti19Russian GetFontDI cast_planner world_property world_state
	script_server_object_version command_line valid_saved_game IsDynamicMusic render_get_dx_level error_log log1 editor
	CGameTask SGameTaskObjective get_hud CUIGameCustom IsStalker_ squad_ sound_params entity_action duality flush verify_if_thread_running
	profile_timer jit_ bit xrs_debug_ exec_console_cmd get_actor_obj Actor_ CTimer_ ui_event_ cover_point reg_ demo_record_
	game_type alife_create_ ActionPlanner_ action_planner property_storage prefetch log GetFontArial14 GetFontArial21 rotation
	material_ color noise duality2 physics_ mapSpot script_ help DestroyRay ray_pick rq_target hud_ ui_ psActorFlags_ dik_to_bind
	bind_to_dik get_main_window TextureAtlas_ CUIStatic_ RegisterScriptCallback_]]):gmatch("%S+") do rawset(_G, name, magic) end
rawset(_G, "time_global", function() return 1000 end)
rawset(_G, "game", setmetatable({CTime = time, get_game_time = now, translate_string = function(s) return s end}, {__index = function() return magic end}))
rawset(_G, "lfs", magic)
command_line = function() return "" end
user_name = command_line
get_modded_exes_version = function() return 20260101 end
for _, name in ipairs{"ImGui", "EDDListType", "CSightParams", "net_packet", "vector4"} do rawset(_G, name, magic) end
get_modded_exes_name = function() return "test" end
-- An ini file without a section
for _, name in ipairs{"section_exist", "line_exist", "r_bool"} do ini_file[name] = function() return false end end
for _, name in ipairs{"r_float", "r_u32", "r_s32", "line_count"} do ini_file[name] = function() return 0 end end
for _, name in ipairs{"section_for_each", "r_string", "r_string_wq", "w_string", "w_bool", "save_at", "set_override_names", "set_readonly", "save_at_end"} do ini_file[name] = function() end end
ini_file.r_line = function() return false, "", "" end
rawset(_G, "system_ini", function() return ini_file("") end)
rawset(_G, "fcolor", magic)
local find_module = require
require = function(name) local ok, m = pcall(find_module, name) return ok and m or magic end
io.open = function() return nil, "no files here" end
io.lines = function() error("no files here") end
os.time = function() return 1 end os.clock = function() return 1 end os.date = function() return "date" end
collectgarbage = nil
math.randomseed(1) math.random = function(a, b) return b and a or a and 1 or 0.5 end
print = function() end
-- As in the engine a class goes to the local "this" of the caller, here of this function. A base that is missing because its
-- script could not be loaded here is an error instead of a crash
local make, is_class = class, is_class
class = function(name)
	local this = getfenv(2)
	local derive = make(name)
	return function(base)
		if not is_class(base) then error("no base class for " .. name, 2) end
		derive(base)
	end
end
debug.sethook(function() error("too long") end, "", 20000000)
)lua";

static const char after[] = R"lua(
local out = write
local raw, pairs, type, tostring, pcall, sort = rawget, pairs, type, tostring, pcall, table.sort
local info, concat = debug.getinfo, table.concat
local function where(f)
	if type(f) ~= "function" then return type(f) end
	local i = info(f, "S")
	return i.short_src .. ":" .. i.linedefined
end
local classes, seen = {}, {}
for space, t in pairs(_G) do
	if type(space) == "string" and type(t) == "table" and t ~= magic then
		for name, c in pairs(t) do
			if type(name) == "string" and is_script_class(c) and not seen[c] then
				seen[c] = true classes[#classes + 1] = {space .. "." .. name, c}
			end
		end
	end
end
for name, c in pairs(_G) do if is_script_class(c) and not seen[c] then seen[c] = true classes[#classes + 1] = {"_G." .. name, c} end end
sort(classes, function(a, b) return a[1] < b[1] end)
local list = {}
for name in pairs(member_names) do list[#list + 1] = name end
sort(list)
out("classes " .. #classes .. " names " .. #list)
debug.sethook()
local objects, found, patched, called = {}, 0, 0, 0
local inits = {}
for i, e in ipairs(classes) do
	inits[i] = e[2].__init
	e[2].__init = function() local s = super if s then s() end end
end
for i, e in ipairs(classes) do
	super = nil
	local ok, o = pcall(e[2])
	if ok then objects[i] = o else out(e[1] .. " object: " .. tostring(o)) end
end
for i, e in ipairs(classes) do e[2].__init = inits[i] end
for i, e in ipairs(classes) do
	local c, o, line = e[2], objects[i], {}
	for _, name in ipairs(list) do
		local f = c[name]
		if o then
			local g = o[name]
			if f ~= g then line[#line + 1] = name .. "=" .. where(f) .. "/" .. where(g) end
		end
		if f ~= nil then found = found + 1 line[#line + 1] = name .. "=" .. where(f) end
	end
	out(e[1] .. " " .. concat(line, " "))
end
-- Once more what the mods do, for every member of every class, while objects exist
for i, e in ipairs(classes) do
	local c, o = e[2], objects[i]
	for _, name in ipairs(list) do
		local old = c[name]
		if type(old) == "function" and o and name ~= "__init" and name ~= "__finalize" then
			local new = function(...) return old(...) end
			c[name] = new
			if o[name] ~= new or c[name] ~= new then out("patch lost: " .. e[1] .. "." .. name) end
			o[name] = old
			if o[name] ~= old or c[name] ~= new then out("own field lost: " .. e[1] .. "." .. name) end
			o[name] = nil
			if o[name] ~= new then out("not back: " .. e[1] .. "." .. name) end
			c[name] = nil
			if c[name] ~= nil or o[name] ~= nil then out("not gone: " .. e[1] .. "." .. name) end
			c[name] = old
			patched = patched + 1
		end
	end
end
out("found " .. found .. " patched " .. patched)
jit.off() jit.flush()
-- The engine's methods do not check their arguments: without its real objects around, more of the same kind of patches
for _, name in ipairs{"id", "position", "section", "position_ref", "const_self", "same", "see", "look_at"} do
	game_object[name] = function() return name end
end
for _, name in ipairs{"add", "distance_to", "set"} do
	local old = vector[name]
	vector[name] = function(self, ...)
		for i = 1, select("#", ...) do if type((select(i, ...))) ~= "number" then error("not a number") end end
		if type(self) ~= "userdata" or name ~= "set" or select("#", ...) ~= 3 then error("not a vector") end
		return old(self, ...)
	end
end
for name in pairs(engine_classes) do
	for _, m in ipairs{"Update", "evaluate", "execute", "Close", "net_destroy", "Reset", "Show", "GetWidth", "section_name", "setup"} do
		local c = _G[name]
		local old = c[m]
		if type(old) == "function" and info(old, "S").what == "C" then
			c[m] = function(self, ...) if not is_object(self) then error("not an object") end return old(self, ...) end
		end
	end
end
for i, e in ipairs(classes) do
	local o = objects[i]
	for _, name in ipairs(list) do
		local f = o and o[name]
		if type(f) == "function" and info(f, "S").what == "Lua" and name ~= "__init" and name ~= "__finalize" then
			debug.sethook(function() error("too long") end, "", 300000)
			local ok, r = pcall(f, o, magic, magic)
			debug.sethook()
			called = called + 1
			r = type(r) == "string" and r:gsub("0x%x+", "ADDRESS") or type(r)
			out("call " .. e[1] .. "." .. name .. " " .. tostring(ok) .. " " .. (r:find("too long", 1, true) and "too long" or r))
		end
	end
end
out("called " .. called)
)lua";

static int is_object(lua_State* L) { lua_pushboolean(L, luabind::detail::is_class_object(L, 1) != nullptr); return 1; }
static int write_line(lua_State* L) { puts(lua_tostring(L, 1)); return 0; }
static int is_script_class(lua_State* L)
{
	bool yes = lua_type(L, 1) == LUA_TUSERDATA && luabind::detail::is_class_rep(L, 1)
		&& static_cast<luabind::detail::class_rep*>(lua_touserdata(L, 1))->get_class_type() == luabind::detail::class_rep::lua_class;
	lua_pushboolean(L, yes);
	return 1;
}

static int is_class(lua_State* L)
{
	lua_pushboolean(L, lua_type(L, 1) == LUA_TUSERDATA && luabind::detail::is_class_rep(L, 1));
	return 1;
}

int main(int argc, char** argv)
{
	setvbuf(stdout, nullptr, _IOFBF, 1 << 20);
	const bool last = argc > 1 && !strcmp(argv[1], "last");
	std::vector<std::string> paths;
	for (int i = 2; i < argc; ++i)
	{
		std::vector<std::string> some;
		for (auto& f : std::filesystem::recursive_directory_iterator(argv[i], std::filesystem::directory_options::skip_permission_denied))
			if (f.is_regular_file() && lower(f.path().extension().string()) == ".script")
				some.push_back(f.path().string());
		std::sort(some.begin(), some.end());
		paths.insert(paths.end(), some.begin(), some.end());
	}
	for (auto& p : paths)
		if (const std::string name = lower(std::filesystem::path(p).stem().string()); last || !files.count(name))
			files[name] = p;

	for (int i = 0; i < 3; ++i)
		objects().push_back(new game_object(i));
	lua_State* L = state = new_game();
	export_stub<0>(L);
	run(L, "property_evaluator_ = nil"); // the one of game.h serves
	lua_register(L, "is_class", &is_class);
	run(L, before);
	ai().engine.setup_auto_load();
	lua_settop(L, 0);
	if (files.count("_g"))
		ai().engine.load("_G", files["_g"]);
	lua_cpcall(L, &load_all, nullptr);
	lua_settop(L, 0);

	lua_register(L, "write", &write_line);
	lua_register(L, "is_object", &is_object);
	lua_newtable(L);
	for (const char* n : names)
	{
		lua_pushboolean(L, 1);
		lua_setfield(L, -2, strcmp(n, "property_evaluator_") ? n : "property_evaluator");
	}
	lua_pushstring(L, "engine_classes");
	lua_insert(L, -2);
	lua_rawset(L, LUA_GLOBALSINDEX);
	lua_register(L, "is_script_class", &is_script_class);
	std::set<std::string> members;
	for (auto& f : files)
	{
		std::ifstream in(f.second, std::ios::binary);
		std::string line;
		while (std::getline(in, line))
		{
			// "function a.b:name(" and "a.b.name = function"
			const size_t at = line.find("function");
			if (at == std::string::npos)
				continue;
			size_t end = line.find('(', at);
			if (end == std::string::npos)
				continue;
			const std::string head = line.substr(at + 8, end - at - 8), left = line.substr(0, at);
			for (std::string part : {head, left.substr(0, left.find('='))})
			{
				while (!part.empty() && isspace((unsigned char)part.back())) part.pop_back();
				size_t b = part.size();
				while (b && (isalnum((unsigned char)part[b - 1]) || part[b - 1] == '_')) --b;
				if (b && b < part.size() && (part[b - 1] == '.' || part[b - 1] == ':'))
					members.insert(part.substr(b));
			}
		}
	}
	lua_newtable(L);
	for (auto& m : members)
	{
		lua_pushboolean(L, 1);
		lua_setfield(L, -2, m.c_str());
	}
	lua_pushstring(L, "member_names");
	lua_insert(L, -2);
	lua_rawset(L, LUA_GLOBALSINDEX);
	printf("scripts %d loaded %d broken %d\n", int(files.size()), loaded, broken);
	if (luaL_loadstring(L, after) || lua_pcall(L, 0, 0, 0))
		printf("after: %s\n", lua_tostring(L, -1));
	lua_close(L);
	printf("closed\n");
}
