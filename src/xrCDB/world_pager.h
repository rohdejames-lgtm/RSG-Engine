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
// The objects that stand on a page (job E12b), level metres. point = v.x * turn[0] + v.y * turn[1] + v.z * turn[2] + place
struct WorldObject
{
	float turn[3][3];
	Fvector place, centre;
	float radius;
	u32 asset;
};

struct WorldObjects
{
	Fbox box;
	std::vector<WorldObject> items; // largest first
};

// The mesh of one model, as often as it stands in the world
struct WorldModel
{
	struct Range { u32 material, first, triangles, base, vertices; }; // material: row of Index::asset_materials; base: vertex
	std::vector<world_format::Vertex> vertices;
	std::vector<u16> indices;
	std::vector<Range> ranges, shadow; // without holes first; shadow: the same with everything without holes in one
};

enum class WorldSurface : u8 { solid, holes, none }; // none: not drawn
WorldSurface world_surface(const world_format::AssetMaterial& material);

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
	std::shared_ptr<const WorldObjects> objects; // may be null
};

struct WorldDrawSet
{
	std::shared_ptr<const std::vector<u16>> indices; // of all LODs, for pages without their own
	std::vector<std::shared_ptr<const WorldDrawPage>> pages;
	std::shared_ptr<const world_format::Index> index;
	std::shared_ptr<const std::vector<std::shared_ptr<const WorldModel>>> models; // by asset; null: not read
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
	std::vector<u32> since; // the number of the set that the ground of each page came with
	std::vector<std::shared_ptr<const WorldGrass>> grass; // may hold nullptr
	std::vector<std::pair<s32, s32>> objects; // sorted: pages whose solid objects are in, or can not be read
	std::vector<u32> objects_since; // the same for them
	u32 number = 1;
};
}
