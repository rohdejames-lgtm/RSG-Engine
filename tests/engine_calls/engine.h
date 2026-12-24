#pragma once
// A small engine with a table for compiled code (src/xrGame/script_trace_calls.h), as the game has one
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <luabind/luabind.hpp>
#include <luabind/raw_policy.hpp>
#include <luabind/class_info.hpp>
#include <luabind/return_reference_to_policy.hpp>
#include "script_trace_calls.h"

struct vec
{
	float x, y, z;
	vec& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	float distance_to(const vec& v) const { return (x - v.x) + (y - v.y) + (z - v.z); }
};

inline std::string engine_log; // what the engine functions log, part of what is compared
inline unsigned now = 1000;
inline unsigned helper_calls = 0;

struct thing // CScriptGameObject
{
	luabind::userdata_slot luabind_userdata;
	int id_;
	bool gone = false;
	float health_, light_;
	vec pos_;
	std::string section_;
	bool wounded_ = false;
	explicit thing(int i) : id_(i), health_(i % 3 ? i * .1f : 0.f), light_(i * .37f), pos_{i * 1.5f, i * .25f, 3.f}, section_("sim_" + std::to_string(i % 5)) {}
	bool ok(const char* f) const { if (gone) engine_log += std::string(f) + " of a destroyed object\n"; return !gone; }
	int id() const { return ok("id") ? id_ : 65535; }
	bool alive() const { return ok("alive") && health_ > 0; }
	bool see(const thing* o) const
	{
		if (!ok("see") || !o) return false;
		if (!(health_ > 0)) { engine_log += "see: dead object\n"; return false; }
		return (id_ * 31 + o->id_) % 4 != 0;
	}
	bool see(const char* section) const { return ok("see") && section_ == section; }
	// Two overloads: without error checking luabind reads through null for an argument that is no object
	unsigned memory_time(const thing* o) const { return ok("memory_time") && o ? id_ * 100000u + o->id_ : 0; }
	unsigned memory_time(const char*) const { return 0; }
	float light() const { return ok("light") ? light_ : 0; }
	const char* section() const { return ok("section") ? section_.c_str() : nullptr; }
	bool wounded() const { return ok("wounded") && wounded_; }
	void wounded(bool v) { if (ok("wounded")) wounded_ = v; }
	float health() const { return ok("health") ? health_ : -1; }
	void set_health(float v) { if (ok("health")) health_ = v; }
	vec position() const { return ok("position") ? pos_ : vec{}; }
	int plus(int n) const { return ok("plus") ? id_ + n : 0; }
	bool is(const char* s) const { return ok("is") && section_ == s; }
	int moody() const { return id_; } // its helper has no answer for even ids
	int faulty() const { return id_; } // its helper is wrong for ids over 20
};
inline float distance_raw(thing* a, lua_State* L, thing* b)
{
	if (!a || !b) { luaL_error(L, "distance_to: object is nil"); return 0; }
	return a->pos_.distance_to(b->pos_);
}
inline unsigned time_global() { return now; }

struct render_device // CRenderDevice: one object of the engine, a method of the same name as a free function, plain members
{
	unsigned time = 500, frame = 77;
	float delta = 16.5f;
};
inline render_device the_device;
inline render_device* get_device() { return &the_device; }
inline unsigned device_time(const render_device* d) { return d->time; }
inline unsigned hours() { return now / 7 % 24; }

inline std::vector<thing*> things;
inline thing* object_by_id(int id) { return size_t(id) < things.size() ? things[id] : nullptr; }
inline void* test_allocator(void*, const void* p, size_t size)
{
	if (size) return realloc(const_cast<void*>(p), size);
	free(const_cast<void*>(p));
	return nullptr;
}

namespace helpers
{
	using namespace script_trace_calls;
	static const thing* live(const thing* o) { ++helper_calls; return o && !o->luabind_userdata.dead() && !o->gone ? o : nullptr; }
	static number id(const thing* o) { if (!live(o)) return no_answer(); return o->id_; }
	static yes_no alive(const thing* o) { if (!live(o)) return no_answer(); return o->health_ > 0; }
	static yes_no see(const thing* o, const thing* w) { if (!live(o) || !live(w) || !(o->health_ > 0)) return no_answer(); return o->see(w); }
	static number memory_time(const thing* o, const thing* w) { if (!live(o) || !live(w)) return no_answer(); return o->memory_time(w); }
	static number light(const thing* o) { if (!live(o)) return no_answer(); return o->light_; }
	static text section(const thing* o) { if (!live(o)) return no_answer(); return o->section_.c_str(); }
	static yes_no wounded(const thing* o) { if (!live(o)) return no_answer(); return o->wounded_; }
	static number health(const thing* o) { if (!live(o)) return no_answer(); return o->health_; }
	static number distance(const thing* o, const thing* w) { if (!live(o) || !live(w)) return no_answer(); return o->pos_.distance_to(w->pos_); }
	static number plus(const thing* o, int n) { if (!live(o)) return no_answer(); return o->id_ + n; }
	static yes_no is(const thing* o, const char* s) { if (!live(o)) return no_answer(); return o->section_ == s; }
	static number moody(const thing* o) { if (!live(o) || o->id_ % 2 == 0) return no_answer(); return o->id_; }
	static number faulty(const thing* o) { if (!live(o)) return no_answer(); return o->id_ > 20 ? -1 : o->id_; }
	static number x(const vec* v) { if (!v) return no_answer(); return v->x; }
	static number y(const vec* v) { if (!v) return no_answer(); return v->y; }
	static number time() { ++helper_calls; return now; }
	static number device_time(const render_device* d) { ++helper_calls; if (!d) return no_answer(); return d->time; }
	static number device_frame(const render_device* d) { ++helper_calls; if (!d) return no_answer(); return d->frame; }
	static number device_delta(const render_device* d) { ++helper_calls; if (!d) return no_answer(); return d->delta; }
	static number hour() { ++helper_calls; return hours(); }
}

inline script_trace_calls::table trace_calls;
inline int table_messages = 0;

inline lua_State* new_engine(int mode)
{
	using namespace luabind;
	luabind::allocator = &test_allocator;
	lua_State* L = luaL_newstate();
	luaJIT_gc_udhint(L);
	luaL_openlibs(L);
	open(L);
	bind_class_info(L);
	module(L)[
		class_<vec>("vector").def(constructor<>())
			.def_readwrite("x", &vec::x).def_readwrite("y", &vec::y).def_readwrite("z", &vec::z)
			.def("set", &vec::set, return_reference_to<1>()).def("distance_to", &vec::distance_to),
		class_<thing>("game_object").def(constructor<int>())
			.enum_("kind")[value("enemy", 2), value("friend", 0)]
			.property("health", &thing::health, &thing::set_health)
			.def("id", &thing::id).def("alive", &thing::alive)
			.def("see", (bool (thing::*)(const thing*) const) &thing::see).def("see", (bool (thing::*)(const char*) const) &thing::see)
			.def("memory_time", (unsigned (thing::*)(const thing*) const) &thing::memory_time).def("memory_time", (unsigned (thing::*)(const char*) const) &thing::memory_time)
			.def("light", &thing::light).def("section", &thing::section)
			.def("wounded", (bool (thing::*)() const) &thing::wounded).def("wounded", (void (thing::*)(bool)) &thing::wounded)
			.def("position", &thing::position).def("plus", &thing::plus).def("is", &thing::is)
			.def("moody", &thing::moody).def("faulty", &thing::faulty)
			.def("distance_to", &distance_raw, raw<2>()).def("distance_to", (unsigned (thing::*)(const char*) const) &thing::memory_time),
		class_<render_device>("render_device").def("time_global", &device_time)
			.def_readonly("frame", &render_device::frame).def_readonly("f_time_delta", &render_device::delta),
		def("device", &get_device),
		def("time_global", &time_global), def("object_by_id", &object_by_id)
	];
	module(L, "level")[def("hours", &hours)];

	using namespace script_trace_calls;
	trace_calls.opened(L, [](const char* name, const char* message) { ++table_messages; printf("  %s: %s\n", name, message); });
	trace_calls.in_class<thing>();
	for (const entry& e : {method<&helpers::id>("id"), method<&helpers::alive>("alive"), method<&helpers::see>("see"),
	                       method<&helpers::memory_time>("memory_time"), method<&helpers::light>("light"),
	                       method<&helpers::section>("section"), method<&helpers::wounded>("wounded"),
	                       method<&helpers::distance>("distance_to"), method<&helpers::plus>("plus"), method<&helpers::is>("is"),
	                       method<&helpers::moody>("moody"), method<&helpers::faulty>("faulty"), property<&helpers::health>("health")})
		trace_calls.add(e);
	trace_calls.in_class<vec>();
	trace_calls.add(property<&helpers::x>("x"));
	trace_calls.add(property<&helpers::y>("y"));
	trace_calls.add(function<&helpers::time>("time_global"));
	trace_calls.add(function<&helpers::hour>("level.hours"));
	trace_calls.in_class<render_device>();
	trace_calls.add(method<&helpers::device_time>("time_global"));
	trace_calls.add(property<&helpers::device_frame>("frame"));
	trace_calls.add(property<&helpers::device_delta>("f_time_delta"));
	if (!trace_calls.apply(mode))
		abort();
	return L;
}
