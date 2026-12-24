// The scripts of the add-on "hear less" and the GAMMA scripts they replace, with engine objects behind luabind: the same
// answers with lua_trace_engine_calls 0, 1 and 2. addon <equality.lua's folder> <file with "script<TAB>path" lines> <seed> <frames>
#include "engine.h"
#include <fstream>
#include <map>
#include <sstream>

struct being
{
	luabind::userdata_slot luabind_userdata;
	int id_ = 0, clsid_ = 0, asked = 0;
	bool alive_ = false, wounded_ = false, cover_ = false, on_ = false;
	float light_ = 0, threshold_ = 0, weight_ = 0;
	std::string section_, community_;
	std::map<int, bool> sees_;
	std::map<int, unsigned> memory_;
	int id() const { return id_; }
	int clsid() const { return clsid_; }
	bool alive() const { return alive_; }
	bool critically_wounded() { return wounded_; }
	bool in_smart_cover() const { return cover_; }
	bool on() const { return on_; }
	float light() const { return light_; }
	float threshold() const { return threshold_; }
	float weight() const { return weight_; }
	const char* section() const { return section_.c_str(); }
	const char* community() const { return community_.c_str(); }
	bool see(const being* o) const { const auto i = sees_.find(o->id_); return i != sees_.end() && i->second; }
	bool see(const char*) const { return false; }
	unsigned memory_time(const being& o) const { const auto i = memory_.find(o.id_); return i == memory_.end() ? 0 : i->second; }
	void set_see(int id, bool v) { sees_[id] = v; }
	void set_memory(int id, unsigned v) { memory_[id] = v; }
	void set_text(const char* s, const char* c) { section_ = s; community_ = c; }
};
static std::vector<being*> objects;
static being* new_object() { objects.push_back(new being); return objects.back(); }
static unsigned world_time, world_hours, world_minutes;
static unsigned get_time() { return world_time; }
static unsigned get_hours() { return world_hours; }
static unsigned get_minutes() { return world_minutes; }
static void set_time(unsigned t, unsigned h, unsigned m) { world_time = t; world_hours = h; world_minutes = m; }

namespace answers
{
	using namespace script_trace_calls;
	static const being* live(const being* o) { ++helper_calls; return o && !o->luabind_userdata.dead() ? o : nullptr; }
#define ANSWER(type, name) static type name(const being* o) { if (!live(o)) return no_answer(); return o->name##_; }
	ANSWER(number, id) ANSWER(number, clsid) ANSWER(yes_no, alive) ANSWER(yes_no, wounded) ANSWER(yes_no, cover) ANSWER(yes_no, on)
	ANSWER(number, light) ANSWER(number, threshold) ANSWER(number, weight)
	static text section(const being* o) { if (!live(o)) return no_answer(); return o->section(); }
	static text community(const being* o) { if (!live(o)) return no_answer(); return o->community(); }
	static yes_no see(const being* o, const being* w) { if (!live(o) || !live(w)) return no_answer(); return o->see(w); }
	static number memory_time(const being* o, const being* w) { if (!live(o) || !live(w)) return no_answer(); return o->memory_time(*w); }
	static number time() { ++helper_calls; return world_time; }
	static number hours() { ++helper_calls; return world_hours; }
	static number minutes() { ++helper_calls; return world_minutes; }
}

struct outcome { std::vector<std::string> transcript; unsigned recorded = 0, compiled = 0, helpers = 0, compared = 0; };

static outcome run(const char* folder, const char* files, const char* seed, const char* frames, int mode, bool jit)
{
	using namespace luabind;
	for (being* o : objects) delete o;
	objects.clear();
	helper_calls = 0;
	luabind::allocator = &test_allocator;
	lua_State* L = luaL_newstate();
	luaJIT_gc_udhint(L);
	luaL_openlibs(L);
	open(L);
	lua_pushnil(L); lua_setglobal(L, "class"); // the add-on's test has its own
	module(L)[
		class_<being>("engine_object")
			.def("id", &being::id).def("clsid", &being::clsid).def("alive", &being::alive).def("critically_wounded", &being::critically_wounded)
			.def("in_smart_cover", &being::in_smart_cover).def("attachable_item_enabled", &being::on).def("torch_enabled", &being::on)
			.def("get_luminocity", &being::light).def("visibility_threshold", &being::threshold).def("get_total_weight", &being::weight)
			.def("section", &being::section).def("character_community", &being::community)
			.def("see", (bool (being::*)(const being*) const) &being::see).def("see", (bool (being::*)(const char*) const) &being::see)
			.def("memory_time", &being::memory_time)
			.def_readwrite("set_id", &being::id_).def_readwrite("set_clsid", &being::clsid_).def_readwrite("set_alive", &being::alive_)
			.def_readwrite("set_wounded", &being::wounded_).def_readwrite("set_cover", &being::cover_).def_readwrite("set_on", &being::on_)
			.def_readwrite("set_light", &being::light_).def_readwrite("set_threshold", &being::threshold_).def_readwrite("set_weight", &being::weight_)
			.def("set_text", &being::set_text).def("set_see", &being::set_see).def("set_memory", &being::set_memory),
		def("new_engine_object", &new_object), def("engine_time_global", &get_time), def("set_engine_time", &set_time)
	];
	module(L, "engine_level")[def("get_time_hours", &get_hours), def("get_time_minutes", &get_minutes)];
	{
		using namespace script_trace_calls;
		trace_calls.opened(L, [](const char* name, const char* message) { printf("  %s: %s\n", name, message); });
		trace_calls.in_class<being>();
		for (const entry& e : {method<&answers::id>("id"), method<&answers::clsid>("clsid"), method<&answers::alive>("alive"),
		                       method<&answers::wounded>("critically_wounded"), method<&answers::cover>("in_smart_cover"),
		                       method<&answers::on>("attachable_item_enabled"), method<&answers::on>("torch_enabled"),
		                       method<&answers::light>("get_luminocity"), method<&answers::threshold>("visibility_threshold"),
		                       method<&answers::weight>("get_total_weight"), method<&answers::section>("section"),
		                       method<&answers::community>("character_community"), method<&answers::see>("see"),
		                       method<&answers::memory_time>("memory_time")})
			trace_calls.add(e);
		trace_calls.add(function<&answers::time>("engine_time_global"));
		trace_calls.add(function<&answers::hours>("engine_level.get_time_hours"));
		trace_calls.add(function<&answers::minutes>("engine_level.get_time_minutes"));
		if (!trace_calls.apply(mode)) abort();
	}
	luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | (jit ? LUAJIT_MODE_ON : LUAJIT_MODE_OFF));
	lua_newtable(L);
	const char* args[] = {folder, files, seed, frames};
	for (int i = 0; i < 4; ++i) { lua_pushstring(L, args[i]); lua_rawseti(L, -2, i); }
	lua_setglobal(L, "arg");
	std::string path = __FILE__;
	path = path.substr(0, path.rfind('/')) + "/addon.lua";
	if (luaL_loadfile(L, path.c_str()) || lua_pcall(L, 0, 1, 0)) printf("mode %d: %s\n", mode, lua_tostring(L, -1)), exit(1);
	outcome o;
	for (int i = 1;; ++i)
	{
		lua_rawgeti(L, 1, i);
		const char* s = lua_tostring(L, -1);
		if (!s) break;
		o.transcript.push_back(s);
		lua_pop(L, 1);
	}
	luaJIT_tracestat(L, -5, &o.recorded);
	luaJIT_tracestat(L, -2, &o.compiled);
	o.helpers = helper_calls;
	for (int i = 0; i < trace_calls.size(); ++i)
	{
		o.compared += trace_calls.count(i).same;
		if (trace_calls.count(i).different) printf("%s differs\n", trace_calls.name(i)), exit(1);
	}
	lua_settop(L, 0);
	lua_close(L);
	for (being* x : objects) x->luabind_userdata = luabind::userdata_slot();
	return o;
}

int main(int argc, char** argv)
{
	if (argc < 5) return printf("addon <folder of equality.lua> <file with scripts> <seed> <frames>\n"), 1;
	const auto go = [&](int mode, bool jit) { return run(argv[1], argv[2], argv[3], argv[4], mode, jit); };
	const outcome a = go(0, true);
	const struct { const char* name; outcome o; } others[] = {{"interpreter only", go(0, false)}, {"compiled engine calls", go(1, true)}, {"comparison", go(2, true)}};
	for (const auto& b : others)
	{
		size_t different = 0;
		for (size_t i = 0; i < std::max(a.transcript.size(), b.o.transcript.size()); ++i)
			if (i >= a.transcript.size() || i >= b.o.transcript.size() || a.transcript[i] != b.o.transcript[i])
				if (!different++) printf("%s, line %zu\n  %s\n  %s\n", b.name, i, i < a.transcript.size() ? a.transcript[i].c_str() : "-",
					i < b.o.transcript.size() ? b.o.transcript[i].c_str() : "-");
		if (different) return printf("%s: %zu of %zu different\n", b.name, different, a.transcript.size()), 1;
	}
	const outcome& on = others[1].o;
	printf("  %zu answers the same; compiled code: %u traces, %u engine calls in them, helpers called %u times; compared: %u, all the same\n",
		a.transcript.size(), on.compiled, on.recorded, on.helpers, others[2].o.compared);
	return !(on.recorded && on.helpers > a.transcript.size() && others[2].o.compared);
}
