// Nanoseconds per call when many objects of script classes are asked in turn, as the engine asks the NPCs' evaluators:
// each object is used once a frame, so what it costs is mostly how many different places in memory a call looks at.
// crowd [frames]. The switch, if the tree has it, is flipped every frame, so both states see the same memory.
#include "game.h"
#include <algorithm>
#include <chrono>

static const int npcs = 155, kinds = 60;
using clock_type = std::chrono::steady_clock;

static std::vector<char> other(48 << 20, 1);
static volatile int sink;
static void evict()
{
	int s = 0;
	for (size_t i = 0; i < other.size(); i += 64)
		s += other[i]++;
	sink = s;
}

int main(int argc, char** argv)
{
	const int frames = argc > 1 ? atoi(argv[1]) : 400;
	for (int i = 0; i < npcs; ++i)
		objects().push_back(new game_object(i));
	lua_State* L = new_game();
	run(L, R"lua(
		classes = {}
		for k = 1, 60 do
			local name = "eva_" .. k
			class (name) (property_evaluator)
			local c = _G[name]
			c.__init = function(self, st) super() self.st = st self.a = st end
			c.other = function(self) return true end
			if k % 3 == 0 then c.evaluate = function(self) return self.st.active == true end
			elseif k % 3 == 1 then c.evaluate = function(self) return self:other() and self.a.active end
			else c.evaluate = function(self) return self.object:id() > 3 end end
			classes[k] = c
		end
		filler = {}
		function make(n)
			local st, p = {active = true, x = {}}, planner()
			for k = 1, 60 do
				local e = classes[k](st)
				e:setup(object_by_id(n))
				p:add_evaluator(k, e)
				filler[#filler + 1] = {n, k, tostring(n * k) .. "_filler"}
			end
			filler[#filler + 1] = p
			return p
		end
		jit.off()
	)lua");
	std::vector<planner*> all;
	for (int n = 0; n < npcs; ++n)
	{
		luabind::object p = luabind::call_function<luabind::object>(L, "make", n);
		all.push_back(luabind::object_cast<planner*>(p));
	}
	lua_gc(L, LUA_GCCOLLECT, 0);
	lua_gc(L, LUA_GCSTOP, 0);
	std::vector<double> t[2][3];
	for (int f = 0; f < frames; ++f)
	{
		const int on = f & 1;
#ifdef NEAR_TABLES
		luabind::detail::near_tables = on;
#endif
		evict();
		for (int kind = 0; kind < 3; ++kind)
		{
			int yes = 0;
			const auto at = clock_type::now();
			for (planner* p : all)
				for (int k = kind; k < kinds; k += 3)
					yes += p->list[k]->evaluate();
			t[on][kind].push_back(std::chrono::duration<double, std::nano>(clock_type::now() - at).count() / (npcs * kinds / 3));
			sink = yes;
		}
		if (f % 50 == 49)
			lua_gc(L, LUA_GCCOLLECT, 0), lua_gc(L, LUA_GCSTOP, 0);
	}
	const char* names[3] = {"own field, method of the class", "property that returns an object", "own field"};
	for (int kind = 0; kind < 3; ++kind)
	{
		for (auto& s : t)
			std::sort(s[kind].begin(), s[kind].end());
		printf("%-34s off %7.1f  on %7.1f\n", names[kind], t[0][kind][frames / 4], t[1][kind][frames / 4]);
	}
}
