// Scripts that kept an object the game has removed (luabind/dead_object.hpp, xrGame/dead_script_objects.h).
// "old": the script object is freed with the game object and the call goes on, as before; the sanitizer has to stop it.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <luabind/luabind.hpp>
#include <luabind/adopt_policy.hpp>
#include "dead_script_objects.h"

using luabind::dead_objects;
#define CHECK(x) do { if (!(x)) { printf("dead.cpp:%d: %s\n", __LINE__, #x); exit(1); } } while (0)

static lua_State* L;
static bool old_way;

struct game_object
{
	int id;
	struct script_object* script = nullptr;
};

// CScriptGameObject
struct script_object
{
	game_object* game;
	void* door = nullptr;
	luabind::userdata_slot luabind_userdata;
	static int alive, calls;

	script_object(game_object* g) : game(g) { ++alive; }
	virtual ~script_object()
	{
		--alive;
		if (!luabind_userdata.empty())
			luabind_userdata.release<script_object>(L);
	}
	int id() const { ++calls; return game->id; }
	void hit(float) { ++calls; ++game->id; --game->id; }
	void hit(const char*) { ++calls; ++game->id; --game->id; }
	bool see(script_object* o) { ++calls; return o ? o->game->id == game->id : false; }
	bool see_ref(const script_object& o) { ++calls; return o.game->id == game->id; }
	float health() const { ++calls; return float(game->id); }
	void set_health(float) { ++calls; game->id += 0; }
	int refused(luabind::functor<bool> f) { return f(this) ? 1 : 2; }
};
int script_object::alive = 0, script_object::calls = 0;

struct matrix { float m[16]; matrix() { m[0] = 5; } ~matrix() {} };
struct box { script_object* who; box() : who(nullptr) {} box(script_object* o) : who(o) { ++made; } virtual ~box() {} static int made; };
int box::made = 0;

// CScriptBinderObject and its wrapper
struct binder
{
	script_object* object;
	binder(script_object* o) : object(o) {}
	virtual ~binder() {}
	virtual bool update(int) { return false; }
};
struct binder_wrapper : binder, luabind::wrap_base
{
	binder_wrapper(script_object* o) : binder(o) {}
	~binder_wrapper() { if (!old_way) luabind::detail::forget_userdata(*this); }
	bool update(int t) override { return luabind::call_member<bool>(this, "update", t); }
	static bool update_static(binder* b, int t) { return b->binder::update(t); }
};
static binder* bound;
static void bind(binder* b) { bound = b; }

static dead_script_objects<script_object> graves;
static std::vector<game_object*> objects;
static script_object* script_of(game_object* g)
{
	if (g && !g->script)
		g->script = new script_object(g);
	return g ? g->script : nullptr;
}
static script_object* object_by_id(int id) { return size_t(id) < objects.size() ? script_of(objects[id]) : nullptr; }
static int id_of(script_object* o) { return o ? o->id() : -1; }
static bool is_nil(script_object* o) { return !o; }

// CGameObject::net_Destroy, CScriptGameObject::game_object_gone
static void destroy(int id)
{
	game_object* g = objects[id];
	objects[id] = nullptr;
	if (script_object* s = g->script)
	{
		if (old_way)
			delete s;
		else
		{
			if (!s->luabind_userdata.empty())
				s->luabind_userdata.release<script_object>(L);
			s->luabind_userdata.set_dead();
			s->game = nullptr;
			graves.add(s);
		}
	}
	delete g;
}
static int spawn()
{
	objects.push_back(new game_object{int(objects.size())});
	return int(objects.size()) - 1;
}

// CScriptEngine::lua_pcall_failed, lua_error
static int reported, fatal;
static std::string last_error;
static script_error_places places;
static int pcall_failed(lua_State* s)
{
	if (dead_objects::is_error(s, -1))
	{
		reported += places.count(lua_tostring(s, -1)) == 1;
		last_error = lua_tostring(s, -1);
		return 1;
	}
	++fatal;
	last_error = lua_tostring(s, -1) ? lua_tostring(s, -1) : "";
	return 1;
}
static void on_error(lua_State* s) { if (!dead_objects::is_error(s, -1)) ++fatal; }
static int called_not_crash;
static void not_crash(lua_State*) { ++called_not_crash; }

static void* allocate(void*, const void* p, size_t size)
{
	if (size)
		return realloc(const_cast<void*>(p), size);
	free(const_cast<void*>(p));
	return nullptr;
}

// CALifeStorageManager::save: did the script fail?
static bool engine_calls(const char* script, const char* name, const char* argument)
{
	dead_objects::last_call_failed = false;
	luabind::object functions = luabind::get_globals(L)[script];
	luabind::functor<void> f = luabind::object_cast<luabind::functor<void>>(functions[name]);
	f(argument);
	return dead_objects::last_call_failed;
}

static void start()
{
	using namespace luabind;
	luabind::allocator = &allocate;
	L = luaL_newstate();
	luaJIT_gc_udhint(L);
	luaL_openlibs(L);
	open(L);
	set_pcall_callback(&pcall_failed);
	set_error_callback(&on_error);
	set_error_callback_not_crash(&not_crash);
	module(L)[
		class_<script_object>("game_object")
			.def("id", &script_object::id)
			.def("hit", (void (script_object::*)(float)) &script_object::hit)
			.def("hit", (void (script_object::*)(const char*)) &script_object::hit)
			.def("see", &script_object::see)
			.def("see_ref", &script_object::see_ref)
			.def("free_id", &id_of)
			.def("refused", &script_object::refused)
			.property("health", &script_object::health, &script_object::set_health)
			.def_readonly("door_offset", &script_object::door),
		class_<matrix>("matrix").def(constructor<>()),
		class_<box>("box").def(constructor<>()).def(constructor<script_object*>()).def_readwrite("who", &box::who),
		class_<binder, binder_wrapper>("object_binder").def(constructor<script_object*>())
			.def_readonly("object", &binder::object)
			.def("update", &binder::update, &binder_wrapper::update_static),
		def("bind", &bind, adopt<1>()),
		def("object_by_id", &object_by_id), def("id_of", &id_of), def("is_nil", &is_nil), def("destroy", &destroy), def("spawn", &spawn),
		def("engine_calls", &engine_calls)
	];
	lua_register(L, "call_apart", &dead_objects::call_apart);
}

static void run(const char* code)
{
	if (luaL_loadbuffer(L, code, strlen(code), "=script") || lua_pcall(L, 0, 0, 0))
	{
		printf("script failed: %s\n", lua_tostring(L, -1));
		exit(1);
	}
}

template <class R>
static luabind::functor<R> function(const char* name) { return luabind::functor<R>(L, name); }

static void lua_side()
{
	run(R"(
		function fails(f, what)
			local ok, text = pcall(f)
			assert(not ok, what)
			text = tostring(text)
			assert(text:find("removed", 1, true) and text:find("^script:%d+: ") and text:find(what, 1, true), text .. " / " .. what)
		end
		local n = spawn()
		dead = object_by_id(n)
		live = object_by_id(spawn())
		assert(dead:id() == n and dead.health == n)
		mybox = box(dead)
		destroy(n)
		fails(function() local x = dead:id() end, "game_object:id")
		fails(function() local x = dead:free_id() end, "game_object:free_id")
		fails(function() dead:hit(1) end, "game_object:hit")
		fails(function() dead:hit("x") end, "game_object:hit")
		fails(function() local x = dead.health end, "health")
		fails(function() local x = dead.door_offset end, "door_offset")
		fails(function() dead.health = 1 end, "health")
		fails(function() local x = live:see(dead) end, "game_object:see")
		fails(function() local x = live:see_ref(dead) end, "game_object:see_ref")
		fails(function() local x = id_of(dead) end, "id_of")
		fails(function() local x = is_nil(dead) end, "is_nil")
		fails(function() local x = box(dead) end, "box")
		fails(function() mybox.who = dead end, "who")
		fails(function() local x = mybox.who:id() end, "game_object:id")
		assert(is_nil(nil) and live:see(live) and not live:see(nil) and box(live).who:id() == live:id())
		class "my_box" (box)
		function my_box:__init(o) super(o) end
		assert(my_box(live).who:id() == live:id())
		fails(function() my_box(dead) end, "box")
		assert(my_box(live).who:id() == live:id())
		-- what needs no object still works, and the check does not depend on how often the place was run
		local t = {[dead] = 5}
		assert(t[dead] == 5 and dead ~= nil and type(dead) == "userdata" and dead.no_such_name == nil)
		dead.note = 7 assert(dead.note == 7)
		for i = 1, 3000 do assert(not pcall(dead.id, dead)) assert(live:id() ~= nil) end
		local co = coroutine.create(function() dead:id() end)
		local ok, text = coroutine.resume(co)
		assert(not ok and text:find("removed"))
	)");
}

static int calls_left;
static void engine_side()
{
	run(R"(
		function f_bool() dead:id() return true end
		function f_deep() local ok, e = pcall(f_bool) error(e, 0) end
		function f_nested() return live:refused(f_bool) == 2 end
		function f_good() return true end
		function f_other() local x = nil + 1 end
		function f_args(who, other, m, bone, k) assert(who:id() == live:id() and other == nil and bone == 7 and k == 0.5) if m then dead:id() end return bone end
		function f_same() return dead end
		function f_text() return "text" end
		function f_method(self) return self.dead:id() end
		function f_co() return coroutine.wrap(f_bool)() end
		holder = {dead = dead, call = f_method}
	)");
	const int top = lua_gettop(L);
	auto f_bool = function<bool>("f_bool"), f_good = function<bool>("f_good"), f_deep = function<bool>("f_deep"),
	     f_nested = function<bool>("f_nested"), f_other = function<bool>("f_other"), f_co = function<bool>("f_co");
	auto f_void = function<void>("f_bool");
	auto f_args = function<int>("f_args");
	luabind::object live_object = luabind::get_globals(L)["live"];
	script_object* live = luabind::object_cast<script_object*>(live_object);
	matrix hit;
	auto f_int = function<int>("f_bool");
	auto f_float = function<float>("f_bool");
	auto f_text = function<const char*>("f_bool"), f_text_good = function<const char*>("f_text");
	auto f_matrix = function<matrix>("f_bool");
	auto f_object = function<script_object*>("f_bool"), f_same = function<script_object*>("f_same");
	auto f_lua = function<luabind::object>("f_bool");
	fatal = reported = 0;
	places.clear();
	for (int i = 0; i < 2000; ++i)
	{
		const bool b = f_bool();
		CHECK(!b && dead_objects::last_call_failed);
		const bool g = f_good();
		CHECK(g && !dead_objects::last_call_failed);
		CHECK(luabind::answer_or(true, f_bool) && luabind::answer_or(false, f_good));
		// As the hit callbacks call it, and with another type of answer than the script's
		unsigned short bone = 7;
		unsigned count = 9;
		CHECK(luabind::answer_or(count, f_args, live, live ? nullptr : live, (matrix*)nullptr, bone, 0.5f) == 7);
		CHECK(luabind::answer_or(count, f_args, live, live ? nullptr : live, &hit, bone, 0.5f) == 9);
		f_void();
		CHECK(dead_objects::last_call_failed && lua_gettop(L) == top);
		CHECK(int(f_int()) == 0 && float(f_float()) == 0.f);
		const char* text = f_text();
		CHECK(text && !*text);
		text = f_text_good();
		CHECK(!strcmp(text, "text"));
		const matrix m = f_matrix();
		CHECK(m.m[0] == 5 && luabind::answer_or(7, f_int) == 7);
		CHECK((script_object*)f_object() == nullptr && dead_objects::last_call_failed);
		CHECK((script_object*)f_same() == nullptr && !dead_objects::last_call_failed);
		luabind::object o = f_lua();
		CHECK(o.type() == LUA_TNIL);
		// Caught by the script and passed on; failed further inside, and the script went on
		CHECK(!bool(f_deep()) && dead_objects::last_call_failed && !bool(f_co()));
		CHECK(bool(f_nested()) && !dead_objects::last_call_failed);
		luabind::object holder = luabind::get_globals(L)["holder"];
		CHECK(!luabind::call_member<bool>(holder, "call") && dead_objects::last_call_failed);
		luabind::call_member<void>(holder, "call");
		CHECK(!luabind::call_function<bool>(L, "f_bool") && dead_objects::last_call_failed);
		luabind::call_function<void>(L, "f_bool");
		CHECK(lua_gettop(L) == top);
	}
	CHECK(!fatal && reported == 3); // the places in f_bool, f_method and f_args
	CHECK(last_error.find("script:") == 0);
	// Any other error is as fatal as before
	f_other();
	CHECK(fatal == 1 + 0 || fatal == 2);
	CHECK(last_error.find("arithmetic") != std::string::npos && lua_gettop(L) == top);

	// level.add_call: the engine's rule for a condition, with a loop of the game that meets a removed object in one frame only.
	// It has to go on afterwards, and so do the calls behind it
	run("loops = 0 function a_loop() loops = loops + 1 if loops == 2 then return dead:id() == 1 end return false end");
	luabind::functor<bool> loop = luabind::object_cast<luabind::functor<bool>>(luabind::get_globals(L)["a_loop"]);
	int others = 0;
	for (int frame = 0; frame < 5; ++frame)
	{
		dead_objects::last_call_failed = false;
		const bool result = loop();
		const bool is_true = result && !dead_objects::last_call_failed;
		CHECK(!is_true && dead_objects::last_call_failed == (frame == 1));
		others += bool(f_good()) || true;
	}
	CHECK(others == 5);
	run("assert(loops == 5)");
}

static void binders()
{
	run(R"(
		class "my_binder" (object_binder)
		function my_binder:__init(o) super(o) self.count = 0 end
		function my_binder:update(t) self.count = self.count + t return self.object:id() >= 0 end
		n = spawn()
		kept = my_binder(object_by_id(n))
		bind(kept)
	)");
	CHECK(bound->update(3));
	run("assert(kept.count == 3)");
	delete bound; // CScriptBinder::net_Destroy, then the object
	bound = nullptr;
	run(R"(
		destroy(n)
		collectgarbage() collectgarbage()
		assert(kept.count == 3)
		fails(function() local x = kept.object end, "object")
		fails(function() local x = object_binder.update(kept, 1) end, "object_binder:update")
		kept = nil collectgarbage() collectgarbage()
		-- the collector runs __finalize: an error in it goes nowhere
		class "last_words" (box)
		function last_words:__init() super() end
		function last_words:__finalize() spoken = (spoken or 0) + 1 dead:id() end
		for i = 1, 50 do last_words() end
		collectgarbage() collectgarbage()
		assert(spoken and spoken >= 45, tostring(spoken))
	)");
}

int main(int argc, char** argv)
{
	if (argc > 2 && !strcmp(argv[1], "script")) // dead script <file.lua> <its arguments>
	{
		start();
		CHECK(!luaL_loadfile(L, argv[2]));
		for (int i = 3; i < argc; ++i)
			lua_pushstring(L, argv[i]);
		if (lua_pcall(L, argc - 3, 0, 0))
		{
			printf("%s\n", lua_tostring(L, -1));
			return 1;
		}
		CHECK(lua_gettop(L) == 0);
		lua_close(L);
		return 0;
	}
	old_way = argc > 1 && !strcmp(argv[1], "old");
	luabind::userdata_slot::enabled = argc > 2 && atoi(argv[2]);
	if (old_way)
	{
		dead_objects::raise = 0;
		start();
		if (argc > 3)
		{
			run("class 'my_binder' (object_binder) function my_binder:__init(o) super(o) end kept = my_binder(object_by_id(spawn())) bind(kept)");
			delete bound;
			run("local x = kept.object");
		}
		else
			run("dead = object_by_id(spawn()) destroy(0) local x = dead:id()");
		puts("the old way was not noticed");
		return 0;
	}
	for (int state = 0; state < 2; ++state)
	{
		start();
		const int calls = script_object::calls;
		lua_side();
		engine_side();
		binders();
		CHECK(!called_not_crash && script_object::calls > calls);
		// Many objects come and go while the script keeps them all
		run(R"(
			kept = {}
			for i = 1, 20000 do
				local id = spawn()
				kept[i] = object_by_id(id)
				assert(kept[i]:id() == id)
				destroy(id)
				if i > 1 then assert(not pcall(kept[i - 1].id, kept[i - 1])) end
			end
			kept = nil
			collectgarbage()
		)");
		CHECK(graves.size() > 20000);
		lua_close(L);
		L = nullptr;
		graves.clear([](script_object* o) { delete o; });
		for (game_object*& g : objects)
			if (g)
			{
				g->script->luabind_userdata = {};
				CHECK(g->script);
			}
		// Objects that live on into the next state
		std::vector<game_object*> rest;
		objects.swap(rest);
		start();
		for (game_object* g : rest)
			if (g) { delete g->script; delete g; }
		lua_close(L);
		CHECK(script_object::alive == 0);
	}
	printf("dead objects, lua_object_cache %d, %zu bytes each: ok\n", luabind::userdata_slot::enabled, sizeof(script_object));
}
