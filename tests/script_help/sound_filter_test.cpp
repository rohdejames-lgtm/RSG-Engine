// script_sound_filter.h against xr_hear.script and the first line of xr_danger's listener
#include "world.h"
#include "ai_sounds_plain.h"
#include "script_sound_filter.h"

struct point
{
	float x, y, z;
	float distance_to_sqr(const point& v) const { return (x - v.x) * (x - v.x) + (y - v.y) * (y - v.y) + (z - v.z) * (z - v.z); }
};

struct snd {};

int main(int argc, char** argv)
{
	CHECK(argc == 3);
	scripts_folders[0] = argv[1];
	scripts_folders[1] = argv[2];
	lua_State* L = new_game();
	using namespace luabind;
	module(L)[class_<point>("point").def(constructor<>()).def_readwrite("x", &point::x).def_readwrite("y", &point::y)
		.def_readwrite("z", &point::z).def("distance_to_sqr", &point::distance_to_sqr)];
	lua_register(L, "script_text", &script_text);
	run(L, loader);
	// snd_type as script_sound_type_script.cpp exports it: the names used by xr_hear
	const std::pair<const char*, int> types[] = {
		{"weapon", int(SOUND_TYPE_WEAPON)}, {"item", int(SOUND_TYPE_ITEM)}, {"monster", int(SOUND_TYPE_MONSTER)},
		{"weapon_shoot", int(SOUND_TYPE_WEAPON_SHOOTING)}, {"weapon_empty", int(SOUND_TYPE_WEAPON_EMPTY_CLICKING)},
		{"weapon_bullet_hit", int(SOUND_TYPE_WEAPON_BULLET_HIT)}, {"weapon_reload", int(SOUND_TYPE_WEAPON_RECHARGING)},
		{"item_pick_up", int(SOUND_TYPE_ITEM_PICKING_UP)}, {"item_drop", int(SOUND_TYPE_ITEM_DROPPING)},
		{"item_hide", int(SOUND_TYPE_ITEM_HIDING)}, {"item_take", int(SOUND_TYPE_ITEM_TAKING)}, {"item_use", int(SOUND_TYPE_ITEM_USING)},
		{"monster_die", int(SOUND_TYPE_MONSTER_DYING)}, {"monster_injure", int(SOUND_TYPE_MONSTER_INJURING)},
		{"monster_step", int(SOUND_TYPE_MONSTER_STEP)}, {"monster_talk", int(SOUND_TYPE_MONSTER_TALKING)},
		{"monster_attack", int(SOUND_TYPE_MONSTER_ATTACKING)}, {"monster_eat", int(SOUND_TYPE_MONSTER_EATING)}};
	lua_newtable(L);
	for (const auto& t : types)
	{
		lua_pushnumber(L, t.second);
		lua_setfield(L, -2, t.first);
	}
	// A name that is missing here must not go unnoticed
	run(L, "snd_strict = { __index = function(_, k) error('snd_type.' .. k) end }");
	lua_getglobal(L, "snd_strict");
	lua_setmetatable(L, -2);
	lua_setglobal(L, "snd_type");
	load_script(L, "xr_hear");
	// xr_hear.hear_callback sends the event with the kind and distance it worked out; "wanted" is xr_danger's test
	run(L, R"lua(
		db = { storage = { [1] = {} } }
		function get_object_story_id() end
		local kind, close
		function SendScriptCallback(_, _, _, s_type, dist) kind, close = s_type, dist end
		local npc = { id = function() return 1 end, position = function(self) return self.at end }
		function kind_of(sound_type)
			xr_hear.hear_callback(npc, 2, sound_type, point(), 1)
			return kind
		end
		local bits = { WPN_hit = 1, MST_attack = 2, MST_damage = 4 }
		function wanted(sound_type, at, listener, kinds, max)
			npc.at = listener
			xr_hear.hear_callback(npc, 2, sound_type, at, 1)
			return bits[kind] ~= nil and bit.band(bits[kind], kinds) ~= 0 and close < max * max
		end
		npc.at = point()
	)lua");
	// xr_danger's own line, taken from the file by run.sh
	run(L, DANGER_LINE);

	std::mt19937 rnd(1);
	const auto script_kind = [&](int type)
	{
		lua_getglobal(L, "kind_of");
		lua_pushnumber(L, type);
		CHECK(!lua_pcall(L, 1, 1, 0));
		const std::string s = lua_tostring(L, -1);
		lua_pop(L, 1);
		return s == "WPN_hit" ? 1u : s == "MST_attack" ? 2u : s == "MST_damage" ? 4u : 0u;
	};
	int kinds[5] = {};
	const auto check_kind = [&](int type)
	{
		const unsigned k = script_kind(type);
		if (k != script_sound_filter::kind_of(type))
		{
			printf("sound type %08x: script %u, engine %u\n", type, k, script_sound_filter::kind_of(type));
			exit(1);
		}
		++kinds[k];
	};
	// Every combination of the bits that decide: class (3) and what (4 + 6), the others at random
	const unsigned deciding[] = {0x80000000u, 0x40000000u, 0x20000000u, 0x00200000u, 0x00100000u, 0x00080000u, 0x00040000u,
	                             0x00020000u, 0x00010000u, 0x00008000u, 0x00004000u, 0x00002000u, 0x00001000u};
	unsigned all = 0;
	for (unsigned b : deciding)
		all |= b;
	for (unsigned n = 0; n < 1u << 13; ++n)
	{
		unsigned type = 0;
		for (int i = 0; i < 13; ++i)
			if (n >> i & 1)
				type |= deciding[i];
		check_kind(int(type));
		check_kind(int(type | (unsigned(rnd()) & ~all)));
	}
	for (int i = 0; i < 100000; ++i)
		check_kind(int(unsigned(rnd())));
	CHECK(kinds[1] > 1000 && kinds[2] > 100 && kinds[4] > 100);

	const int some[] = {int(SOUND_TYPE_WEAPON_BULLET_HIT), int(SOUND_TYPE_MONSTER_ATTACKING), int(SOUND_TYPE_MONSTER_INJURING),
	                    int(SOUND_TYPE_WEAPON_SHOOTING), int(SOUND_TYPE_MONSTER_STEP), int(SOUND_TYPE_WEAPON_BULLET_HIT) | int(SOUND_TYPE_WEAPON_SHOOTING)};
	const float nan = std::numeric_limits<float>::quiet_NaN();
	int passed = 0, dropped = 0;
	for (int i = 0; i < 200000; ++i)
	{
		const auto real = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rnd); };
		const point listener = {real(-500, 500), real(-20, 20), real(-500, 500)};
		point at = {listener.x + real(-30, 30), listener.y + real(-5, 5), listener.z + real(-30, 30)};
		if (i % 10 == 0)
			at = {listener.x + 30, listener.y, listener.z}; // at the border, or beside it by rounding
		if (i % 1000 == 0)
			at.x = nan;
		const unsigned wanted = i % 2 ? 7 : rnd() % 8;
		const double max = i % 2 ? 30 : i % 4 ? 0.1 + rnd() % 40 : double(rnd() % 40) - 5;
		const int type = some[rnd() % 6];
		script_sound_filter::filter f;
		CHECK(!f.drops(type, at, listener)); // off: nothing is dropped
		f.set(wanted, max);
		lua_getglobal(L, "wanted");
		lua_pushnumber(L, type);
		object(L, at).pushvalue();
		object(L, listener).pushvalue();
		lua_pushnumber(L, wanted);
		lua_pushnumber(L, max);
		bool failed;
		const bool script = ask(L, 5, failed);
		CHECK(!failed);
		CHECK(f.drops(type, at, listener) == !script);
		if (i % 2)
		{
			// (7, 30) is xr_danger's own test
			lua_getglobal(L, "danger_wants");
			lua_pushstring(L, script_sound_filter::kind_of(type) == 1 ? "WPN_hit" : script_sound_filter::kind_of(type) == 2 ? "MST_attack"
				: script_sound_filter::kind_of(type) == 4 ? "MST_damage" : "WPN_shoot");
			lua_pushnumber(L, at.distance_to_sqr(listener));
			const bool danger = ask(L, 2, failed);
			CHECK(!failed && danger == !f.drops(type, at, listener));
		}
		++(script ? passed : dropped);
		f.clear();
		CHECK(!f.on && !f.drops(type, at, listener));
	}
	CHECK(passed > 10000 && dropped > 10000);
	printf("sound filter: ok, %d sound types (%d WPN_hit, %d MST_attack, %d MST_damage), %d sounds kept, %d dropped\n",
		kinds[0] + kinds[1] + kinds[2] + kinds[4], kinds[1], kinds[2], kinds[4], passed, dropped);
	lua_close(L);
	return 0;
}
