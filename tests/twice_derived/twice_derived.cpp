// A script class over 1, 2, 3 and 4 levels of script classes, given to the engine as server objects, binders and actions are
// (adopt): the Lua part must live as long as the object, go with it, and go back to Lua when the engine gives it back. And
// the shortcut for functions that no script has replaced (wrap_base::left_to_cpp) must see a function of any level.
#include <luabind/luabind.hpp>
#include <luabind/adopt_policy.hpp>
#include <luabind/dead_object.hpp>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
typedef const char* LPCSTR;
using namespace luabind;
#include "script_export_macroses.h"

struct NET_Packet { std::string text; void add(LPCSTR s) { text += s; } };
struct server_object
{
	static int alive, wrong_deletes;
	int state = 7;
	unsigned mark = 0xfeedbeef;
	server_object(LPCSTR) { ++alive; }
	virtual ~server_object() { if (mark != 0xfeedbeef) ++wrong_deletes; mark = 0; --alive; }
	virtual void STATE_Write(NET_Packet& p) { p.text += "engine"; }
	virtual bool can_save() const { return state == 7; }
	virtual void update() { ++state; }
};
int server_object::alive = 0, server_object::wrong_deletes = 0;
struct zone : server_object // what luabind must cast to: another class of the engine in between
{
	zone(LPCSTR s) : server_object(s) {}
	void STATE_Write(NET_Packet& p) override { server_object::STATE_Write(p); p.text += " zone"; }
};
template <typename T> struct wrapper : T, wrap_base
{
	typedef T inherited; typedef wrapper<T> self_type;
	wrapper(LPCSTR s) : T(s) {}
	~wrapper() { ::luabind::detail::forget_userdata(*this); }
	DEFINE_LUA_WRAPPER_METHOD_R2P1_V1(STATE_Write, NET_Packet)
	DEFINE_LUA_WRAPPER_CONST_METHOD_0(can_save, bool)
	DEFINE_LUA_WRAPPER_METHOD_V0(update)
};
#define VIRTUALS(a, b) DEFINE_LUABIND_VIRTUAL_FUNCTION(a, b, STATE_Write) DEFINE_LUABIND_VIRTUAL_FUNCTION(a, b, can_save) DEFINE_LUABIND_VIRTUAL_FUNCTION(a, b, update)

static server_object* s_taken;
static void take(server_object* o) { s_taken = o; }
static server_object* give_back() { server_object* o = s_taken; s_taken = nullptr; return o; }
static int s_errors = 0, s_bad = 0;
static int on_error(lua_State* L) { ++s_errors; std::printf("  error in a script: %s\n", lua_tostring(L, -1)); return 1; }
static void* memory(void*, const void* p, size_t n) { if (n) return realloc((void*)p, n); free((void*)p); return nullptr; }
// luabind takes the memory of its objects from the allocator above, and the engine gives it back there, too (xr_delete)
static void engine_delete(server_object* o) { void* p = dynamic_cast<void*>(o); o->~server_object(); free(p); }
static lua_State* L;
static void run(const std::string& code)
{
	if (luaL_loadstring(L, code.c_str()) || lua_pcall(L, 0, 0, 0)) { std::printf("%s\n", lua_tostring(L, -1)); std::exit(2); }
}
static bool is(const std::string& question)
{
	run("ANSWER = " + question);
	lua_getglobal(L, "ANSWER"); const bool yes = lua_toboolean(L, -1); lua_pop(L, 1);
	return yes;
}
static bool check(bool right, const std::string& what)
{
	if (!right) { ++s_bad; std::printf("WRONG: %s\n", what.c_str()); }
	return right;
}
// luabind leaves the last made object in the global "super" until the next one is made
static void collect() { run("super = nil"); for (int i = 0; i < 3; ++i) lua_gc(L, LUA_GCCOLLECT, 0); }
static std::string written(server_object* o) { NET_Packet p; o->STATE_Write(p); return p.text; }

int main()
{
	luabind::allocator = &memory;
	L = luaL_newstate(); luaL_openlibs(L); open(L); set_pcall_callback(&on_error);
	module(L)[
		class_<NET_Packet>("net_packet").def("add", &NET_Packet::add),
		class_<server_object, wrapper<server_object>>("cse_object").def(constructor<LPCSTR>()) VIRTUALS(server_object, wrapper<server_object>)
			.def_readwrite("state", &server_object::state),
		class_<zone, wrapper<zone>, bases<server_object>>("cse_zone").def(constructor<LPCSTR>()) VIRTUALS(zone, wrapper<zone>),
		def("take", &take, adopt<1>()), def("give_back", &give_back, adopt<result>())
	];
	run("SEEN = setmetatable({}, { __mode = 'v' })");
	for (const std::string engine : {"cse_object", "cse_zone"})
	{
		std::string base = engine;
		const std::string plain = engine == "cse_zone" ? "engine zone" : "engine";
		for (int level = 1; level <= 4; ++level)
		{
			const std::string cls = "se_" + engine.substr(4) + std::to_string(level), at = cls + ": ";
			run("class '" + cls + "' (" + base + ") function " + cls + ":__init(s) super(s) self.own" + std::to_string(level) + " = " + std::to_string(level) + " end");
			const auto make = [&] { run("local o = " + cls + "('a') SEEN[1] = o take(o)"); collect(); return s_taken; };

			// Given to the engine and kept by nobody else
			server_object* o = make();
			if (check(is("SEEN[1] ~= nil"), at + "the Lua part was collected while the engine had the object"))
			{
				check(o->can_save(), at + "can_save");
				check(written(o) == plain, at + "writes '" + written(o) + "'");
				o->update();
				// Level 4 has the can_save that level 3 got below: always true
				check(o->state == 8 && o->can_save() == (level == 4), at + "update");
				check(is("SEEN[1].own1 == 1 and SEEN[1].own" + std::to_string(level) + " == " + std::to_string(level) + " and SEEN[1].state == 8"), at + "its fields");

				// A function of the lowest level counts for this class at once, and for classes made from it later
				if (level == 2)
				{
					run("function " + cls + ":STATE_Write(p) " + base + ".STATE_Write(self, p) p:add(' level2') end");
					check(written(o) == plain + " level2", at + "replaced while in use, writes '" + written(o) + "'");
				}
				if (level > 2)
				{
					check(written(o) == plain, at + "the function of the engine again");
					run("function " + cls + ":can_save() return 'own' == 'own' end");
					check(o->can_save(), at + "can_save of its own");
				}
			}
			else
			{
				run("SEEN = setmetatable({}, { __mode = 'v' })"); // calling it would crash, and ~wrapper needs none of it
				s_taken = nullptr; server_object::alive = 0;
				std::printf("       (calls into it would crash)\n");
				base = cls;
				continue;
			}

			// The engine deletes it: a script that kept it is told, and the Lua part can go
			run("KEPT = SEEN[1]");
			engine_delete(o); s_taken = nullptr;
			check(server_object::alive == 0, at + "deleted by the engine");
			check(is("(function() local ok, why = pcall(function() return KEPT.state end) return not ok and why:find('removed') ~= nil end)()"),
				at + "a script that kept the deleted object is not told");
			run("KEPT = nil"); collect();
			check(is("SEEN[1] == nil"), at + "the Lua part stays after the object is gone");
			check(server_object::alive == 0 && !server_object::wrong_deletes, at + "deleted twice");

			// The engine gives it back: now it belongs to Lua alone
			make();
			run("BACK = give_back()"); collect();
			check(server_object::alive == 1 && is("rawequal(BACK, SEEN[1]) and BACK.own1 == 1"), at + "given back");
			run("BACK = nil"); collect();
			check(server_object::alive == 0 && is("SEEN[1] == nil"), at + "given back and dropped: not deleted by Lua");

			// Never given away
			run("local o = " + cls + "('b') SEEN[1] = o"); collect();
			check(server_object::alive == 0 && is("SEEN[1] == nil") && !server_object::wrong_deletes, at + "one that Lua keeps to itself");

			// Many at once, collected in between, deleted in another order
			std::vector<server_object*> many;
			for (int i = 0; i < 300; ++i) { run("take(" + cls + "('c'))"); many.push_back(s_taken); if (i % 40 == 0) collect(); }
			collect();
			int good = 0;
			for (size_t i = 0; i < many.size(); ++i) { server_object* m = many[(i * 7) % many.size()]; good += m->can_save(); m->update(); good += m->state == 8; }
			check(good == 600, at + "300 objects");
			for (size_t i = 0; i < many.size(); ++i) engine_delete(many[(i * 11) % many.size()]);
			s_taken = nullptr; collect();
			check(server_object::alive == 0, at + "300 objects deleted");

			if (level == 2) run("function " + cls + ":STATE_Write(p) p:add('not for classes made before') end");
			if (level == 2) run(cls + ".STATE_Write = " + engine + ".STATE_Write"); // the levels above start from the engine's again
			base = cls;
		}
	}
	// A function of a level in the middle, made before the classes above it
	run("class 'm1' (cse_zone) function m1:__init(s) super(s) end function m1:can_save() return false end "
	    "class 'm2' (m1) function m2:__init(s) super(s) end function m2:STATE_Write(p) m1.STATE_Write(self, p) p:add(' m2') end "
	    "class 'm3' (m2) function m3:__init(s) super(s) end take(m3('d'))");
	collect();
	if (!s_bad)
	{
		check(!s_taken->can_save() && written(s_taken) == "engine zone m2", "functions of the two levels below, writes '" + written(s_taken) + "'");
		run("m1.can_save = function() return true end m2.STATE_Write = function(self, p) p:add('new') end"); // m3 has copies of the old ones
		check(!s_taken->can_save() && written(s_taken) == "engine zone m2", "a class in the middle changed later");
		run("m3.can_save = cse_zone.can_save m3.STATE_Write = cse_zone.STATE_Write");
		check(s_taken->can_save() && written(s_taken) == "engine zone", "the engine's functions put back");
		engine_delete(s_taken); collect();
		check(server_object::alive == 0, "the last one deleted");
	}
	check(!s_errors, "errors in scripts");
	std::puts(s_bad ? "twice_derived: FAILED" : "twice_derived: passed");
	return s_bad ? 1 : 0;
}
