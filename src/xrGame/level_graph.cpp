////////////////////////////////////////////////////////////////////////////
//	Module 		: level_graph.cpp
//	Created 	: 02.10.2001
//  Modified 	: 11.11.2003
//	Author		: Oles Shihkovtsov, Dmitriy Iassenev
//	Description : Level graph
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "level_graph.h"
#include "profiler.h"
#include "level_graph_check.h"
#include "ai_space.h"
#include "cover_manager.h"
#include "game_graph.h"
#include "game_level_cross_table.h"
#include "space_restriction_base.h"
#include "../xrCDB/world_pager.h"
#include "Level.h"
#include "Actor.h"
#include "CustomMonster.h"
#include "PhysicsShellHolder.h"
#include <intrin.h>

LPCSTR LEVEL_GRAPH_NAME = "level.ai";

#ifdef AI_COMPILER
CLevelGraph::CLevelGraph		(LPCSTR filename)
#else
CLevelGraph::CLevelGraph()
#endif
{
#ifndef AI_COMPILER
#ifdef DEBUG
	sh_debug->create				("debug\\ai_nodes","$null");
#endif
	string_path file_name;
	FS.update_path(file_name, "$level$", LEVEL_GRAPH_NAME);
	if (!FS.exist(file_name) && open_world())
		return;
#else
	string256					file_name;
	strconcat					(sizeof(file_name), file_name, filename, LEVEL_GRAPH_NAME);
#endif
	IReader* file = FS.r_open(file_name);
	R_ASSERT2(file, "Cannot open level.ai");
	load_nodes(*file, file_name);
	FS.r_close(file);

	m_row_length = iFloor((header().box().max.z - header().box().min.z) / header().cell_size() + EPS_L + 1.5f);
	m_column_length = iFloor((header().box().max.x - header().box().min.x) / header().cell_size() + EPS_L + 1.5f);
	m_last_column = m_count ? m_nodes[m_count - 1].position().xz() / m_row_length : 0;
	m_access_mask.assign(m_count, true);
	unpack_xz(vertex_position(header().box().max), m_max_x, m_max_z);
	m_sorted_begin = find_sorted_begin();

#ifdef DEBUG
#	ifndef AI_COMPILER
		m_current_level_id		= -1;
		m_current_actual		= false;
		m_current_center		= Fvector().set(flt_max,flt_max,flt_max);
		m_current_radius		= Fvector().set(flt_max,flt_max,flt_max);
#	endif
#endif
}

// Both file versions are expanded to the nodes in memory. Their "no link" becomes all ones, and so does a link to a
// number that no node has: nobody could follow it
void CLevelGraph::load_nodes(IReader& file, LPCSTR file_name)
{
	m_header = xr_alloc<CHeader>(1);
	CopyMemory(m_header, file.pointer(), sizeof(CHeader));
	const bool large_version = header().version() == XRAI_LARGE_VERSION;
	R_ASSERT2(header().version() == XRAI_CURRENT_VERSION || large_version, "Unsupported level.ai version");
	file.advance(sizeof(CHeader));
	m_count = header().vertex_count();
	const u64 node_bytes = u64(m_count) * (large_version ? sizeof(NodeCompressed13) : sizeof(NodeCompressed));
	R_ASSERT2(s64(node_bytes) <= file.elapsed64(), "Truncated level.ai node array");
	if (large_version && m_count >= NodeCompressed13::LINK_MASK)
	{
		Msg("! level.ai [%s] has %u nodes, version 13 can link %u", file_name, m_count, NodeCompressed13::LINK_MASK - 1);
		R_ASSERT2(false, "Too many level.ai nodes");
	}

	const u32 slots = 1 + u32((u64(m_count) + slot_size - 1) >> slot_shift);
	const size_t bytes = size_t(slots) * slot_size * sizeof(CVertex);
	m_slots = (CVertex*)VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	if (!m_slots)
	{
		Msg("! level.ai [%s]: no %u MB of memory for %u nodes", file_name, u32(bytes >> 20), m_count);
		R_ASSERT2(false, "Not enough memory for the AI nodes");
	}
	m_nodes = m_slots + slot_size;

	ZeroMemory(m_slot, sizeof(m_slot));
	m_slot_page.assign(slots, u32(slot_entries - 1)); // the empty slot answers with an entry that never has nodes
	for (u32 i = 1; i < slots; ++i)
	{
		m_slot[i - 1] = u16(i);
		m_slot_page[i] = i - 1;
	}

	CVertex empty;
	ZeroMemory(&empty, sizeof(empty));
	for (u32& link : empty.m_link)
		link = no_vertex;
	empty.m_position.xz(u32(-1));
	empty.m_plane = pvCompress(Fvector().set(0.f, 1.f, 0.f));

	const u32 count = m_count;
	const auto expand = [count](CVertex& to, const auto& from)
	{
		for (u8 direction = 0; direction < 4; ++direction)
		{
			const u32 link = from.link(direction);
			to.m_link[direction] = link < count ? link : no_vertex;
		}
		to.m_high = from.high;
		to.m_low = from.low;
		to.m_plane = from.plane;
		to.m_position.xz(from.p.xz());
		to.m_position.y(u16(from.p.y()));
	};
	const void* const source = file.pointer();
	xr_parallel_for(0u, slots, [&](u32 slot)
	{
		CVertex* const to = m_slots + size_t(slot) * slot_size;
		const u32 first = (slot - 1) * slot_size;
		const u32 used = slot ? _min(u32(slot_size), count - first) : 0;
		if (large_version)
			for (u32 i = 0; i < used; ++i)
				expand(to[i], ((const NodeCompressed13*)source)[first + i]);
		else
			for (u32 i = 0; i < used; ++i)
				expand(to[i], ((const NodeCompressed*)source)[first + i]);
		for (u32 i = used; i < slot_size; ++i)
			to[i] = empty;
	});
}

// What belongs to a page besides its nodes: cover points, game points, borders of restrictors. Worked out in the load job
class CLevelGraph::CPageWork final : public CDB::WorldAiWork
{
public:
	typedef CGameLevelCrossTable::SPoint SPoint;

	const u32 m_entry;
	const xr_vector<SPoint>& m_all; // the game points of the level, there as long as the level graph is attached
	border_pages::JOBS m_borders;
	size_t m_borders_done = 0;
	xr_vector<u32> m_covers; // ids
	xr_vector<SPoint> m_points;
	xr_vector<u8> m_nearest; // by node the place in m_points; empty: all have the first one

	CPageWork(const u32 entry, const xr_vector<SPoint>& all) : m_entry(entry), m_all(all) {}

	void run(const world_ai::Node* nodes, const world_ai::Tile* tile) override
	{
		if (tile)
		{
			for (const world_ai::Cover& cover : tile->covers)
				if (cover.cell & 0x8000)
					m_covers.push_back(m_entry << slot_shift | (cover.cell & 0x7fff));
			find_points(nodes);
		}
		for (; m_borders_done < m_borders.size(); ++m_borders_done)
			border_pages::compute(m_borders[m_borders_done], reinterpret_cast<const CVertex*>(nodes), slot_size);
	}

private:
	// The points that are the nearest to some place of the page: none is farther from all of it than another is at most
	void find_points(const world_ai::Node* nodes)
	{
		const float size = float(world_ai::page_metres);
		const float x0 = float(world_ai::page_x(m_entry << slot_shift)) * size, z0 = float(world_ai::page_z(m_entry << slot_shift)) * size;
		const auto least = [&](const SPoint& p)
		{
			return (_sqr(_max(_max(x0 - p.x, p.x - x0 - size), 0.f)) + _sqr(_max(_max(z0 - p.z, p.z - z0 - size), 0.f)));
		};
		float limit = flt_max;
		for (const SPoint& p : m_all)
			limit = _min(limit, _sqr(_max(_abs(p.x - x0), _abs(p.x - x0 - size))) + _sqr(_max(_abs(p.z - z0), _abs(p.z - z0 - size))));
		for (const SPoint& p : m_all)
			if (least(p) <= limit)
				m_points.push_back(p);
		if (m_points.size() > 256)
		{
			std::stable_sort(m_points.begin(), m_points.end(), [&](const SPoint& a, const SPoint& b) { return (least(a) < least(b)); });
			m_points.resize(256);
		}
		if (m_points.size() < 2)
			return;
		m_nearest.assign(slot_size, 0);
		for (u32 i = 0; i < world_ai::tile_cells; ++i)
		{
			if (nodes[i].xz == no_vertex)
				continue;
			double x, z;
			world_ai::ground_place(m_entry << slot_shift | i, x, z);
			float best = flt_max;
			for (u32 k = 0; k < m_points.size(); ++k)
			{
				const float away = _sqr(m_points[k].x - float(x)) + _sqr(m_points[k].z - float(z));
				if (away < best)
				{
					best = away;
					m_nearest[i] = u8(k);
				}
			}
		}
	}
};

// What the pager tells. Nodes are written before a page comes in, and stay a while after it went: another thread that still
// has the old entry of m_slot reads good memory either way
class CLevelGraph::CWorldUser final : public CDB::WorldAiUser
{
	CLevelGraph& m_graph;

	// Level metres
	Fbox page_box(const u32 entry) const
	{
		const float size = float(world_ai::page_metres);
		const Fvector& offset = m_graph.m_world->offset;
		const float x = float(world_ai::page_x(entry << slot_shift)) * size - offset.x, z = float(world_ai::page_z(entry << slot_shift)) * size - offset.z;
		const Fbox& level = m_graph.header().box();
		Fbox box;
		box.min.set(x, level.min.y, z);
		box.max.set(x + size, level.max.y, z + size);
		return (box);
	}

	// nullptr: the game graph is closed already
	static CGameLevelCrossTable* cross_table()
	{
		if (!ai().get_game_graph())
			return (nullptr);
		auto* const table = const_cast<CGameLevelCrossTable*>(ai().get_cross_table());
		return (table && table->tiled() ? table : nullptr);
	}

	void set(u32 entry, u32 slot) { reinterpret_cast<volatile std::atomic<u16>&>(m_graph.m_slot[entry]).store(u16(slot), std::memory_order_release); }

public:
	xr_vector<CPageWork::SPoint> m_points; // the game points of the level, world metres

	explicit CWorldUser(CLevelGraph& graph) : m_graph(graph) {}

	std::shared_ptr<CDB::WorldAiWork> ai_tile_work(const u32 entry) override
	{
		auto work = std::make_shared<CPageWork>(entry, m_points);
		border_pages::page_jobs(entry, page_box(entry), work->m_borders);
		return (work);
	}

	bool ai_tile_ready(const u32 entry, CDB::WorldAiWork& work) override
	{
		return (border_pages::page_jobs(entry, page_box(entry), static_cast<CPageWork&>(work).m_borders));
	}

	void ai_tile_in(const u32 entry, const u32 slot, CDB::WorldAiWork& from) override
	{
		const auto mask = m_graph.m_access_mask.begin() + size_t(slot) * slot_size;
		std::fill(mask, mask + slot_size, true);
		m_graph.m_slot_page[slot] = entry;
		set(entry, slot);

		auto& work = static_cast<CPageWork&>(from);
		if (auto* const table = cross_table())
			table->load_page(entry, std::move(work.m_points), std::move(work.m_nearest));
		const_cast<CCoverManager&>(ai().cover_manager()).load_page(entry, page_box(entry), work.m_covers.data(), u32(work.m_covers.size()));
		border_pages::page_loaded(work.m_borders);
		level_graph_check::page(m_graph, entry);
	}

	void ai_tile_out(const u32 entry, const u32 slot) override
	{
		if (level_graph_check::wanted())
		{
			const auto mask = m_graph.m_access_mask.begin() + size_t(slot) * slot_size;
			if (const auto closed = std::count(mask, mask + slot_size, false))
				Msg("! [AI-NODES] PAGE FAIL entry=%u: %u nodes are still closed to the search", entry, u32(closed));
		}
		border_pages::page_dropped(entry);
		const_cast<CCoverManager&>(ai().cover_manager()).drop_page(entry);
		if (auto* const table = cross_table())
			table->drop_page(entry);
		set(entry, 0);
	}

private:
	struct CFar { Fvector at; u32 frame; };
	std::map<u32, CFar> m_far; // by object
	float m_far_walked = 0.f, m_farthest = 0.f;
	float m_far_speed = 0.f; // the fastest
	u32 m_far_looks = 0, m_far_no_node = 0, m_far_most = 0, m_far_report = 0;

public:
	// Everybody who is online with AI, every 8 frames: the pager keeps his page and the 8 around it. And a line every 600
	// frames about those so far away that only this keeps their ground: do they have nodes, how far did they walk together
	void look_at_online()
	{
		const u32 frame = Device.dwFrame;
		const CActor* const actor = g_actor; // not Actor(): without a game that one crashes
		if (frame % 8 != 7 || !g_pGameLevel || !actor)
			return;
		CDB::WorldAi& world = *m_graph.m_world;
		const float far_away = world.kept + 182.f; // a page is 181 m from corner to corner
		world.online.clear();
		u32 count = 0;
		std::vector<CDB::WorldAi::Key> pages;
		CObjectList& objects = Level().Objects;
		for (u32 i = 0, n = objects.o_count(); i < n; ++i)
		{
			CObject* const object = objects.o_get_by_iterator(i);
			CPhysicsShellHolder* const holder = object && !object->getDestroy() ? object->cast_physics_shell_holder() : nullptr;
			CCustomMonster* const monster = holder ? holder->cast_custom_monster() : nullptr;
			if (!monster || !monster->g_Alive())
				continue;
			const Fvector& at = monster->Position();
			world.online.push_back(at);
			const float away = at.distance_to_xz(actor->Position());
			if (away < far_away)
				continue;
			++count;
			m_farthest = _max(m_farthest, away);
			m_far_speed = _max(m_far_speed, monster->m_fCurSpeed);
			pages.clear();
			world.around(at, pages);
			if (pages.size() == 9) // the fifth is his own
			{
				const auto* const tile = world.world.tile(pages[4].first, pages[4].second);
				++m_far_looks;
				m_far_no_node += tile && tile->kind != world_ai::TileKind::absent && !world.resident(pages[4]);
			}
			const auto known = m_far.find(object->ID());
			if (known != m_far.end() && known->second.frame + 8 >= frame)
				if (const float step = at.distance_to_xz(known->second.at); step < 5.f) // more: a script put him there
					m_far_walked += step;
			m_far[object->ID()] = {at, frame};
		}
		m_far_most = _max(m_far_most, count);
		if (frame < m_far_report)
			return;
		m_far_report = frame + 600;
		if (m_far_looks)
			Msg("[AI-WORLD] event=far_online frame=%u now=%u most=%u farthest=%.0f looks=%u no_node=%u walked=%.1f speed=%.2f", frame, count, m_far_most, m_farthest,
				m_far_looks, m_far_no_node, m_far_walked, m_far_speed);
		m_far.clear();
		m_far_walked = m_farthest = m_far_speed = 0.f;
		m_far_looks = m_far_no_node = m_far_most = 0;
	}
};

static_assert(sizeof(std::atomic<u16>) == sizeof(u16), "An entry of m_slot is written as one");

// A level of a paged world that has no level.ai: all pages lead to the empty slot until the pager brings them
bool CLevelGraph::open_world()
{
	static_assert(sizeof(world_ai::Node) == sizeof(CVertex) && world_ai::slot_nodes == slot_size && world_ai::side_cells == page_cells,
	              "The nodes of a page are read as they are");
	string_path file_name;
	if (!FS.exist(file_name, "$level$", "level.rsgworld"))
		return (false);
	CDB::WorldFiles files;
	std::string error;
	if (!CDB::open_world_files(file_name, files, error) || !files.ai)
	{
		Msg("! [AI-WORLD] no level.ai, and the paged world has no AI map: %s", !error.empty() ? error.c_str() :
			files.ai_error.empty() ? "cook it with \"ai\": {} in world.json" : files.ai_error.c_str());
		return (false);
	}
	m_world = files.ai;

	m_header = xr_alloc<CHeader>(1);
	hdrNODES& h = *m_header;
	ZeroMemory(&h, sizeof(h));
	const float cell = float(world_ai::cell_size), first = -128.f * float(world_ai::page_metres) + cell * .5f;
	const float side = float(double(world_ai::row_length - 1) * world_ai::cell_size);
	h.version = XRAI_CURRENT_VERSION;
	h.count = 0;
	h.size = cell;
	h.size_y = m_world->range.size;
	// As in level.ai the box goes from the middle of the first cell to that of the last
	h.aabb.min.set(first, m_world->range.low, first).sub(m_world->offset);
	h.aabb.max.set(h.aabb.min.x + side, h.aabb.min.y + h.size_y, h.aabb.min.z + side);

	m_count = 0;
	m_row_length = m_column_length = world_ai::row_length;
	m_last_column = m_max_x = m_max_z = world_ai::row_length - 1;
	m_sorted_begin = 0;
	ZeroMemory(m_slot, sizeof(m_slot));
	m_slot_page.assign(CDB::WorldAi::slots, u32(slot_entries - 1));
	m_access_mask.assign(size_t(CDB::WorldAi::slots) * slot_size, true);

	m_world_user = xr_new<CWorldUser>(*this);
	if (!m_world->reserve())
		R_ASSERT2(false, "Not enough memory for the AI nodes");
	m_slots = reinterpret_cast<CVertex*>(m_world->nodes());
	m_nodes = m_slots + slot_size; // never read: m_count is 0
	Msg("[AI-WORLD] no level.ai: AI map of the paged world, pages=%ux%u regions=%u height=%.0f..%.0f", m_world->world.pages_x, m_world->world.pages_z,
		u32(m_world->world.regions.size()) - 1, h.aabb.min.y, h.aabb.max.y);
	return (true);
}

void CLevelGraph::world_guid(const xrGUID& guid)
{
	static_cast<hdrNODES*>(m_header)->guid = guid;
}

void CLevelGraph::world_cross_table(CGameLevelCrossTable& table, const CGameGraph& graph, const u32 level_id)
{
	typedef CGameLevelCrossTable::SPoint SPoint;
	const Fvector& offset = m_world->offset;
	auto& points = m_world_user->m_points;
	points.clear();
	for (u32 i = 0, n = graph.header().vertex_count(); i < n; ++i)
		if (graph.vertex(i)->level_id() == level_id)
		{
			const Fvector p = graph.vertex(i)->level_point();
			points.push_back(SPoint{i, p.x + offset.x, p.z + offset.z});
		}
	R_ASSERT2(!points.empty(), "The game graph has no point on the level of the paged world");

	table = CGameLevelCrossTable(header().guid(), graph.header().guid(), graph.header().vertex_count(), points.front());
	// a page that is not loaded answers with the point nearest to the middle of its largest region
	const world_ai::World& world = m_world->world;
	for (size_t i = 0; i + 1 < world.tiles.size(); ++i)
	{
		const world_ai::TileEntry& tile = world.tiles[i];
		if ((tile.kind == world_ai::TileKind::absent) || !world.region_count(tile))
			continue;
		const u32 id = world_ai::make_id(world.min_x + s32(i % world.pages_x), world.min_z + s32(i / world.pages_x), world.regions[tile.first_region].centre);
		double x, z;
		world_ai::ground_place(id, x, z);
		const SPoint* best = nullptr;
		float least = flt_max;
		for (const SPoint& p : points)
			if (const float away = _sqr(p.x - float(x)) + _sqr(p.z - float(z)); away < least)
			{
				least = away;
				best = &p;
			}
		if (best)
			table.set_far_point(id >> slot_shift, *best);
	}
	Msg("[AI-WORLD] cross table by page: %u game points", u32(points.size()));
}

void CLevelGraph::open_pages()
{
	if (m_world)
		m_world->attach(m_world_user, Device.dwFrame);
}

void CLevelGraph::drop_far_pages() const
{
	if (!m_world)
		return;
	m_world->drop_leaving(Device.dwFrame);
	m_world_user->look_at_online();
}

u32 CLevelGraph::world_ground_id(const Fvector& position) const
{
	const Fvector& offset = m_world->offset;
	const u32 id = world_ai::ground_id(double(position.x) + offset.x, double(position.z) + offset.z);
	return (m_world->world.known(id) ? id : no_vertex);
}

// Where a node is that is not here: a ground node from its number, a storey in the middle of its page. The height is that of
// the ground, from the posts every 16 m
Fvector CLevelGraph::far_position(const u32 vertex_id) const
{
	if (!m_world->world.known(vertex_id))
	{
		m_world->outside_reads.fetch_add(1, std::memory_order_relaxed);
		return (Fvector().set(0.f, 0.f, 0.f));
	}
	double x, z;
	if (world_ai::is_storey(vertex_id))
	{
		x = (world_ai::page_x(vertex_id) + .5) * world_ai::page_metres;
		z = (world_ai::page_z(vertex_id) + .5) * world_ai::page_metres;
	}
	else
		world_ai::ground_place(vertex_id, x, z);
	const Fvector& offset = m_world->offset;
	return (Fvector().set(float(x - offset.x), m_world->world.height(x, z) - offset.y, float(z - offset.z)));
}

// Somebody read a node of a page that is not loaded without asking first. He got a node without links. Counted, and each place
// in the code that does it is written to the log once: vertex() is part of its caller, so the address is the caller's
__declspec(noinline) void CLevelGraph::empty_read(const u32 vertex_id) const
{
	const bool known = m_world->world.known(vertex_id);
	(known ? m_world->empty_reads : m_world->outside_reads).fetch_add(1, std::memory_order_relaxed);
	static std::atomic<const void*> places[64];
	const void* const caller = _ReturnAddress();
	for (auto& place : places)
	{
		const void* there = place.load(std::memory_order_relaxed);
		if (!there && place.compare_exchange_strong(there, caller))
		{
			Msg("! [AI-WORLD] event=empty_read id=%u page=%d,%d %s caller=exe+0x%llx frame=%u", vertex_id, world_ai::page_x(vertex_id), world_ai::page_z(vertex_id),
				known ? "not loaded" : "no such node", u64((const char*)caller - (const char*)GetModuleHandle(nullptr)), Device.dwFrame);
			return;
		}
		if (there == caller)
			return;
	}
}

CLevelGraph::~CLevelGraph()
{
	if (m_world)
	{
		m_world->detach(m_world_user);
		xr_delete(m_world_user);
	}
	else
		VirtualFree(m_slots, 0, MEM_RELEASE);
	xr_free(m_header);
}

// The nearest node of a position that lies on no node. 1: rings of cells around the position (below),
// 0: the loop over all nodes, 2: both, a difference is written to the log and the answer of the loop is used.
// The loop takes time with the size of the level: 50 million nodes are 50 times the largest stock level.
int g_ai_vertex_search = 1;

u32 CLevelGraph::vertex(const Fvector& position) const
{
	if (m_world)
	{
		// Where the page is not loaded the number of the ground there is known all the same; else the nearest node that is loaded
		const u32 ground = world_ground_id(position);
		if ((ground != no_vertex) && !m_slot[ground >> slot_shift])
			return (ground);
		u32 nearest_id = no_vertex;
		return (vertex_by_rings(position, nearest_id) ? nearest_id : no_vertex);
	}

	if (!g_ai_vertex_search)
		return (vertex_by_loop(position));

	u32 by_rings = u32(-1);
	const bool found = vertex_by_rings(position, by_rings);
	if (g_ai_vertex_search == 2)
	{
		const u32 by_loop = vertex_by_loop(position);
		if (found && (by_rings != by_loop))
			Msg("! ai_vertex_search: position [%f][%f][%f]: rings %u, loop %u", VPUSH(position), by_rings, by_loop);
		return (by_loop);
	}

	return (found ? by_rings : vertex_by_loop(position));
}

// The nodes are sorted by their packed cell number (x * row length + z), which is what vertex_id() relies on
// too. So the nodes of a stretch of cells in one column are found by a binary search. Ring k holds the cells
// k steps from the cell of the position. The square of a node in a ring beyond k begins at least k cells away
// from the position, so once the best distance is below that, no node not looked at can be nearer or as near.
// Among equal distances the lowest node number wins, as in the loop, which keeps the first it meets.
// Gives up (false) when it has done about an eighth of the work of the loop, or on a position without sense.
bool CLevelGraph::vertex_by_rings(const Fvector& position, u32& result) const
{
	const u32 count = m_count;
	const float cell = header().cell_size();
	if ((!count && !m_world) || !m_row_length || !(cell > EPS_L))
		return (false);

	const float fx = (position.x - header().box().min.x) / cell;
	const float fz = (position.z - header().box().min.z) / cell;
	if (!(_abs(fx) < 1000000.f) || !(_abs(fz) < 1000000.f)) // not a number fails here too
		return (false);

	const int cx = iFloor(fx + .5f);
	const int cz = iFloor(fz + .5f);
	const int max_x = int(m_last_column);
	const int max_z = int(m_row_length) - 1;

	// the first ring that reaches the cells of the level, and the one that covers them all
	int first = 0;
	if (cx < 0) first = -cx;
	else if (cx > max_x) first = cx - max_x;
	if (cz < 0) first = _max(first, -cz);
	else if (cz > max_z) first = _max(first, cz - max_z);
	// A paged world is looked through up to 200 m from the position, whatever it takes
	const int last = m_world ? 283 : _max(_max(cx, max_x - cx), _max(cz, max_z - cz));

	const u32 work_limit = m_world ? u32(-1) : count / 8 + 4096;
	u32 work = 0;
	float best = flt_max;
	u32 selected = u32(-1);

	// all nodes of column x with z from z0 to z1
	auto scan = [&](int x, int z0, int z1)
	{
		if ((x < 0) || (x > max_x))
			return;
		if (z0 < 0) z0 = 0;
		if (z1 > max_z) z1 = max_z;
		if (z0 > z1)
			return;
		work += 24;
		for_rect(x, x, z0, z1, [&](const u32 id, const CVertex& node)
		{
			++work;
			const float dist = distance(position, &node);
			if ((dist < best) || ((dist == best) && (selected != u32(-1)) && (id < selected)))
			{
				best = dist;
				selected = id;
			}
			return (true);
		});
	};

	for (int k = first; k <= last; ++k)
	{
		if (!k)
			scan(cx, cz, cz);
		else
		{
			scan(cx - k, cz - k, cz + k);
			scan(cx + k, cz - k, cz + k);
			const int x1 = _min(cx + k - 1, max_x);
			for (int x = _max(cx - k + 1, 0); x <= x1; ++x)
			{
				scan(x, cz - k, cz - k);
				scan(x, cz + k, cz + k);
			}
		}

		if (work > work_limit)
			return (false);

		if (selected != u32(-1))
		{
			// distance() gives squared metres. 2 cm are kept back for the rounding of node positions.
			const float safe = float(k) * cell - .02f;
			if ((safe > 0.f) && (best < safe * safe))
			{
				result = selected;
				return (true);
			}
		}
	}

	if (selected == u32(-1))
		return (false);

	// every cell of the level was looked at
	result = selected;
	return (true);
}

u32 CLevelGraph::vertex_by_loop(const Fvector& position) const
{
	CLevelGraph::CPosition _node_position;
	vertex_position(_node_position, position);
	float min_dist = flt_max;
	u32 selected;
	set_invalid_vertex(selected);
	for (u32 i = 0; i < m_count; ++i)
	{
		float dist = distance(i, position);
		if (dist < min_dist)
		{
			min_dist = dist;
			selected = i;
		}
	}

	VERIFY(valid_vertex_id(selected));
	return (selected);
}

u32 CLevelGraph::vertex(u32 current_node_id, const Fvector& position) const
{
	START_PROFILE("Level_Graph::find vertex", PROF_CAT(Navigation))
#ifndef AI_COMPILER
		Device.Statistic->AI_Node.Begin();
#endif

		u32 id;

		if (valid_vertex_position(position))
		{
			// so, our position is inside the level graph bounding box
			if (valid_vertex_id(current_node_id) && inside(vertex(current_node_id), position))
			{
				// so, our node corresponds to the position
#ifndef AI_COMPILER
				Device.Statistic->AI_Node.End();
#endif
				return (current_node_id);
			}

			// so, our node doesn't correspond to the position
			// try to search it with O(logN) time algorithm
			u32 _vertex_id = vertex_id(position);
			if (valid_vertex_id(_vertex_id))
			{
				// so, there is a node which corresponds with x and z to the position
				bool ok = true;
				if (valid_vertex_id(current_node_id))
				{
					{
						CVertex const& vertex = *this->vertex(current_node_id);
						for (u32 i = 0; i < 4; ++i)
						{
							if (vertex.link(i) == _vertex_id)
							{
#ifndef AI_COMPILER
								Device.Statistic->AI_Node.End();
#endif // AI_COMPILER
								return (_vertex_id);
							}
						}
					}
					{
						CVertex const& vertex = *this->vertex(_vertex_id);
						for (u32 i = 0; i < 4; ++i)
						{
							if (vertex.link(i) == current_node_id)
							{
#ifndef AI_COMPILER
								Device.Statistic->AI_Node.End();
#endif // AI_COMPILER
								return (_vertex_id);
							}
						}
					}

					float y0 = vertex_plane_y(current_node_id, position.x, position.z);
					float y1 = vertex_plane_y(_vertex_id, position.x, position.z);
					bool over0 = position.y > y0;
					bool over1 = position.y > y1;
					float y_dist0 = position.y - y0;
					float y_dist1 = position.y - y1;
					if (over0)
					{
						if (over1)
						{
							if (y_dist1 - y_dist0 > 1.f)
								ok = false;
							else
								ok = true;
						}
						else
						{
							if (y_dist0 - y_dist1 > 1.f)
								ok = false;
							else
								ok = true;
						}
					}
					else
					{
						ok = true;
					}
				}
				if (ok)
				{
#ifndef AI_COMPILER
					Device.Statistic->AI_Node.End();
#endif
					return (_vertex_id);
				}
			}
		}

		if (!valid_vertex_id(current_node_id))
		{
			// so, we do not have a correct current node
			// performing very slow full search
			id = vertex(position);
			VERIFY(valid_vertex_id(id));
#ifndef AI_COMPILER
			Device.Statistic->AI_Node.End();
#endif
			return (id);
		}

		u32 new_vertex_id = guess_vertex_id(current_node_id, position);
		if (new_vertex_id != current_node_id)
			return (new_vertex_id);

		// so, our position is outside the level graph bounding box
		// or
		// there is no node for the current position
		// try to search the nearest one iteratively
		SContour _contour;
		Fvector point;
		u32 best_vertex_id = current_node_id;
		contour(_contour, current_node_id);
		nearest(point, position, _contour);
		float best_distance_sqr = position.distance_to_sqr(point);
		const_iterator i, e;
		begin(current_node_id, i, e);
		for (; i != e; ++i)
		{
			u32 level_vertex_id = value(current_node_id, i);
			if (!valid_vertex_id(level_vertex_id))
				continue;

			contour(_contour, level_vertex_id);
			nearest(point, position, _contour);
			float distance_sqr = position.distance_to_sqr(point);
			if (best_distance_sqr > distance_sqr)
			{
				best_distance_sqr = distance_sqr;
				best_vertex_id = level_vertex_id;
			}
		}

#ifndef AI_COMPILER
		Device.Statistic->AI_Node.End();
#endif
		return (best_vertex_id);

	STOP_PROFILE
}

u32 CLevelGraph::vertex_id(const Fvector& position) const
{
	VERIFY2(
		valid_vertex_position(position),
		make_string(
			"invalid position for CLevelGraph::vertex_id specified: [%f][%f][%f]",
			VPUSH(position)
		)
	);

	if (!valid_vertex_position(position))
	{
		Msg("{@} --- Invalid position for CLevelGraph::vertex_id specified: [%f][%f][%f]", VPUSH(position));
		return (u32(-1));
	}

	CPosition _vertex_position = vertex_position(position);
	u32 best_vertex_id = u32(-1);
	float y = 0.f;
	for_xz(_vertex_position.xz(), [&](const u32 new_vertex_id, const CVertex& node)
	{
		const float _y = vertex_plane_y(node, position.x, position.z);
		if (best_vertex_id == u32(-1))
		{
			y = _y;
			best_vertex_id = new_vertex_id;
		}
		else if (y <= position.y)
		{
			// so, current node is under the specified position
			if (_y <= position.y)
			{
				// so, new node is under the specified position
				if (position.y - _y < position.y - y)
				{
					// so, new node is closer to the specified position
					y = _y;
					best_vertex_id = new_vertex_id;
				}
			}
		}
		else
			// so, current node is over the specified position
			if (_y <= position.y)
			{
				// so, new node is under the specified position
				y = _y;
				best_vertex_id = new_vertex_id;
			}
			else
				// so, new node is over the specified position
				if (_y - position.y < y - position.y)
				{
					// so, new node is closer to the specified position
					y = _y;
					best_vertex_id = new_vertex_id;
				}
		return (true);
	});

	if (m_world && (best_vertex_id == no_vertex))
	{
		const u32 ground = world_ground_id(position);
		if ((ground != no_vertex) && !m_slot[ground >> slot_shift])
			return (ground); // not loaded: valid_vertex_id says no, but the number is right
	}
	return (best_vertex_id);
}

static const int max_guess_vertex_count = 4;

u32 CLevelGraph::guess_vertex_id(u32 const& current_vertex_id, Fvector const& position) const
{
	VERIFY(valid_vertex_id(current_vertex_id));

	CPosition vertex_position;
	if (valid_vertex_position(position))
		vertex_position = this->vertex_position(position);
	else
		vertex_position = vertex(current_vertex_id)->position();

	u32 x, z;
	unpack_xz(vertex_position, x, z);

	SContour vertex_contour;
	contour(vertex_contour, current_vertex_id);
	Fvector best_point;
	float result_distance = nearest(best_point, position, vertex_contour);
	u32 result_vertex_id = current_vertex_id;

	u32 start_x = (u32)_max(0, int(x) - max_guess_vertex_count);
	u32 stop_x = _min(max_x(), x + (u32)max_guess_vertex_count);
	u32 start_z = (u32)_max(0, int(z) - max_guess_vertex_count);
	u32 stop_z = _min(max_z(), z + (u32)max_guess_vertex_count);
	for (u32 i = start_x; i <= stop_x; ++i)
	{
		for (u32 j = start_z; j <= stop_z; ++j)
		{
			u32 best_vertex_id = u32(-1);
			float best_distance = flt_max;
			for_cell(i, j, [&](const u32 vertex_id, const CVertex& node)
			{
				Fvector point;
				contour(vertex_contour, &node);
				const float distance = nearest(point, position, vertex_contour);
				if ((best_vertex_id == u32(-1)) || (distance < best_distance))
				{
					best_point = point;
					best_distance = distance;
					best_vertex_id = vertex_id;
				}
				return (true);
			});
			if (best_vertex_id == u32(-1))
				continue;

			if (_abs(best_point.y - position.y) >= 3.f)
				continue;

			if (result_distance <= best_distance)
				continue;

			result_distance = best_distance;
			result_vertex_id = best_vertex_id;
		}
	}

	return (result_vertex_id);
}
