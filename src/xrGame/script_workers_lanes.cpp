#include "pch_script.h"
#include "script_workers_lanes.h"
#include "script_workers_lanes_api.h"
#include "ai_compare.h"
#include "ai_space.h"
#include "script_engine.h"
#include "GameObject.h"
#include "Entity.h"
#include "CustomMonster.h"
#include "memory_manager.h"
#include "visual_memory_manager.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "attachable_item.h"
#include "../xrEngine/device.h"
#include "../xrEngine/Render.h"
#include "../xrCore/FS.h"
#include "../xrCore/LocatorAPI.h"
#include <luabind/detail/pcall.hpp>

extern "C" void XR_WORKER_THREAD(int on);
extern "C" int XR_WORKER_ARENA_KB(int* used_kb);

namespace script_workers
{
	namespace lanes
	{
		int setting = 0;

		// Never destroyed: the keeper thread may still be in it while the game's static objects go at exit
		static script_lanes::lanes& lane_set = *new script_lanes::lanes();
		static script_lanes::script_side side;
		static bool loaded = false; // lane files are in the states
		static bool failed = false; // could not start, or the scripts' side raised an error: off until the scripts are loaded again
		static int visible_kind = -1;
		static std::atomic<bool> closing(false);

		// lua_lanes 2
		struct comparison
		{
			script_lanes::answer answer;
			bool has;
			u32 observer, target;
		};
		static comparison compared;
		static u64 compare_count = 0, compare_different = 0, compare_without = 0;
		static float compare_worst = 0.f;

		static void log_line(const char* text)
		{
			if (!closing.load(std::memory_order_relaxed))
				Msg("%s", text);
		}

		// The lanes' memory is in the worker arena, not in the game's 512 MB
		static void arena(int enter)
		{
			XR_WORKER_THREAD(enter);
		}

		// ---- what a lane function may ask the engine ----
		// Each mirrors the engine function the original script calls, without its log lines.
		// Called on the asker's thread: in a phase on several threads each must be a pure read.

		struct pair_objects
		{
			const CCustomMonster* observer;
			const CGameObject* target;
		};

		static const pair_objects* objects(lua_State* L)
		{
			const script_lanes::call* c = script_lanes::current_call(L);
			return c ? static_cast<const pair_objects*>(c->user) : nullptr;
		}

		// alive(0) observer, alive(1) target: game_object:alive()
		static int accessor_alive(lua_State* L)
		{
			const pair_objects* o = objects(L);
			bool result = false;
			if (o)
			{
				if (lua_tointeger(L, 1) == 0)
					result = !!o->observer->g_Alive();
				else
				{
					const CEntity* entity = smart_cast<const CEntity*>(o->target);
					result = entity && entity->g_Alive();
				}
			}
			lua_pushboolean(L, result);
			return 1;
		}

		// see(): observer:see(target) of a living observer
		static int accessor_see(lua_State* L)
		{
			const pair_objects* o = objects(L);
			// a dead observer: false, as CScriptGameObject::CheckObjectVisibility answers (which also logs)
			lua_pushboolean(L, o && o->observer->g_Alive() && o->observer->memory().visual().visible_now(o->target));
			return 1;
		}

		// memory_time(): observer:memory_time(target)
		static int accessor_memory_time(lua_State* L)
		{
			const pair_objects* o = objects(L);
			lua_pushnumber(L, o ? lua_Number(o->observer->memory().memory_time(o->target)) : 0.0);
			return 1;
		}

		// threshold(): observer:visibility_threshold()
		static int accessor_threshold(lua_State* L)
		{
			const pair_objects* o = objects(L);
			lua_pushnumber(L, o ? lua_Number(o->observer->memory().visual().visibility_threshold()) : 0.0);
			return 1;
		}

		// luminocity(): target:get_luminocity(). Makes the object's light record when it has none yet,
		// as the script's call does: not for a phase on several threads without a look at that.
		static int accessor_luminocity(lua_State* L)
		{
			const pair_objects* o = objects(L);
			float result = 0.f;
			if (o)
			{
				CGameObject* target = const_cast<CGameObject*>(o->target);
				if (target->renderable_ROS())
					result = target->renderable_ROS()->get_luminocity();
			}
			lua_pushnumber(L, lua_Number(result));
			return 1;
		}

		// torch(): local t = observer:object("device_torch") return t and t:attachable_item_enabled()
		static int accessor_torch(lua_State* L)
		{
			const pair_objects* o = objects(L);
			bool result = false;
			if (o)
			{
				CInventoryOwner* owner = smart_cast<CInventoryOwner*>(const_cast<CCustomMonster*>(o->observer));
				if (owner)
				{
					CInventoryItem* item = owner->inventory().GetItemFromInventory("device_torch");
					CGameObject* object = item ? smart_cast<CGameObject*>(item) : nullptr;
					CAttachableItem* attachable = object ? smart_cast<CAttachableItem*>(object) : nullptr;
					result = attachable && attachable->enabled();
				}
			}
			lua_pushboolean(L, result);
			return 1;
		}

		// time(): time_global()
		static int accessor_time(lua_State* L)
		{
			lua_pushnumber(L, lua_Number(Device.dwTimeGlobal));
			return 1;
		}

		static const luaL_Reg accessors[] = {
			{"alive", &accessor_alive}, {"see", &accessor_see}, {"memory_time", &accessor_memory_time},
			{"threshold", &accessor_threshold}, {"luminocity", &accessor_luminocity}, {"torch", &accessor_torch},
			{"time", &accessor_time}, {nullptr, nullptr}
		};

		// ---- the scripts' side ----

		static void scripts_failed(lua_State* L, const char* what)
		{
			const char* text = lua_tostring(L, -1);
			Msg("! lua_lanes: %s raised an error; lanes are off until the scripts are loaded again: %s", what, text ? text : "?");
			lua_pop(L, 1);
			failed = true;
			for (int k = 0; k < script_lanes::max_kinds; ++k)
				lane_set.set_kind_on(k, false);
		}

		// Whatever lane answers have written goes into the scripts' tables before the game's Lua state
		// runs anything: luabind calls this in front of every call while something waits.
		static void flush(lua_State* L)
		{
			luabind::detail::pcall_before = nullptr;
			if (!script_lanes::flush_to_scripts(L, side))
				scripts_failed(L, "the function given to lua_lanes.on_write");
		}

		static void flush_before_scripts(lua_State* L)
		{
			// A script of another Lua state (a shader): the answers go on waiting for the game's
			if (side.lives_in(L))
				flush(L);
		}

		static void arm()
		{
			if (lane_set.pending())
				luabind::detail::pcall_before = &flush_before_scripts;
		}

		static bool running()
		{
			return setting != 0 && loaded && !failed;
		}

		// ---- files ----

		static bool load()
		{
			if (!XR_WORKER_ARENA_KB(nullptr))
			{
				Msg("! lua_lanes: no memory below 2 GB could be reserved for script states at start; lanes stay off");
				return false;
			}
			FS_FileSet files;
			FS.file_list(files, "$game_data$", FS_ListFiles, "scripts_lanes\\*.lua");
			if (files.empty())
			{
				Msg("* lua_lanes: no lane files (gamedata\\scripts_lanes\\*.lua), nothing to do");
				return false;
			}

			// As many askers as the engine's phases use (2 to 8), the game thread between them, the keeper
			int count = int(CPU::ID.n_threads);
			count = (count < 2 ? 2 : (count > 8 ? 8 : count)) + 2;
			std::string error;
			if (!lane_set.create(count, accessors, &arena, &log_line, 2048, error))
			{
				Msg("! lua_lanes: cannot make the lane states: %s", error.c_str());
				return false;
			}

			int kinds = 0;
			for (const FS_File& file : files)
			{
				// The mask's star also takes folders below
				if (file.name.find('\\', xr_strlen("scripts_lanes\\")) != xr_string::npos)
					continue;
				IReader* reader = FS.r_open("$game_data$", file.name.c_str());
				if (!reader)
					continue;
				const int kind = lane_set.load(file.name.c_str(), (const char*)reader->pointer(), size_t(reader->length()), error);
				FS.r_close(reader);
				if (kind < 0)
				{
					Msg("! lua_lanes: %s not used: %s", file.name.c_str(), error.c_str());
					continue;
				}
				++kinds;
				Msg("* lua_lanes: %s answers kind [%s] (version %g) in %d lanes", file.name.c_str(), lane_set.kind(kind)->name.c_str(),
				    lane_set.kind(kind)->version, lane_set.count());
			}
			if (!kinds)
			{
				lane_set.close();
				return false;
			}
			visible_kind = lane_set.find("visible");
			lane_set.start_keeper();
			return true;
		}

		static void unload()
		{
			luabind::detail::pcall_before = nullptr;
			lane_set.close();
			loaded = false;
			visible_kind = -1;
		}

		// ---- frame ----

		void on_frame_moved()
		{
			if (!setting)
			{
				if (loaded)
				{
					// What is committed still belongs into the scripts' tables
					if (lane_set.pending())
						flush(ai().script_engine().lua());
					for (int k = 0; k < script_lanes::max_kinds; ++k)
						lane_set.set_kind_on(k, false);
				}
				side.mode = 0;
				return;
			}
			if (failed)
				return;
			if (!loaded)
			{
				loaded = load();
				if (!loaded)
				{
					failed = true;
					return;
				}
			}
			side.mode = setting;

			lua_State* L = ai().script_engine().lua();
			if (!L)
				return;
			// The game thread's last answers of the frame before
			if (lane_set.pending())
				flush(L);
			if (failed)
				return;
			if (!script_lanes::call_sync(L, side))
				scripts_failed(L, "the function given to lua_lanes.on_sync");
			lane_set.tick();
		}

		// ---- visible ----

		static bool ask_visible(const CCustomMonster* observer, const CGameObject* target, float time_delta, float time_quant,
		                        float luminocity, float velocity_factor, float velocity, float distance, float object_distance,
		                        float always_visible_distance, script_lanes::answer& out, script_lanes::job* row)
		{
			const double arguments[8] = {
				double(time_delta), double(time_quant), double(luminocity), double(velocity_factor), double(velocity),
				double(distance), double(object_distance), double(always_visible_distance)
			};
			pair_objects user = {observer, target};
			return lane_set.ask(visible_kind, observer->ID(), target->ID(), arguments, 8, &user, out, row);
		}

		bool visible_ask(const CCustomMonster* observer, const CGameObject* target, float time_delta, float time_quant,
		                 float luminocity, float velocity_factor, float velocity, float distance, float object_distance,
		                 float always_visible_distance, script_lanes::answer& out, script_lanes::job* row)
		{
			out.hit = false;
			out.kind = s8(visible_kind);
			out.observer = observer ? u32(observer->ID()) : 0; // ID() is a type of its own with wide ids
			if (setting != 1 || !loaded || failed || !observer || !target || !lane_set.kind_ready(visible_kind))
				return false;
			return ask_visible(observer, target, time_delta, time_quant, luminocity, velocity_factor, velocity, distance,
			                   object_distance, always_visible_distance, out, row);
		}

		void before_script(int kind, u32 observer_id)
		{
			if (!loaded)
				return;
			// First what the answers before this question wrote, then: the script writes on its own
			if (lane_set.pending())
				flush(ai().script_engine().lua());
			lane_set.missed(kind, observer_id);
		}

		bool commit(script_lanes::answer& answer, float& value)
		{
			if (loaded && !failed && answer.hit && lane_set.commit(answer))
			{
				value = float(answer.value);
				arm();
				return true;
			}
			before_script(answer.kind, answer.observer);
			return false;
		}

		int visible_answer(const CCustomMonster* observer, const CGameObject* target, float time_delta, float time_quant,
		                   float luminocity, float velocity_factor, float velocity, float distance, float object_distance,
		                   float always_visible_distance, float& value)
		{
			if (!running() || !observer || !target || !lane_set.kind_ready(visible_kind))
				return 0;

			if (setting >= 2)
			{
				// Asked before the script runs, which changes what both of them read
				compared.observer = observer->ID();
				compared.target = target->ID();
				compared.has = ask_visible(observer, target, time_delta, time_quant, luminocity, velocity_factor, velocity,
				                           distance, object_distance, always_visible_distance, compared.answer, nullptr);
				return 2;
			}

			script_lanes::answer answer;
			ask_visible(observer, target, time_delta, time_quant, luminocity, velocity_factor, velocity, distance,
			            object_distance, always_visible_distance, answer, nullptr);
			return commit(answer, value) ? 1 : 0;
		}

		void visible_compare(const CCustomMonster* observer, const CGameObject* target, float script_value)
		{
			if (!loaded || !observer || !target || compared.observer != observer->ID() || compared.target != target->ID())
				return;
			// The script has written what the lane's answer says, when the lane is right: the copies follow,
			// and the scripts' side notes what the lanes believe now, so that a difference is told at the next sync
			const bool has = compared.has && lane_set.commit(compared.answer);
			if (has && lane_set.pending())
			{
				lua_State* L = ai().script_engine().lua();
				if (!script_lanes::flush_to_scripts(L, side, true))
					scripts_failed(L, "the function given to lua_lanes.on_write");
			}
			if (!has)
			{
				lane_set.missed(visible_kind, observer->ID());
				++compare_without;
			}
			const float lane_value = has ? float(compared.answer.value) : 0.f;
			const bool equal = !has || ai_compare::same(ai_compare::kind_visible, script_value, lane_value);
			if (has)
			{
				++compare_count;
				if (!equal)
				{
					++compare_different;
					const float difference = _abs(script_value - lane_value);
					if (difference > compare_worst)
						compare_worst = difference;
				}
			}
			if (ai_compare::enabled)
				ai_compare::add(ai_compare::kind_visible, "lane_visible", observer, target, script_value, lane_value, has, equal, 0,
				                observer->Position().distance_to(target->Position()), 0, 0);
			compared.has = false;
			compared.observer = compared.target = u32(-1);
		}

		// ---- lifetime ----

		void on_level_unload()
		{
			// Objects of the level that ends; the scripts publish again
			if (loaded && lane_set.pending())
				flush(ai().script_engine().lua());
			for (int k = 0; k < script_lanes::max_kinds; ++k)
				lane_set.set_kind_on(k, false);
			lane_set.forget_all();
		}

		void before_script_reload()
		{
			// The game's Lua state goes: its functions are not ours any more, and nothing may be written into it
			luabind::detail::pcall_before = nullptr;
			side.drop_functions();
			for (int k = 0; k < script_lanes::max_kinds; ++k)
				lane_set.set_kind_on(k, false);
			lane_set.forget_all();
		}

		void on_script_reload()
		{
			before_script_reload();
			// Lane files may have changed with the scripts
			if (loaded)
				unload();
			failed = false;
		}

		void shutdown()
		{
			closing.store(true);
			before_script_reload();
			if (loaded)
				unload();
		}

		void dump()
		{
			int used_kb = 0;
			const int arena_kb = XR_WORKER_ARENA_KB(&used_kb);
			Msg("* lua_lanes %d: %s, %d lanes holding %d KB, worker arena %d of %d KB used, keeper ran %llu times", setting,
			    failed ? "failed" : (loaded ? "loaded" : "not loaded"), lane_set.count(), lane_set.memory_kb(), used_kb, arena_kb,
			    lane_set.keeper_runs());
			for (int k = 0; k < script_lanes::max_kinds; ++k)
			{
				const script_lanes::lanes::kind_data* kind = lane_set.kind(k);
				if (!kind)
					continue;
				u64 asked, hit, no_answer, off;
				lane_set.totals(k, asked, hit, no_answer, off);
				Msg("*   kind [%s] %s: asked %llu, answered %llu (%.1f%%), no answer %llu, refused at commit %llu, no lane or off %llu",
				    kind->name.c_str(), lane_set.kind_ready(k) ? "on" : "off", asked, hit, asked ? 100.0 * double(hit) / double(asked) : 0.0,
				    no_answer, lane_set.refused(k), off);
			}
			Msg("*   lua_lanes 2: compared %llu, different %llu (largest difference %g), script asked without a lane answer %llu",
			    compare_count, compare_different, compare_worst, compare_without);
		}

		void register_script_table(lua_State* L)
		{
			side.set = &lane_set;
			script_lanes::push_script_table(L, &side);
			lua_setglobal(L, "lua_lanes");
		}
	}
}
