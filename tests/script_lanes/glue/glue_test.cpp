// script_workers_lanes.cpp itself, compiled against stand-ins for the engine (pch_script.h here): the
// route of CVisualMemoryManager::get_visible_value with lua_lanes 0, 1 and 2, the phase functions on
// several threads, the flush in front of script calls, level change, script reload, errors of the
// scripts' side. Every run must give the numbers and the tables of the run without lanes.
#include "pch_script.h"
#include "script_workers_lanes.h"
#include <luabind/detail/pcall.hpp>
#include <fstream>
#include <sstream>
#include <thread>

// ---- what the engine would define ----
std::vector<std::string> engine_log;
CRenderDevice Device;
namespace CPU { processor ID = {8}; }
files_stub FS;
static ai_stub the_ai;
ai_stub& ai() { return the_ai; }
namespace ai_compare { int enabled = 0; int added = 0; }
namespace luabind { namespace detail { pcall_before_fun pcall_before = nullptr; } }
static std::atomic<int> arena_depth(0);
extern "C" void XR_WORKER_THREAD(int on) { arena_depth.fetch_add(on ? 1 : -1); }
extern "C" int XR_WORKER_ARENA_KB(int* used_kb) { if (used_kb) *used_kb = 1; return 65536; }

static int failures = 0;
#define CHECK(condition) \
	do { if (!(condition)) { ++failures; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); } } while (0)

// ---- the world ----
class CStalker : public CCustomMonster, public CInventoryOwner
{
};

static const u32 objects = 30;
static CCustomMonster* monsters[objects + 1];
static CTorch torches[objects + 1];
static u32 world_frame = 0;

static u32 mix(u32 a, u32 b, u32 c)
{
	u32 h = a * 2654435761u ^ (b + 0x9e3779b9u) * 2246822519u ^ (c + 77u) * 3266489917u;
	h ^= h >> 15;
	h *= 2654435761u;
	h ^= h >> 13;
	return h;
}

bool CVisualMemoryManager::visible_now(const CGameObject* object) const
{
	return mix(owner->ID(), object->ID(), world_frame / 3) % 3 != 0;
}

u32 CMemoryManager::memory_time(const CObject* object) const
{
	return world_frame * 16 + 5000 - mix(m_visual.owner->ID(), object->ID(), 5) % 4000;
}

static void set_world(u32 frame)
{
	world_frame = frame;
	Device.dwTimeGlobal = frame * 16 + 5000;
	for (u32 id = 1; id <= objects; ++id)
	{
		CCustomMonster* m = monsters[id];
		m->alive = mix(id, frame / 4, 9) % 9 != 0;
		m->has_light = id % 7 != 0;
		m->light.luminocity = float(mix(id, frame, 3) % 100) / 100.f;
		torches[id].m_enabled = mix(id, frame / 2, 4) % 2 == 0;
	}
}

static void make_world()
{
	for (u32 id = 1; id <= objects; ++id)
	{
		CCustomMonster* m;
		if (id % 3)
		{
			CStalker* stalker = new CStalker();
			stalker->m_inventory.torch = (id % 2) ? &torches[id] : nullptr;
			m = stalker;
		}
		else
			m = new CCustomMonster();
		m->id = u16(id);
		m->position = Fvector{float(id), 0.f, 0.f};
		m->m_memory.m_visual.owner = m;
		monsters[id] = m;
	}
}

// ---- the game's Lua state ----
static lua_State* game = nullptr;

static CCustomMonster* monster_at(lua_State* L, int index) { return monsters[u32(lua_tonumber(L, index))]; }
static int e_alive(lua_State* L) { lua_pushboolean(L, monster_at(L, 1)->g_Alive()); return 1; }
static int e_see(lua_State* L) { lua_pushboolean(L, monster_at(L, 1)->memory().visual().visible_now(monster_at(L, 2))); return 1; }
static int e_memory_time(lua_State* L) { lua_pushnumber(L, monster_at(L, 1)->memory().memory_time(monster_at(L, 2))); return 1; }
static int e_threshold(lua_State* L) { lua_pushnumber(L, monster_at(L, 1)->memory().visual().visibility_threshold()); return 1; }
static int e_luminocity(lua_State* L)
{
	CCustomMonster* m = monster_at(L, 1);
	lua_pushnumber(L, m->renderable_ROS() ? m->renderable_ROS()->get_luminocity() : 0.f);
	return 1;
}
static int e_torch(lua_State* L)
{
	CStalker* stalker = dynamic_cast<CStalker*>(monster_at(L, 1));
	lua_pushboolean(L, stalker && stalker->m_inventory.torch && stalker->m_inventory.torch->enabled());
	return 1;
}
static int e_time(lua_State* L) { lua_pushnumber(L, Device.dwTimeGlobal); return 1; }

// A call of a script function as luabind makes it
static void script_call(const char* name, int arguments, int results)
{
	if (luabind::detail::pcall_before)
		luabind::detail::pcall_before(game);
	lua_getglobal(game, name);
	lua_insert(game, -arguments - 1);
	if (lua_pcall(game, arguments, results, 0))
	{
		std::printf("script error: %s\n", lua_tostring(game, -1));
		++failures;
		lua_pop(game, 1);
		for (int i = 0; i < results; ++i)
			lua_pushnil(game);
	}
}

static std::string scripts_text;

static void new_game_state()
{
	using namespace script_workers::lanes;
	if (game)
	{
		before_script_reload();
		lua_close(game);
	}
	game = luaL_newstate();
	luaL_openlibs(game);
	the_ai.engine.state = game;
	on_script_reload();
	static const luaL_Reg engine[] = {
		{"e_alive", e_alive}, {"e_see", e_see}, {"e_memory_time", e_memory_time}, {"e_threshold", e_threshold},
		{"e_luminocity", e_luminocity}, {"e_torch", e_torch}, {"e_time", e_time}, {nullptr, nullptr}
	};
	for (const luaL_Reg* f = engine; f->name; ++f)
		lua_register(game, f->name, f->func);
	register_script_table(game);
	if (luaL_loadbuffer(game, scripts_text.data(), scripts_text.size(), "@glue_scripts.lua") || lua_pcall(game, 0, 0, 0))
	{
		std::printf("%s\n", lua_tostring(game, -1));
		++failures;
	}
	lua_pushnumber(game, objects);
	script_call("setup", 1, 0);
}

struct question
{
	u32 o, t;
	float a, b;
};

static void questions_of(u32 frame, std::vector<question>& list, std::vector<size_t>& row_start)
{
	list.clear();
	row_start.clear();
	for (u32 o = 1; o <= objects; ++o)
	{
		if (mix(o, frame, 1) % 4 == 0)
			continue;
		row_start.push_back(list.size());
		const u32 count = 1 + mix(o, frame, 2) % 7;
		for (u32 i = 0; i < count; ++i)
		{
			question q;
			q.o = o;
			q.t = 1 + mix(o, frame, 10 + i) % objects;
			q.a = float(mix(o, q.t, frame) % 1000) / 7.f;
			q.b = float(mix(q.t, o, frame + 1) % 1000) / 13.f;
			list.push_back(q);
		}
	}
	row_start.push_back(list.size());
}

static float ask_script(const question& q)
{
	lua_pushnumber(game, q.o);
	lua_pushnumber(game, q.t);
	lua_pushnumber(game, q.a);
	lua_pushnumber(game, q.b);
	script_call("original", 4, 1);
	const float value = float(lua_tonumber(game, -1));
	lua_pop(game, 1);
	return value;
}

struct outcome
{
	std::vector<float> values;
	std::string state;
	u64 from_lanes;
};

static const u32 frames = 60;

// threads 0: the game thread asks where the script would be called. Otherwise: the questions of a frame
// are asked by that many threads first and committed in the old order.
static outcome run(int setting, int threads, int unload_at = -1, bool reload_at_half = false)
{
	using namespace script_workers::lanes;
	new_game_state();
	script_workers::lanes::setting = setting;
	outcome out;
	out.from_lanes = 0;
	std::string states;
	std::vector<question> list;
	std::vector<size_t> row_start;
	for (u32 frame = 0; frame < frames; ++frame)
	{
		set_world(frame);
		if (int(frame) == unload_at)
			on_level_unload();
		if (reload_at_half && frame == frames / 2)
		{
			// The scripts are loaded again in the middle of the game; their tables are kept by the test
			script_call("state", 0, 1);
			lua_pop(game, 1);
		}
		lua_pushnumber(game, frame);
		script_call("new_frame", 1, 0);
		// Other scripts change what the function reads. Between the engine's questions of one frame
		// they would count for the lanes from the next frame on, which is not what this test is about.
		for (u32 i = 0; i < 3; ++i)
			if (mix(i, frame, 6) % 3 == 0)
			{
				lua_pushnumber(game, 1 + mix(i, frame, 7) % objects);
				script_call(mix(i, frame, 8) % 2 ? "mark" : "forget_seen", 1, 0);
			}
		on_frame_moved();
		questions_of(frame, list, row_start);

		std::vector<script_lanes::answer> answers(list.size());
		if (threads)
		{
			std::atomic<size_t> next(0);
			const auto work = [&]() {
				script_lanes::job row;
				for (;;)
				{
					const size_t index = next.fetch_add(1);
					if (index + 1 >= row_start.size())
						return;
					row.writes.clear();
					// After a question without an answer the row goes on: commit() has to refuse what follows
					for (size_t i = row_start[index]; i < row_start[index + 1]; ++i)
					{
						const question& q = list[i];
						visible_ask(monsters[q.o], monsters[q.t], q.a, q.b, 0, 0, 0, 0, 0, 0, answers[i], &row);
					}
				}
			};
			std::vector<std::thread> pool;
			for (int t = 1; t < threads; ++t)
				pool.emplace_back(work);
			work();
			for (std::thread& t : pool)
				t.join();
		}

		for (size_t i = 0; i < list.size(); ++i)
		{
			const question& q = list[i];
			float value = 0.f;
			if (threads)
			{
				if (commit(answers[i], value))
					++out.from_lanes;
				else
					value = ask_script(q);
			}
			else
			{
				const int route = visible_answer(monsters[q.o], monsters[q.t], q.a, q.b, 0, 0, 0, 0, 0, 0, value);
				if (route == 1)
					++out.from_lanes;
				else
				{
					value = ask_script(q);
					if (route == 2)
						visible_compare(monsters[q.o], monsters[q.t], value);
				}
			}
			out.values.push_back(value);
			// Other scripts run between the engine's questions: what lanes wrote must be in the tables by then
			if (mix(u32(i), frame, 16) % 5 == 0)
			{
				script_call("state", 0, 1);
				states.append(lua_tostring(game, -1));
				lua_pop(game, 1);
			}
		}
	}
	script_call("state", 0, 1);
	out.state = states + lua_tostring(game, -1);
	lua_pop(game, 1);
	return out;
}

static bool same(const outcome& a, const outcome& b)
{
	return a.values.size() == b.values.size() && !std::memcmp(a.values.data(), b.values.data(), a.values.size() * sizeof(float)) &&
		a.state == b.state;
}

static std::string last_log(const char* part)
{
	for (size_t i = engine_log.size(); i-- > 0;)
		if (engine_log[i].find(part) != std::string::npos)
			return engine_log[i];
	return "";
}

static std::string read_file(const std::string& path)
{
	std::ifstream file(path.c_str(), std::ios::binary);
	std::stringstream text;
	text << file.rdbuf();
	return text.str();
}

int main(int argc, char** argv)
{
	using namespace script_workers::lanes;
	const std::string folder = argc > 1 ? argv[1] : ".";
	scripts_text = read_file(folder + "/glue_scripts.lua");
	FS.files["scripts_lanes\\visible.lua"] = read_file(folder + "/glue_visible.lua");
	FS.files["scripts_lanes\\below\\not_a_lane.lua"] = "error('a file of a folder below was loaded')";
	FS.files["scripts_lanes\\broken.lua"] = "this is not lua";
	CHECK(!scripts_text.empty() && !FS.files["scripts_lanes\\visible.lua"].empty());
	make_world();

	const outcome off = run(0, 0);
	CHECK(off.from_lanes == 0);

	const outcome on = run(1, 0);
	CHECK(same(on, off));
	CHECK(on.from_lanes * 10 > on.values.size() * 6);
	std::printf("  lua_lanes 1, game thread: %llu of %zu questions answered by a lane, numbers and tables as without lanes: %s\n",
	            (unsigned long long)on.from_lanes, on.values.size(), same(on, off) ? "yes" : "NO");
	CHECK(!last_log("broken.lua not used").empty());
	CHECK(last_log("below").empty());

	const outcome compared = run(2, 0);
	CHECK(same(compared, off));
	CHECK(compared.from_lanes == 0);
	dump();
	const std::string line = last_log("lua_lanes 2: compared");
	std::printf("  lua_lanes 2: numbers and tables as without lanes: %s;%s\n", same(compared, off) ? "yes" : "NO", line.c_str() + 1);
	CHECK(line.find("different 0 ") != std::string::npos);
	CHECK(line.find("compared 0,") == std::string::npos);

	static const int counts[] = {1, 2, 3, 4, 6, 8};
	u64 first = 0;
	for (int count : counts)
	{
		const outcome phase = run(1, count);
		CHECK(same(phase, off));
		if (count == 1)
			first = phase.from_lanes;
		CHECK(phase.from_lanes == first);
		std::printf("  lua_lanes 1, phases on %d thread%s: %llu answered by a lane, as without lanes: %s\n", count, count > 1 ? "s" : "",
		            (unsigned long long)phase.from_lanes, same(phase, off) ? "yes" : "NO");
	}

	// A level change in the middle: everything is published again
	const outcome unloaded = run(1, 0, 20);
	CHECK(same(unloaded, off));
	CHECK(unloaded.from_lanes > 0);

	// Switched off and on while the game runs
	{
		new_game_state();
		setting = 1;
		set_world(0);
		on_frame_moved();
		float value;
		visible_answer(monsters[1], monsters[2], 1, 2, 0, 0, 0, 0, 0, 0, value);
		on_frame_moved();
		const int with_facts = visible_answer(monsters[1], monsters[2], 1, 2, 0, 0, 0, 0, 0, 0, value);
		CHECK(with_facts == 1);
		setting = 0;
		on_frame_moved();
		CHECK(visible_answer(monsters[1], monsters[2], 1, 2, 0, 0, 0, 0, 0, 0, value) == 0);
		CHECK(!luabind::detail::pcall_before);
		setting = 1;
		on_frame_moved();
		CHECK(visible_answer(monsters[1], monsters[2], 1, 2, 0, 0, 0, 0, 0, 0, value) == 1);
	}

	// luabind also serves the renderer's shader scripts, which have a Lua state of their own. A shader made while lane
	// answers wait for the game's scripts must neither take them nor end the lanes
	{
		new_game_state();
		setting = 1;
		set_world(0);
		on_frame_moved();
		float value;
		visible_answer(monsters[1], monsters[2], 1, 2, 0, 0, 0, 0, 0, 0, value);
		on_frame_moved();
		int answered = 0;
		u32 last = 0;
		for (u32 t = 2; t <= objects && !luabind::detail::pcall_before; ++t) // until one of them has written something
		{
			answered += visible_answer(monsters[1], monsters[t], 1, 2, 0, 0, 0, 0, 0, 0, value) == 1;
			last = t;
		}
		CHECK(answered > 0);
		CHECK(luabind::detail::pcall_before);
		const size_t lines = engine_log.size();
		lua_State* const shaders = luaL_newstate();
		if (luabind::detail::pcall_before)
			luabind::detail::pcall_before(shaders);
		CHECK(lua_gettop(shaders) == 0);
		CHECK(luabind::detail::pcall_before); // still waiting for the game's scripts
		lua_close(shaders);
		CHECK(engine_log.size() == lines);
		// a coroutine of the game's scripts is the game's state
		lua_State* const thread = lua_newthread(game);
		if (luabind::detail::pcall_before)
			luabind::detail::pcall_before(thread);
		CHECK(!luabind::detail::pcall_before);
		lua_pop(game, 1);
		CHECK(visible_answer(monsters[1], monsters[last], 1, 2, 0, 0, 0, 0, 0, 0, value) == 1);
	}

	// The scripts' side raises an error: lanes are off, the game goes on with the scripts
	{
		new_game_state();
		setting = 1;
		set_world(0);
		on_frame_moved();
		lua_pushboolean(game, 1);
		lua_setglobal(game, "break_sync");
		on_frame_moved();
		float value;
		CHECK(visible_answer(monsters[1], monsters[2], 1, 2, 0, 0, 0, 0, 0, 0, value) == 0);
		CHECK(!last_log("lua_lanes.on_sync raised an error").empty());

		new_game_state(); // scripts loaded again: lanes may work again
		setting = 1;
		set_world(0);
		on_frame_moved();
		visible_answer(monsters[1], monsters[2], 1, 2, 0, 0, 0, 0, 0, 0, value);
		on_frame_moved();
		lua_pushboolean(game, 1);
		lua_setglobal(game, "break_write");
		int answered = 0;
		for (u32 t = 2; t <= objects; ++t)
			answered += visible_answer(monsters[1], monsters[t], 1, 2, 0, 0, 0, 0, 0, 0, value) == 1;
		CHECK(answered > 0);
		script_call("state", 0, 1); // the flush in front of it fails
		lua_pop(game, 1);
		CHECK(!last_log("lua_lanes.on_write raised an error").empty());
		CHECK(visible_answer(monsters[1], monsters[2], 1, 2, 0, 0, 0, 0, 0, 0, value) == 0);
	}

	shutdown();
	lua_close(game);
	CHECK(arena_depth.load() == 0);
	if (failures)
	{
		std::printf("script lanes, engine side: %d FAILED\n", failures);
		for (const std::string& text : engine_log)
			std::printf("    %s\n", text.c_str());
		return 1;
	}
	std::printf("script lanes, engine side: ok\n");
	return 0;
}
