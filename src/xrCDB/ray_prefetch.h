#pragma once
// What a ray hits on the static level mesh depends on the ray alone: the mesh does not change while a level is
// loaded. So those hits can be traced ahead on any thread, and used later by whoever asks for a ray that is bit
// for bit the traced one. Anything else (another ray, nothing traced) means: trace it now, as before.
// No engine types here: tests/ray_prefetch.
#include <cstring>

struct ray_prefetch_key
{
	float start[3];
	float dir[3];
	float range;
	unsigned flags;

	void set(const float* ray_start, const float* ray_dir, float ray_range, unsigned ray_flags)
	{
		start[0] = ray_start[0]; start[1] = ray_start[1]; start[2] = ray_start[2];
		dir[0] = ray_dir[0]; dir[1] = ray_dir[1]; dir[2] = ray_dir[2];
		range = ray_range;
		flags = ray_flags;
	}

	// By bits, not by value: -0 and +0 are different rays to a ray/box test
	bool same(const ray_prefetch_key& other) const { return 0 == std::memcmp(this, &other, sizeof(*this)); }
};

template <class Hits>
struct ray_prefetch_slot
{
	ray_prefetch_key key;
	Hits hits;
	bool ready = false;

	// The hits traced ahead if they are this ray's, once; else null
	Hits* take(const ray_prefetch_key& asked)
	{
		if (!ready || !key.same(asked))
			return nullptr;
		ready = false;
		return &hits;
	}
};
