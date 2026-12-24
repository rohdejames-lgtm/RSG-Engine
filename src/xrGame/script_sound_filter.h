#pragma once
// Which heard sounds the scripts of an object want (game_object:set_script_sound_filter). ai_sounds.h
// must be included before. Tested against xr_hear.script in tests/script_help.

namespace script_sound_filter
{
	enum : unsigned
	{
		weapon_hit = 1,     // "WPN_hit"
		monster_attack = 2, // "MST_attack"
		monster_damage = 4, // "MST_damage"
	};

	inline bool has(int type, ESoundTypes bits)
	{
		return (type & int(bits)) == int(bits);
	}

	// The kind get_sound_type of xr_hear.script finds: the first one that fits, in its order; 0: any other
	inline unsigned kind_of(int type)
	{
		if (has(type, SOUND_TYPE_WEAPON))
		{
			if (has(type, SOUND_TYPE_WEAPON_SHOOTING) || has(type, SOUND_TYPE_WEAPON_EMPTY_CLICKING))
				return 0;
			return has(type, SOUND_TYPE_WEAPON_BULLET_HIT) ? weapon_hit : 0;
		}
		if (has(type, SOUND_TYPE_ITEM) || !has(type, SOUND_TYPE_MONSTER) || has(type, SOUND_TYPE_MONSTER_DYING))
			return 0;
		if (has(type, SOUND_TYPE_MONSTER_INJURING))
			return monster_damage;
		if (has(type, SOUND_TYPE_MONSTER_STEP) || has(type, SOUND_TYPE_MONSTER_TALKING))
			return 0;
		return has(type, SOUND_TYPE_MONSTER_ATTACKING) ? monster_attack : 0;
	}

	struct filter
	{
		bool on = false;
		unsigned kinds = 0;
		double distance_sqr = 0;

		void set(unsigned wanted, double max_distance)
		{
			on = true;
			kinds = wanted;
			distance_sqr = max_distance * max_distance;
		}

		void clear() { *this = filter(); }

		// Compared as the numbers a script gets, so not a number is dropped as well
		template <typename Vector>
		bool drops(int type, const Vector& sound, const Vector& listener) const
		{
			return on && (!(kind_of(type) & kinds) || !(double(sound.distance_to_sqr(listener)) < distance_sqr));
		}
	};
}
