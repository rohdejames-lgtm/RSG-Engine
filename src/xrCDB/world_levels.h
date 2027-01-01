#pragma once
// The one table of the two player settings of the paged world (plan task 5.4, R6): rsg_chunk_level says how much world is
// loaded and drawn, rsg_lod_level how fine it is drawn. Step 5 is the engine without the settings, but for the collision radius. Stock levels read nothing here.
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace world_levels
{
constexpr int lowest = 1, highest = 10, usual = 5;

struct Chunk
{
	float draw, cache; // metres: ground is drawn so far; what was loaded stays for so much more
	float casters; // metres: ground so near throws shadows
	unsigned jobs; // far pages read at the same time by the Stream threads
	unsigned pages; // ground pages put on the card in one frame
	unsigned object_mb; // models put on the card in one frame, MB
};

constexpr Chunk chunks[highest] = {
	{512.f, 64.f, 512.f, 4, 2, 1},
	{768.f, 96.f, 768.f, 6, 3, 2},
	{1024.f, 128.f, 1024.f, 8, 4, 2},
	{1280.f, 128.f, 1200.f, 10, 5, 3},
	{1536.f, 128.f, 1200.f, 12, 6, 4},
	{1792.f, 128.f, 1200.f, 12, 6, 4},
	{2048.f, 192.f, 1200.f, 12, 7, 5},
	{2304.f, 192.f, 1200.f, 14, 8, 6},
	{2688.f, 256.f, 1200.f, 14, 9, 7},
	{3072.f, 256.f, 1200.f, 16, 10, 8},
};

struct Lod
{
	float ground[3]; // metres: up to here ground LOD 0, 1, 2; beyond it 3. LOD 0 is only read within near_load
	// Times the player's own r4_world_objects, r__geometry_lod, r__ssa_discard, r2_ssa_lod_a and _b
	float objects, geometry, discard, ssa_lod;
};

constexpr Lod lods[highest] = {
	{{80.f, 200.f, 400.f}, 0.40f, 0.60f, 1.40f, 1.25f},
	{{96.f, 240.f, 480.f}, 0.50f, 0.70f, 1.30f, 1.20f},
	{{112.f, 280.f, 560.f}, 0.65f, 0.80f, 1.20f, 1.12f},
	{{136.f, 340.f, 680.f}, 0.80f, 0.90f, 1.10f, 1.06f},
	{{160.f, 400.f, 800.f}, 1.00f, 1.00f, 1.00f, 1.00f},
	{{184.f, 460.f, 920.f}, 1.15f, 1.10f, 0.96f, 0.96f},
	{{208.f, 520.f, 1040.f}, 1.30f, 1.20f, 0.92f, 0.92f},
	{{240.f, 600.f, 1200.f}, 1.50f, 1.30f, 0.88f, 0.88f},
	{{280.f, 700.f, 1400.f}, 1.75f, 1.45f, 0.84f, 0.84f},
	{{320.f, 800.f, 1600.f}, 2.00f, 1.60f, 0.80f, 0.80f},
};

// Collision and AI nodes do not follow the steps. They reach as far as people are online, and a bullet or a body from there,
// but not beyond what the 256 places for ground pages of 128 m hold next to the pinned pages far away: at most 154 pages at
// collision_most + collision_cache, 114 at collision_tight + collision_cache. Up to 128 pages are pinned, so with more than
// pins_many of them collision_tight is the limit, until they are pins_few again. Who is online beyond it stands on pinned pages.
constexpr float collision_least = 320.f, collision_tight = 576.f, collision_most = 704.f, collision_cache = 96.f;
constexpr unsigned pins_many = 86, pins_few = 64;
constexpr float reach = 100.f, margin = 32.f;

constexpr float collision_radius(float online, bool tight)
{
	const float wanted = online > 0.f ? online + reach + margin : 0.f, most = tight ? collision_tight : collision_most;
	return wanted < collision_least ? collision_least : wanted > most ? most : wanted;
}
constexpr bool rows_in_order()
{
	for (int i = 0; i < highest; ++i)
	{
		const Chunk& c = chunks[i];
		const Lod& l = lods[i];
		if (c.casters > c.draw || c.cache <= 0.f || !c.jobs || !c.pages || !c.object_mb)
			return false;
		if (l.ground[0] >= l.ground[1] || l.ground[1] >= l.ground[2] || l.ground[0] > collision_least)
			return false;
		if (!i)
			continue;
		const Chunk& d = chunks[i - 1];
		const Lod& m = lods[i - 1];
		if (c.draw <= d.draw || c.cache < d.cache || c.casters < d.casters || c.jobs < d.jobs || c.pages < d.pages || c.object_mb < d.object_mb)
			return false;
		if (l.ground[0] <= m.ground[0] || l.ground[1] <= m.ground[1] || l.ground[2] <= m.ground[2] || l.objects <= m.objects ||
			l.geometry <= m.geometry || l.discard >= m.discard || l.ssa_lod >= m.ssa_lod)
			return false;
	}
	return true;
}
static_assert(rows_in_order(), "a higher step must never show less");

constexpr bool usual_is_unchanged()
{
	const Chunk& c = chunks[usual - 1];
	const Lod& l = lods[usual - 1];
	return c.draw == 1536.f && c.cache == 128.f && c.casters == 1200.f && c.jobs == 12 && c.pages == 6 && c.object_mb == 4 &&
		l.ground[0] == 160.f && l.ground[1] == 400.f && l.ground[2] == 800.f && l.objects == 1.f && l.geometry == 1.f &&
		l.discard == 1.f && l.ssa_lod == 1.f;
}
static_assert(usual_is_unchanged(), "step 5 draws and loads as the engine did up to 2.0.88");

// The console's rsg_chunk_level and rsg_lod_level
inline int chunk_setting = usual, lod_setting = usual;
// Metres from the actor up to which A-Life has people online now. 0: not known. Written by the game, mods change it at any time
inline std::atomic<float> online_distance{0.f};
// A paged world is drawn: the factors on r__geometry_lod and ssa count
inline bool drawn = false;

// "-rsg_chunk_level_10" in the command line, for tests: counts for this run and is not saved. 0: not there
inline int switched(const char* line, const char* name)
{
	const char* at = line ? strstr(line, name) : nullptr;
	const int step = at ? atoi(at + strlen(name)) : 0;
	return step < lowest || step > highest ? 0 : step;
}

inline int step_of(int setting, int by_switch)
{
	const int step = by_switch ? by_switch : setting;
	return step < lowest ? lowest : step > highest ? highest : step;
}

inline int chunk_step()
{
	static const int by_switch = switched(Core.Params, "-rsg_chunk_level_");
	return step_of(chunk_setting, by_switch);
}

inline int lod_step()
{
	static const int by_switch = switched(Core.Params, "-rsg_lod_level_");
	return step_of(lod_setting, by_switch);
}

inline const Chunk& chunk() { return chunks[chunk_step() - 1]; }
inline const Lod& lod() { return lods[lod_step() - 1]; }

// The player's own value times the factor of the step, within the bounds of its command. Factor 1 gives the value itself
inline float scaled(float own, float factor, float least, float most)
{
	if (factor == 1.f)
		return own;
	const float value = own * factor;
	return value < least ? least : value > most ? most : value;
}

void apply(); // xrRender_console.cpp: puts the factors on the player's values. Main thread
}
