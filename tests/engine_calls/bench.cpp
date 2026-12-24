// Speed of two script functions of the kind that runs most in fights, with lua_trace_engine_calls 0 and 1. ns per
// question, through luabind as in the game. hot: caches warm. cold: that much other memory touched between two questions,
// as the engine does. Usage: bench (some ten seconds, best with nothing else running)
#include "engine.h"
#include <chrono>
#include <random>

struct alignas(64) npc
{
	luabind::userdata_slot luabind_userdata;
	int id_, clsid_; bool alive_; float light_, threshold_;
	char pad[1900]; // engine objects are large and far apart
	int id() const { return id_; }
	int clsid() const { return clsid_; }
	bool alive() const { return alive_; }
	float get_luminocity() const { return light_; }
	float visibility_threshold() const { return threshold_; }
	bool see(const npc* o) const { return (id_ * 31 + o->id_) % 4 != 0; }
	int memory_time(const npc& o) const { return id_ + o.id_; }
};
static unsigned engine_time() { return 123456; }

namespace answers
{
	using namespace script_trace_calls;
	static const npc* live(const npc* o) { return o && !o->luabind_userdata.dead() ? o : nullptr; }
	static number id(const npc* o) { if (!live(o)) return no_answer(); return o->id(); }
	static number clsid(const npc* o) { if (!live(o)) return no_answer(); return o->clsid(); }
	static yes_no alive(const npc* o) { if (!live(o)) return no_answer(); return o->alive(); }
	static number light(const npc* o) { if (!live(o)) return no_answer(); return o->get_luminocity(); }
	static number threshold(const npc* o) { if (!live(o)) return no_answer(); return o->visibility_threshold(); }
	static yes_no see(const npc* o, const npc* w) { if (!live(o) || !live(w)) return no_answer(); return o->see(w); }
	static number memory_time(const npc* o, const npc* w) { if (!live(o) || !live(w)) return no_answer(); return o->memory_time(*w); }
	static number time() { return engine_time(); }
}

static const char* script = R"lua(
local script = setmetatable({}, {__index = _G})
setfenv(1, script)
db = { storage = {}, actor = false }
time_global = time_global_engine
function clamp(v, a, b) return v < a and a or v > b and b or v end
IsStalker = function(o, c) return c < 40 end
IsMonster = function(o, c) return c >= 40 end
strappable = {}
local R, tg0 = {}, -1
for i = 1, 400 do db.storage[i] = { active_scheme = i % 5 == 0 and "guard" or "walker", active_section = "x", object = true } end
function row(obj, id, tg)
	local r = R[id]
	if r and r.t == tg then return r end
	if not r then
		local cls = obj:clsid()
		r = { id = id, stalker = IsStalker(obj, cls), monster = IsMonster(obj, cls) }
		R[id] = r
	end
	r.t = tg
	return r
end
-- gamma_perf_vision.script:62, the visible value (one NPC, one object in its view)
local vision_memory, marked, actor_marked, pewpewmult, get_camo_k, jacketmult, is_r1 = {}, {}, 0, 1.2, 3, 1, false
local night, michiko, lights, light_inc, underground, k_memory, k_distance, k_velocity, k_weight, k_luminocity = true, false, 0.2, 0.05, false, 1, 1, 1, 1, 1
local wei, crouch, player_id, divisor, night_factor = 20, 1, 0, 2.35, 4
function visible(npc, who, time_delta, time_quant, luminocity, velocity_factor, velocity, distance, object_distance, always)
	local tg = time_global()
	if tg ~= tg0 then tg0 = tg end
	distance = distance <= 0 and 0.00001 or distance
	local id, who_id = npc:id(), who:id()
	local rn, rw = row(npc, id, tg), row(who, who_id, tg)
	if is_r1 then
		luminocity = luminocity <= 0 and 0.0001 or luminocity
	else
		local who_lum = who:get_luminocity()
		luminocity = (who_lum + who_lum^0.5 + lights) / divisor
		if night then
			luminocity = michiko and clamp(((luminocity * 7)^3), 0.01, 0.99) or clamp((luminocity * night_factor)^1.6, 0.01, 0.99)
		end
	end
	luminocity = luminocity + light_inc
	if underground then luminocity = luminocity + 0.35 end
	local camo = 1
	if get_camo_k > 0 and velocity == 0 and object_distance >= 30 then
		camo = clamp(get_camo_k / 20 * (1 - object_distance * 0.01), 0.02, 1.0)
	end
	local odw = 1.1 - 0.02 * object_distance
	local obj_dist_w = odw > 0.01 and odw or 0.01
	local danger, scheme, memory = 1, 1, 0
	if npc:alive() then
		if rn.stalker then danger = time_quant * 2
		elseif rn.monster then danger = 0.003 / time_quant end
		local st = db.storage[id]
		if st and (st.active_scheme == "guard" or st.active_scheme == "sniper") then scheme = 0.5 end
		if (rw.stalker or rw.monster) and who:alive() then
			local seen = vision_memory[id]
			seen = seen and seen[who_id]
			if npc:see(who) then
				if not seen then vision_memory[id] = { [who_id] = true } end
			elseif seen then
				local mem_time = (tg - npc:memory_time(who)) * 0.001
				local mem_time_factor = 7.5 * (1 / mem_time)^2
				memory = k_memory * mem_time_factor * npc:visibility_threshold()
			end
			actor_marked = marked[id] and 50000 or 0
		end
	end
	memory = (memory > 0.01) and memory or 0
	local eq_dist = ((distance - object_distance / 1.15) / distance) * k_distance
	local lum_dist = (distance - object_distance / 1.35) / distance
	local Velocity = (1 + velocity_factor * velocity) * k_velocity
	local wnj = wei * jacketmult * obj_dist_w * k_weight
	local weight = wnj > 1 and wnj or 1
	local Luminocity = (33 * luminocity * lum_dist + pewpewmult) * k_luminocity
	return Luminocity * Velocity * eq_dist * weight * crouch * danger * camo * scheme + memory + actor_marked
end
-- the smallest kind of check
function section_active(npc)
	local st = db.storage[npc:id()]
	return st and st.active_section ~= nil or false
end
return visible, section_active
)lua";

using timer = std::chrono::steady_clock;
static std::vector<char> other(64 << 20, 1);
static volatile int sink;
static void touch(size_t kb)
{
	static size_t at = 0;
	int s = 0;
	for (size_t i = 0; i < kb * 16; ++i) { at = (at * 5 + 0x9E3779B1u) & (other.size() - 1); s += other[at & ~size_t(63)]++; }
	sink = s;
}

int main()
{
	using namespace luabind;
	std::mt19937 random(5);
	std::vector<npc*> npcs;
	for (int i = 1; i <= 200; ++i)
	{
		npc* const n = new npc;
		n->id_ = i; n->clsid_ = random() % 38; n->alive_ = true; n->light_ = .3f + (random() % 100) * .003f; n->threshold_ = 1.f + random() % 5;
		npcs.push_back(n);
		new char[random() % 60000];
	}
	printf("%-44s %8s %9s %9s\n", "ns per question", "hot", "cold 64K", "cold 512K");
	std::vector<double> first;
	size_t different = 0;
	for (int mode = 0; mode < 2; ++mode)
	{
		luabind::allocator = &test_allocator;
		lua_State* L = luaL_newstate();
		luaJIT_gc_udhint(L);
		luaL_openlibs(L);
		open(L);
		module(L)[
			class_<npc>("npc").def("id", &npc::id).def("clsid", &npc::clsid).def("alive", &npc::alive).def("get_luminocity", &npc::get_luminocity)
				.def("visibility_threshold", &npc::visibility_threshold).def("see", &npc::see).def("memory_time", &npc::memory_time),
			def("time_global_engine", &engine_time)
		];
		using namespace script_trace_calls;
		script_trace_calls::table& t = trace_calls;
		t.opened(L, [](const char* name, const char* message) { printf("%s %s\n", name, message); });
		t.in_class<npc>();
		t.add(method<&answers::id>("id")); t.add(method<&answers::clsid>("clsid")); t.add(method<&answers::alive>("alive"));
		t.add(method<&answers::light>("get_luminocity")); t.add(method<&answers::threshold>("visibility_threshold"));
		t.add(method<&answers::see>("see")); t.add(method<&answers::memory_time>("memory_time")); t.add(script_trace_calls::function<&answers::time>("time_global_engine"));
		t.apply(mode);
		if (luaL_loadstring(L, script) || lua_pcall(L, 0, 2, 0)) return printf("%s\n", lua_tostring(L, -1)), 1;
		const int functions = lua_gettop(L) - 1;
		const auto ask = [&](int f, int i, bool keep)
		{
			npc *const a = npcs[i * 7919u % 200], *const b = npcs[i * 104729u % 200];
			lua_pushvalue(L, functions + f);
			object(L, a).pushvalue();
			if (f == 0)
			{
				object(L, b).pushvalue();
				for (double v : {0.1, 0.03, 0.4, 0.5, double(i & 3), 90., double(10 + (i & 63)), 5.}) lua_pushnumber(L, v);
			}
			if (lua_pcall(L, f == 0 ? 10 : 1, 1, 0)) printf("%s\n", lua_tostring(L, -1)), exit(1);
			const double v = f == 0 ? lua_tonumber(L, -1) : lua_toboolean(L, -1);
			lua_pop(L, 1);
			static size_t n = 0;
			if (keep && mode == 0) first.push_back(v), n = 0;
			else if (keep) different += memcmp(&first[n++], &v, sizeof(v)) != 0;
		};
		for (int f = 0; f < 2; ++f)
			for (int i = 0; i < 40000; ++i) npcs[i % 200]->alive_ = i % 16 != 3, npcs[(i + 3) % 200]->light_ = .3f + (i % 97) * .004f, ask(f, i, true);
		for (npc* n : npcs) n->alive_ = true;
		for (int f = 0; f < 2; ++f)
		{
			double result[3];
			int k = 0;
			for (size_t kb : {0, 64, 512})
			{
				std::vector<double> times;
				const int n = kb ? 1500 : 20000;
				for (int part = 0; part < (kb ? 9 : 25); ++part)
				{
					double ns = 0;
					const auto start = timer::now();
					for (int i = 0; i < n; ++i)
					{
						if (kb) touch(kb);
						const auto before = kb ? timer::now() : start;
						ask(f, i + part * 37, false);
						if (kb) ns += std::chrono::duration<double, std::nano>(timer::now() - before).count();
					}
					if (!kb) ns = std::chrono::duration<double, std::nano>(timer::now() - start).count();
					times.push_back(ns / n);
				}
				std::sort(times.begin(), times.end());
				result[k++] = times[times.size() / 4];
			}
			char what[80];
			snprintf(what, sizeof(what), "%s, lua_trace_engine_calls %d", f ? "smallest check" : "visible value", mode);
			printf("%-44s %8.0f %9.0f %9.0f\n", what, result[0], result[1], result[2]);
		}
		lua_close(L);
	}
	printf("80000 answers, different: %zu\n", different);
	return different != 0;
}
