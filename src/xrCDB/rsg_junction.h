#pragma once

#include "xrCDB.h"
#include <memory>
#include <vector>

#include "world_pager.h"

namespace CDB
{
constexpr u32 junction_tiles = 6; // RSGJCD01 fixture; RSGJCD02 terrain has 1..junction_max_tiles

struct JunctionTile
{
	s32 x, z;
	u32 first, count;

	float distance_sq(float px, float pz) const
	{
		const float dx = _max(0.f, fabsf(px - (x * 16.f + 8.f)) - 8.f);
		const float dz = _max(0.f, fabsf(pz - (z * 16.f + 8.f)) - 8.f);
		return dx * dx + dz * dz;
	}
};

// Little-endian level.rsgcdb. Face indices refer to the immutable, material-remapped level.cform.
struct JunctionLayout
{
	char magic[8];
	float spawn_x, spawn_z;
	JunctionTile tiles[junction_max_tiles];
	u32 count; // in memory only
	bool terrain() const { return magic[7] == '2'; }
};
constexpr u32 junction_header_bytes = 16;
static_assert(sizeof(JunctionTile) == 16);

struct JunctionTrees
{
	JunctionMask mask;
	u32 count = 0;
	std::shared_ptr<const Opcode::OPCODE_Model> tiles[junction_max_tiles];
	std::vector<const Opcode::OPCODE_Model*> roots; // resident subset of tiles, rebuilt on publish
};

// One snapshot per query, even if the next frame publishes new trees during traversal.
// Each leaf already addresses the stable level-wide arrays. Retire only after the last reader.
template<class Visit>
void MODEL::visit_roots(COLLIDER& to, Visit visit) const
{
	if (status == S_PREVIEW_BUILD || status == S_PREVIEW_FAILED)
		return;
	const auto nodes = [](const Opcode::OPCODE_Model* model)
	{
		return static_cast<const Opcode::AABBNoLeafTree*>(model->GetTree())->GetNodes();
	};
	if (world)
	{
		const auto active = world_roots();
		for (const auto& page : active->trees)
		{
			const int before = to.r_count();
			const bool more = visit(nodes(page.tree.get()));
			to.r_tag(before, page.tag);
			if (!more)
				break;
		}
		return;
	}
	if (!junction)
	{
		visit(nodes(tree));
		return;
	}
	const auto active = junction_snapshot();
	for (const auto* tile : active->roots)
		if (!visit(nodes(tile)))
			break;
}
}
