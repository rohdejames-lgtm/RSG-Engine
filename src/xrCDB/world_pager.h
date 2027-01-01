#pragma once
// The paged world (docs/WORLD_FORMAT.md, task M3): ground collision and ground meshes around the actor, read from the
// cooked pages. A level uses it when its folder holds level.rsgworld:
//   [world]
//   index  = "X:\...\world.wmi"
//   offset = x, y, z   ; world metres = level metres + offset; x and z whole
//   spawn  = x, z      ; level metres
#include <memory>
#include <vector>
#pragma warning(push)
#pragma warning(disable:4995 4996)
#include "../xrEngine/world/world_format.h"
#pragma warning(pop)

namespace Opcode { class OPCODE_Model; }

namespace CDB
{
// The ground mesh of one page. Never changes after it is published.
struct WorldDrawPage
{
	struct Range { u32 material, first, triangles; }; // first: index, in indices or in the template
	struct Lod { u32 first_vertex = 0, vertices = 0; std::vector<Range> ranges; }; // no ranges: this LOD was not read
	s32 x = 0, z = 0;
	bool own_indices = false;
	Fvector origin; // level metres; vertices are relative to it
	Fbox box; // level metres
	std::vector<world_format::Vertex> vertices, skin; // skin: roads, a triangle list drawn with LOD 0
	std::vector<u16> indices;
	Lod lods[world_format::max_lods];
	std::vector<Range> skin_ranges; // first: vertex
};

struct WorldDrawSet
{
	std::shared_ptr<const std::vector<u16>> indices; // of all LODs, for pages without their own
	std::vector<std::shared_ptr<const WorldDrawPage>> pages;
};

// The ground under the grass of one page (job E8), one entry for each slot of 2 m (DETAIL_SLOT_SIZE). Lives as long as
// the collision of the page. Which grass grows there says the renderer (CDetailManager::world_slot).
struct WorldGrass
{
	static constexpr s32 step = 2; // metres
	static constexpr float unit = 1.f / 64.f; // metres above base
	struct Slot { u16 low = 0xffff, high = 0, grows = 0xf; }; // grows: bits of the corners x0z0, x1z0, x0z1, x1z1
	s32 x = 0, z = 0; // level metres
	u32 side = 0; // slots
	float base = 0.f; // level metres
	std::vector<Slot> slots; // z * side + x
};

struct WorldRoots
{
	struct Tree { std::shared_ptr<const Opcode::OPCODE_Model> tree; u32 tag; }; // tag: the generation bits of its triangles
	std::vector<Tree> trees;
	std::vector<std::pair<s32, s32>> pages; // sorted
	std::vector<u32> since; // the number of the set that each page came with
	std::vector<std::shared_ptr<const WorldGrass>> grass; // may hold nullptr
	u32 number = 1;
};
}
