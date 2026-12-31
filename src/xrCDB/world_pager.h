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

struct WorldRoots
{
	struct Tree { std::shared_ptr<const Opcode::OPCODE_Model> tree; u32 tag; }; // tag: the generation bits of its triangles
	std::vector<Tree> trees;
	std::vector<std::pair<s32, s32>> pages; // sorted
	std::vector<u32> since; // the number of the set that each page came with
	u32 number = 1;
};
}
