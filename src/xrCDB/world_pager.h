#pragma once
// The paged world (docs/WORLD_FORMAT.md, task M3): ground collision and ground meshes around the actor, read from the
// cooked pages. A level uses it when its folder holds level.rsgworld:
//   [world]
//   index  = "X:\...\world.wmi"
//   offset = x, y, z   ; world metres = level metres + offset; x and z whole
//   spawn  = x, z      ; level metres
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>
#pragma warning(push)
#pragma warning(disable:4995 4996)
#include "../xrEngine/world/world_ai.h"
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

// What the level graph works out about a page besides its nodes
class WorldAiWork
{
public:
	virtual ~WorldAiWork() = default;
	// In a job, nodes: the slot_nodes of the page, not published yet. Again, without a tile, for what ai_tile_ready added
	virtual void run(const world_ai::Node* nodes, const world_ai::Tile* tile) = 0;
};

// Who reads the AI nodes of a paged world: the level graph. entry: the upper bits of the node ids of a page (id >> 15).
// Called on the owner thread of the pager
class WorldAiUser
{
public:
	virtual std::shared_ptr<WorldAiWork> ai_tile_work(u32 entry) = 0; // the load of a page begins
	virtual bool ai_tile_ready(u32 entry, WorldAiWork& work) = 0; // before it is published. False: run() has to be called again first
	virtual void ai_tile_in(u32 entry, u32 slot, WorldAiWork& work) = 0; // the nodes are in the slot and may be read
	virtual void ai_tile_out(u32 entry, u32 slot) = 0; // still there for rest_frames, then another page may be written over them
protected:
	~WorldAiUser() = default;
};

// What A-Life is told when somebody wants to go online
struct WorldAiReply
{
	enum class Is : u8 { asked, full, ready }; // full: no place for his pages. He stays offline
	Is is = Is::ready;
	u32 waited = 0; // frames since he asked first
	bool news = false; // not said to him before
};

// The AI map of a paged world (docs/WORLD_FORMAT.md section 8): its tables, always in memory, and the nodes of the pages whose
// ground is solid, a slot of 32768 nodes each. Made by whoever opens the world first, the level graph or the pager, and shared
// by both. The pager fills slots in its jobs, publishes them, and says which pages leave; those go in drop_leaving() only, which
// CLevel::OnFrame calls. Everything on the owner thread of the pager, except run
class WorldAi
{
public:
	using Key = std::pair<s32, s32>; // page x, z
	// As many as the ground has, and some for pages that are read or rest. Slot 0 is the empty one
	static constexpr u32 slots = 1 + 256 + 32, rest_frames = 120;
	static constexpr size_t slot_bytes = size_t(world_ai::slot_nodes) * sizeof(world_ai::Node);

	world_ai::World world; // never changes
	Fvector offset{}; // world = level + offset
	world_ai::HeightRange range; // of the nodes, world metres
	std::atomic<u32> empty_reads{0}, outside_reads{0}; // nodes read of a page that is not loaded; of no page at all. Any thread
	u32 dropped = 0;

	WorldAi() = default;
	WorldAi(const WorldAi&) = delete;
	WorldAi& operator=(const WorldAi&) = delete;
	~WorldAi();
	bool reserve(); // the addresses of all slots. False: no memory
	void attach(WorldAiUser* to, u32 frame); // pages that are still there from another user are forgotten and read again
	void detach(WorldAiUser* from); // waits for the work that runs for it
	bool used() const { return user != nullptr; }
	WorldAiUser* reader() const { return user; }
	u32 number() const { return user_number; } // of the user: work for another one is worth nothing
	bool run(u32 for_number, WorldAiWork& work, const world_ai::Node* nodes, const world_ai::Tile& tile) const; // any thread. False: the user is gone
	world_ai::Node* nodes() const { return block; } // all slots side by side, from reserve() on

	bool resident(const Key& key) const { return tiles.count(key) != 0; }
	bool leaves(const Key& key) const { const auto it = tiles.find(key); return it != tiles.end() && it->second.leaving; }
	u32 count() const { return u32(tiles.size()); }
	bool has_free(u32 frame) const { return !no_memory && free_slot(frame, false) != 0; }
	u32 take(u32 frame, bool urgent); // a slot to be filled. 0: none
	void give_back(u32 slot) { state[slot] = Slot(); } // never published
	void publish(const Key& key, u32 slot, WorldAiWork& work);
	void leave(const Key& key); // the ground of the page is gone
	void stay(const Key& key); // it came back before the nodes went
	void drop_leaving(u32 frame);

	// Pins (AI map step 6): the page of everybody who is online with AI and the 8 around it stay loaded, and nobody goes online
	// before he has them. at: level metres, of one NPC or of all of a squad; who: the number of the A-Life object. He asks again
	// until he is ready; who did not ask for ask_frames is forgotten. Any thread, but not while the pager works
	static constexpr u32 ask_frames = 600;
	WorldAiReply ask(u32 who, const std::vector<Fvector>& at, u32 frame);
	void around(const Fvector& at, std::vector<Key>& to) const; // his page and the 8 around it, added to the list
	std::vector<Fvector> online; // where they all are, from the level graph every 8 frames
	float kept = 416.f; // metres from the player to which pages stay without a pin, from the pager

	static u32 entry(const Key& key) { return world_ai::make_id(key.first, key.second, 0) >> 15; }

private:
	struct Slot { bool used = false; u32 frame = 0; }; // frame: since when it rests. 0: nobody ever saw it
	struct Tile { u32 slot; bool leaving; };
	struct Ask { std::vector<Key> pages; u32 first, seen; WorldAiReply::Is answer; bool told; }; // told: that it is full
	friend struct WorldPager; // answers them
	u32 free_slot(u32 frame, bool urgent) const;

	mutable std::shared_mutex user_lock; // held by each run(): the user does not change meanwhile
	WorldAiUser* user = nullptr;
	u32 user_number = 0;
	world_ai::Node* block = nullptr;
	Slot state[slots];
	std::map<Key, Tile> tiles;
	bool any_leaving = false, no_memory = false;
	std::mutex ask_lock;
	std::map<u32, Ask> asks;
};

// What level.rsgworld names. world.wmi is read once for the level graph and the pager
struct WorldFiles
{
	std::string name; // of world.wmi
	Fvector offset{};
	std::shared_ptr<const world_format::Index> index;
	std::shared_ptr<WorldAi> ai; // null: a world without an AI map
	std::string ai_error; // why, if it has one
};
bool open_world_files(LPCSTR level_rsgworld, WorldFiles& to, std::string& error);
}
