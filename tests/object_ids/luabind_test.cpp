// Ids between C++ and Lua through the luabind of the tree: arguments, results, members, overloads, out values
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <luabind/luabind.hpp>
#include <luabind/out_value_policy.hpp>
#include "wide_id.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static void* allocate(void*, void const* p, size_t size)
{
	if (!size) { free(const_cast<void*>(p)); return nullptr; }
	return realloc(const_cast<void*>(p), size);
}

struct thing
{
	xr_object_id id = 70000u;
	xr_object_id parent = xr_object_id::invalid();
	xr_graph_id graph = 80000u;
};

// Free functions stand in for methods: calling any method fails with this luabind under g++, also one that returns int
static thing one;
static xr_object_id get(const thing* t) { return t->id; }
static const xr_object_id& get_reference(const thing* t) { return t->id; }
static void set(thing* t, xr_object_id value) { t->id = value; }
static xr_object_id last;
static thing* thing_by_id(xr_object_id id) { last = id; return id == one.id ? &one : nullptr; }
static int kind(xr_object_id) { return 1; }
static int kind(const char*) { return 2; }
static int by_reference(const xr_object_id& id) { return int(id.value()); }
static void find(float, xr_object_id& id) { id = 90000u; }
static unsigned plus(unsigned a, xr_object_id id, bool b) { return a + id.value() + b; }

static void run(lua_State* L, const char* code)
{
	if (luaL_dostring(L, code)) { printf("FAILED %s\n  %s\n", code, lua_tostring(L, -1)); exit(1); }
}

int main()
{
	using namespace luabind;
	luabind::allocator = &allocate;
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	open(L);
	module(L)
	[
		class_<thing>("thing")
			.def_readonly("id", &thing::id)
			.def_readwrite("parent", &thing::parent)
			.def_readonly("graph", &thing::graph),
		def("get", &get),
		def("get_reference", &get_reference),
		def("set", &set),
		def("object", &thing_by_id),
		def("kind", (int (*)(xr_object_id)) &kind),
		def("kind", (int (*)(const char*)) &kind),
		def("by_reference", &by_reference),
		def("find", &find, pure_out_value<2>()),
		def("plus", &plus)
	];
	run(L, "o = object(70000); assert(o)");
	run(L, "assert(type(o.id) == 'number' and o.id == 70000)");
	run(L, "assert(o.graph == 80000)");
	run(L, "assert(get(o) == 70000)");
	run(L, "assert(get_reference(o) == 70000)");
	run(L, "assert(o.parent == 65535); o.parent = 1048575; assert(o.parent == 1048575); o.parent = 65535; assert(o.parent == 65535)");
	run(L, "set(o, 12); assert(object(12) and not object(70000)); set(o, 70000)");
	run(L, "assert(kind(70000) == 1 and kind('a') == 2 and by_reference(99999) == 99999 and find(1) == 90000 and plus(1, 70000, true) == 70002)");
	run(L, "t = {}; t[o.id] = 1; assert(t[70000] == 1)");
	run(L, "object(-1)"); CHECK(last == xr_object_id::invalid());
	run(L, "object(65535)"); CHECK(!last.valid());
	run(L, "object(4294967295)"); CHECK(!last.valid());
	run(L, "object(5.9)"); CHECK(last == 5u);
	run(L, "object(nil)"); CHECK(last == 0u);
	lua_close(L);
	puts("luabind_test: ok");
}
