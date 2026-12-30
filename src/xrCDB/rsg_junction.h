#pragma once

#include "xrCDB.h"
#include <memory>

namespace CDB
{
constexpr u32 junction_tiles = 6;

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
	JunctionTile tiles[junction_tiles];
};
static_assert(sizeof(JunctionLayout) == 112);

struct JunctionTrees
{
	u32 mask = 0;
	std::shared_ptr<const Opcode::OPCODE_Model> tiles[junction_tiles];
};

// One snapshot per query, even if the next frame publishes new trees during traversal.
// Each leaf already addresses the stable level-wide arrays. Retire only after the last reader.
template<class Visit>
void MODEL::visit_roots(Visit visit) const
{
	const auto nodes = [](const Opcode::OPCODE_Model* model)
	{
		return static_cast<const Opcode::AABBNoLeafTree*>(model->GetTree())->GetNodes();
	};
	if (!junction)
	{
		visit(nodes(tree));
		return;
	}
	const auto active = junction_snapshot();
	for (const auto& tile : active->tiles)
		if (tile && !visit(nodes(tile.get())))
			break;
}
}
