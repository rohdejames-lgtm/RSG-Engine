#pragma once
// r__models_idle_levels: which base models of the pool are given up between two levels.
// Kept apart from the pool so that tests/models_idle can try the rules without the engine.
namespace models_idle
{
	// The number of the level that is loaded now. Loading a save of the level that was just left is no new
	// level: a player who dies ten times in one place must not lose the models of the level before.
	inline unsigned next_level(unsigned level, const char* left, const char* loaded)
	{
		if (!left || !loaded || !left[0] || !loaded[0])
			return level + 1;
		for (; *left && *left == *loaded; ++left, ++loaded) {}
		return *left == *loaded ? level : level + 1;
	}

	// Asked while a level is unloaded, level being its number. last_level: the level in which an instance of
	// the base was last made or given back. With idle_levels 2 a base goes when neither the level that ends
	// nor the one before it had a use for it.
	inline bool give_up(unsigned refs, bool keep, unsigned last_level, unsigned level, unsigned idle_levels)
	{
		if (!idle_levels || refs || keep)
			return false;
		return level >= last_level && level - last_level >= idle_levels;
	}
}
