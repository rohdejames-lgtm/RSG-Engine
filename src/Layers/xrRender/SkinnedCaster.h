#pragma once

#include "SkeletonX.h"
#include "caster_simplify.h"
#include <atomic>
#include <memory>

// The shorter index lists of a skinned mesh for shadow maps (r2_lamp_caster_lists), one for all bodies that share the
// mesh. A thread of its own builds them when the mesh throws a shadow for the first time; until then the full list is used
struct SkinnedCaster
{
	enum State : u32 { Idle, Queued, Ready, Failed };

	ref_smem<vertBoned1W> vertices1W;
	ref_smem<vertBoned2W> vertices2W;
	ref_smem<vertBoned3W> vertices3W;
	ref_smem<vertBoned4W> vertices4W;
	ref_smem<u16> indices;
	u32 index_first = 0;
	u32 index_count = 0;

	std::atomic<u32> state{ Idle };
	// Written before state becomes Ready
	ID3DIndexBuffer* ib = nullptr;
	u32 bytes = 0;
	caster_simplify::Level levels[caster_simplify::LevelCount];

	SkinnedCaster() = default;
	SkinnedCaster(const SkinnedCaster&) = delete;
	SkinnedCaster& operator=(const SkinnedCaster&) = delete;
	~SkinnedCaster();

	// The shortest list that is nowhere farther from the mesh than this, in metres; null: not there (yet)
	static const caster_simplify::Level* pick(const std::shared_ptr<SkinnedCaster>& caster, float error);
	// Ends the thread, before the device goes
	static void stop();

private:
	void build();
	static void work();
};
