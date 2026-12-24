// Test of CScriptEngine's short cut for names that are already loaded (find_loaded_object).
// The Lua here is a stand-in with just the calls the function uses: tables with string keys,
// a stack, raw reads and reads that fall back to a metatable's __index table.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#define LUA_GLOBALSINDEX (-10002)
#define LUA_TNIL 0
#define LUA_TNUMBER 3
#define LUA_TSTRING 4
#define LUA_TTABLE 5
#define LUA_TFUNCTION 6
#define LUA_TUSERDATA 7

typedef char* LPSTR;
typedef const char* LPCSTR;

struct Table;
struct Value
{
	int type = LUA_TNIL;
	int id = 0; // identity of a function, userdata or number
	std::string text;
	Table* table = nullptr;
	bool same(const Value& o) const { return type == o.type && id == o.id && text == o.text && table == o.table; }
};
struct Table
{
	std::map<std::string, Value> raw;
	Table* index = nullptr; // metatable.__index
};
struct lua_State
{
	std::vector<Value> stack;
	Table* globals = nullptr;
	std::vector<std::unique_ptr<Table>> tables;
	Table* make() { tables.emplace_back(new Table()); return tables.back().get(); }
};

static Value& at(lua_State* L, int i)
{
	static Value globals;
	if (i == LUA_GLOBALSINDEX)
	{
		globals = Value();
		globals.type = LUA_TTABLE;
		globals.table = L->globals;
		return globals;
	}
	assert(i != 0);
	size_t pos = i > 0 ? size_t(i - 1) : L->stack.size() - size_t(-i);
	assert(pos < L->stack.size());
	return L->stack[pos];
}
static int lua_gettop(lua_State* L) { return int(L->stack.size()); }
static void lua_settop(lua_State* L, int n) { assert(n >= 0); L->stack.resize(size_t(n)); }
static void lua_pop(lua_State* L, int n) { lua_settop(L, lua_gettop(L) - n); }
static void lua_pushvalue(lua_State* L, int i) { Value v = at(L, i); L->stack.push_back(v); }
static void lua_pushstring(lua_State* L, const char* s) { Value v; v.type = LUA_TSTRING; v.text = s; L->stack.push_back(v); }
static int lua_type(lua_State* L, int i) { return at(L, i).type; }
static bool lua_istable(lua_State* L, int i) { return lua_type(L, i) == LUA_TTABLE; }
static bool lua_isnil(lua_State* L, int i) { return lua_type(L, i) == LUA_TNIL; }
static int lua_rawequal(lua_State* L, int a, int b) { return at(L, a).same(at(L, b)); }
static void lua_remove(lua_State* L, int i) { Value* v = &at(L, i); L->stack.erase(L->stack.begin() + (v - L->stack.data())); }
static void lua_rawget(lua_State* L, int i)
{
	Value t = at(L, i);
	assert(t.type == LUA_TTABLE);
	std::string key = L->stack.back().text;
	auto it = t.table->raw.find(key);
	L->stack.back() = it == t.table->raw.end() ? Value() : it->second;
}
static void lua_gettable(lua_State* L, int i)
{
	Value t = at(L, i);
	assert(t.type == LUA_TTABLE);
	std::string key = L->stack.back().text;
	for (Table* tb = t.table; tb; tb = tb->index)
	{
		auto it = tb->raw.find(key);
		if (it != tb->raw.end() && it->second.type != LUA_TNIL)
		{
			L->stack.back() = it->second;
			return;
		}
	}
	L->stack.back() = Value();
}

#include "find_loaded_object.inl"

// The lookup of CScriptEngine::function_object once the script is loaded, in its own order:
// CScriptStorage::namespace_loaded, the direct read of CScriptStorage::object, then the fetch through
// name_space(), which reads with metatables from the globals table. result 0: not found, 1: found, 2: fatal.
static int full_lookup(lua_State* L, const char* name_space, const char* identifier, int type, Value& value)
{
	const int top = lua_gettop(L);
	lua_pushstring(L, "_G");
	lua_rawget(L, LUA_GLOBALSINDEX);
	char buffer[256];
	strcpy(buffer, name_space);
	for (char* s = buffer; ;)
	{
		if (!*s) { lua_settop(L, top); return 0; }
		char* dot = strchr(s, '.');
		if (dot) *dot = 0;
		if (!lua_istable(L, -1)) { lua_settop(L, top); return 2; } // the engine would index a non-table
		lua_pushstring(L, s);
		lua_rawget(L, -2);
		if (lua_isnil(L, -1)) { lua_settop(L, top); return 0; }
		if (!lua_istable(L, -1)) { lua_settop(L, top); return 2; }
		lua_remove(L, -2);
		if (!dot) break;
		s = dot + 1;
	}
	lua_pushstring(L, identifier);
	lua_rawget(L, -2);
	const bool found = type != LUA_TNIL && lua_type(L, -1) == type;
	lua_settop(L, top);
	if (!found) return 0; // the engine goes on to scan the table for number keys; the short cut never answers there

	lua_pushvalue(L, LUA_GLOBALSINDEX);
	strcpy(buffer, name_space);
	for (char* s = buffer; *s;)
	{
		char* dot = strchr(s, '.');
		if (dot) *dot = 0;
		lua_pushstring(L, s);
		lua_gettable(L, -2);
		lua_remove(L, -2);
		if (!dot) break;
		s = dot + 1;
	}
	lua_pushstring(L, identifier);
	lua_gettable(L, -2);
	value = L->stack.back();
	lua_settop(L, top);
	return 1;
}

static Value function(int id) { Value v; v.type = LUA_TFUNCTION; v.id = id; return v; }
static Value table(Table* t) { Value v; v.type = LUA_TTABLE; v.table = t; return v; }

static int checks = 0, short_cuts = 0;
static void check(lua_State* L, const char* name_space, const char* identifier, int type, int expect_short_cut)
{
	++checks;
	L->stack.clear();
	lua_pushstring(L, "guard"); // something below, to catch a wrong stack depth
	std::vector<Value> before = L->stack;

	Value full;
	int full_result = full_lookup(L, name_space, identifier, type, full);

	char buffer[256];
	strcpy(buffer, name_space);
	bool fast = find_loaded_object(L, buffer, identifier, type);
	assert(!strcmp(buffer, name_space)); // the name is given back unchanged
	if (fast)
	{
		++short_cuts;
		assert(full_result == 1);
		assert(lua_gettop(L) == int(before.size()) + 1);
		assert(L->stack.back().same(full));
		lua_pop(L, 1);
	}
	assert(L->stack.size() == before.size() && L->stack[0].same(before[0]));
	if (expect_short_cut >= 0 && int(fast) != expect_short_cut)
	{
		printf("%s . %s (type %d): short cut %d, expected %d\n", name_space, identifier, type, int(fast), expect_short_cut);
		assert(false);
	}
}

int main()
{
	lua_State state;
	lua_State* L = &state;
	Table* G = L->globals = L->make();
	G->raw["_G"] = table(G);
	G->raw["CBulletOnInit"] = function(1);
	G->raw["a_number"].type = LUA_TNUMBER;
	G->raw["a_string"].type = LUA_TSTRING;
	G->raw["a_string"].text = "x";

	Table* module = L->make();
	G->raw["visual_memory_manager"] = table(module);
	module->raw["get_visible_value"] = function(2);
	module->raw["descriptions"] = table(L->make());
	module->raw["object"].type = LUA_TUSERDATA;
	module->raw["object"].id = 5;
	Table* inner = L->make();
	module->raw["sub"] = table(inner);
	inner->raw["f"] = function(3);
	inner->raw["42"] = function(4);

	// a module whose functions sit behind __index only: the full lookup does not find those either
	Table* behind = L->make();
	behind->raw["inherited"] = function(6);
	Table* derived = L->make();
	derived->index = behind;
	derived->raw["own"] = function(7);
	G->raw["derived"] = table(derived);
	// globals with a fallback table, as the engine's auto-load metatable
	Table* fallback = L->make();
	fallback->raw["late_module"] = table(L->make());
	G->index = fallback;

	const char* spaces[] = {"_G", "visual_memory_manager", "visual_memory_manager.sub", "derived", "missing",
		"missing.sub", "visual_memory_manager.missing", "a_number", "a_string.x", "visual_memory_manager.object",
		"late_module", "", ".", "_G.", ".visual_memory_manager", "visual_memory_manager..sub", "_G._G",
		"_G.visual_memory_manager", "CBulletOnInit"};
	const char* names[] = {"CBulletOnInit", "get_visible_value", "f", "42", "own", "inherited", "descriptions",
		"object", "a_number", "missing", "_G", "sub", ""};
	const int types[] = {LUA_TFUNCTION, LUA_TTABLE, LUA_TUSERDATA, LUA_TNUMBER, LUA_TNIL};

	for (int pass = 0; pass < 2; ++pass)
	{
		for (const char* s : spaces)
			for (const char* n : names)
				for (int t : types)
					check(L, s, n, t, -1);
		// second pass: _G["_G"] is another table, the short cut must stand back everywhere
		if (pass == 0)
		{
			assert(short_cuts >= 15);
			check(L, "_G", "CBulletOnInit", LUA_TFUNCTION, 1);
			check(L, "visual_memory_manager", "get_visible_value", LUA_TFUNCTION, 1);
			check(L, "visual_memory_manager.sub", "f", LUA_TFUNCTION, 1);
			check(L, "visual_memory_manager", "descriptions", LUA_TTABLE, 1);
			check(L, "derived", "own", LUA_TFUNCTION, 1);
			check(L, "derived", "inherited", LUA_TFUNCTION, 0);
			check(L, "late_module", "f", LUA_TFUNCTION, 0);
			check(L, "missing", "f", LUA_TFUNCTION, 0);
			check(L, "_G", "missing", LUA_TFUNCTION, 0);
			check(L, "_G", "a_number", LUA_TFUNCTION, 0);
			Table* other = L->make();
			other->raw["_G"] = table(other);
			other->raw["CBulletOnInit"] = function(9);
			G->raw["_G"] = table(other);
			short_cuts = 0;
		}
		else
			assert(short_cuts == 0);
	}
	printf("%d lookups compared with the full lookup, all passed\n", checks);
	return 0;
}
