// Faults found in the review of the shortcuts. Each part failed before its fix.
#include "game.h"
#include <map>

// Never gives memory back and overwrites what Lua frees, so a use of a dead object is certain to be seen
static lua_Alloc real_alloc;
static std::map<char*, size_t> freed;
static void* keep_alloc(void* ud, void* p, size_t osize, size_t nsize)
{
	if (nsize && (!p || nsize > osize || osize - nsize < 16))
	{
		if (!p)
			return real_alloc(ud, nullptr, 0, nsize);
		void* n = real_alloc(ud, nullptr, 0, nsize);
		memcpy(n, p, std::min(osize, nsize));
		memset(p, 0xdd, osize);
		freed[(char*)p] = osize;
		return n;
	}
	if (nsize)
		return p;
	if (p)
	{
		memset(p, 0xdd, osize);
		freed[(char*)p] = osize;
	}
	return nullptr;
}
static int damaged()
{
	int n = 0;
	for (auto& f : freed)
		for (size_t i = 0; i < f.second; ++i)
			if ((unsigned char)f.first[i] != 0xdd) { ++n; break; }
	return n;
}

static int failed;
static void check(bool ok, const char* what, unsigned value = 0)
{
	if (!ok)
		printf("failed: %s (%u)\n", what, value), ++failed;
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	for (int i = 0; i < 3; ++i)
		objects().push_back(new game_object(i));

	// The tables for properties and constants are made in the coroutine that happens to use a class first. A script
	// thread is gone long before the state is closed
	{
		lua_State* L = new_game();
		void* ud;
		real_alloc = lua_getallocf(L, &ud);
		lua_setallocf(L, &keep_alloc, ud);
		run(L, R"lua(
			class "early" (vector)
			function early:__init() super() end
			local ok, err = coroutine.resume(coroutine.create(function()
				local v, o, e = vector(), object_by_id(1), early()
				local x = v.x, o.nothing, e.x, vector.nothing, early.nothing, now().nothing
				o.own = 1
			end))
			assert(ok, err)
			for i = 1, 4 do collectgarbage() end
		)lua");
		lua_close(L);
		check(!damaged(), "a dead coroutine was used at lua_close", damaged());
		printf("coroutine: closed\n");
	}

	// Penalties must not pass from a collected function to the next one at its address
	{
		lua_State* L = new_game();
		unsigned before, after;
		luaJIT_tracestat(L, -1, &before);
		run(L, R"lua(
			o = object_by_id(1)
			for round = 1, 300 do
				local f = loadstring("local o = ... local s = 0 for i = 1, 400 do s = s + o:id() end return s")
				f(o) f = nil
				collectgarbage() collectgarbage()
			end
		)lua");
		luaJIT_tracestat(L, -1, &after);
		check(after == before, "short-lived functions were blacklisted for the sins of others", after - before);
		lua_close(L);
	}
	// __finalize of a script class uses an engine object with a field of its own: both die in the same collection
	{
		lua_State* L = new_game();
		run(L, R"lua(
			class "window"
			function window:__init(o) self.o = o end
			function window:__finalize()
				count = count + 1
				if self.o:id() ~= 1 then wrong = wrong + 1 end
				if self.o.mark ~= nil and self.o.mark ~= "mine" then wrong = wrong + 1 end
				kept[#kept + 1] = self.o
			end
			count, wrong, kept, other = 0, 0, {}, {}
			for i = 1, 200 do
				local before = object_by_id(1)
				if i % 2 == 0 then before.mark = "mine" end
				local w = window(before)
				if i % 2 == 1 then before.mark = "mine" end
			end
			w, before = nil
			local ok, err
			for i = 1, 4 do
				ok, err = pcall(collectgarbage)
				if not ok then print(err) wrong = wrong + 1 end
				-- take the numbers that were given back
				for k = 1, 200 do local o = object_by_id(2) o.mark = "other" other[#other + 1] = o end
			end
			assert(count >= 199, count)
			for i, o in ipairs(kept) do if o.mark ~= nil and o.mark ~= "mine" then wrong = wrong + 1 end end
		)lua");
		lua_getglobal(L, "wrong");
		check(lua_tonumber(L, -1) == 0, "an engine object lost its fields to another one", unsigned(lua_tonumber(L, -1)));
		lua_close(L);
	}
	// Tables, objects and booleans as keys of objects and classes: crashed when the class has properties
	{
		lua_State* L = new_game();
		run(L, R"lua(
			class "keyed" (vector)
			function keyed:__init() super() end
			local t = {}
			for round = 1, 3 do
				for _, o in ipairs{vector(), keyed(), object_by_id(1)} do
					for _, k in ipairs{t, true, o, vector} do
						assert(o[k] == nil) o[k] = round assert(o[k] == round) o[k] = nil assert(o[k] == nil)
						assert(vector[k] == nil and keyed[k] == nil)
					end
				end
			end
		)lua");
		lua_close(L);
	}
	printf(failed ? "review: %d failed\n" : "review: ok\n", failed);
	return failed != 0;
}
