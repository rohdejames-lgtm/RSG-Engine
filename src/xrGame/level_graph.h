////////////////////////////////////////////////////////////////////////////
//	Module 		: level_graph.h
//	Created 	: 02.10.2001
//  Modified 	: 11.11.2003
//	Author		: Oles Shihkovtsov, Dmitriy Iassenev
//	Description : Level graph
////////////////////////////////////////////////////////////////////////////

#pragma once

#ifndef AI_COMPILER
#	include "../xrEngine/xrLevel.h"
#else
#	include "../../xrEngine/xrLevel.h"
#endif

#include "alife_space.h"
#include "level_graph_space.h"
#include "game_graph_space.h"
#include "path_batch.h"
#include <memory>

#include "../Include/xrRender/DebugShader.h"

namespace LevelGraph
{
	class CHeader;
	class CVertex;
	struct SSegment;
	struct SContour;

	enum ELineIntersections
	{
		eLineIntersectionNone = u32(0),
		eLineIntersectionCollinear = u32(0),
		eLineIntersectionIntersect = u32(1),
		eLineIntersectionEqual = u32(2)
	};
};

class CCoverPoint;
class CGameGraph;
class CGameLevelCrossTable;

namespace CDB
{
	class WorldAi;
}

class CLevelGraph
{
private:
	friend class CRenumbererConverter;
	friend class CLevelGraphCheck;

public:
	typedef LevelGraph::CPosition CPosition;
	typedef LevelGraph::CHeader CHeader;
	typedef LevelGraph::CVertex CVertex;
	typedef LevelGraph::SSegment SSegment;
	typedef LevelGraph::SContour SContour;
	typedef LevelGraph::ELineIntersections ELineIntersections;

public:
	// "No node": what a missing link holds, and what a search that finds nothing answers
	static constexpr u32 no_vertex = u32(-1);

private:
	// Node memory: one block, cut in slots of 32768 nodes. The upper 17 bits of an id pick an entry of m_slot, that
	// the slot; the lower 15 bits are the place in it. Slot 0 is the empty slot: nodes without links and cover, xz all
	// ones. Each entry without nodes leads there, so vertex() may be called with any number.
	// A stock level is one flat run of nodes: slots 1..n in order, the rest of the last one filled with empty nodes
	enum { slot_shift = 15, slot_size = 1 << slot_shift, slot_entries = 1 << (32 - slot_shift) };
	CHeader* m_header; // level graph header, a copy: the file is closed again
	CVertex* m_slots; // the block, begins with the empty slot
	CVertex* m_nodes; // the flat run of a stock level
	u32 m_count; // nodes in the flat run
	u32 m_last_column; // the largest x with a node
	xr_vector<u32> m_slot_page; // the entry of m_slot that leads to a slot
	u16 m_slot[slot_entries];
	xr_vector<bool> m_access_mask; // by node on a stock level, by place in the block on a paged one
	// A paged world: a level with level.rsgworld and without level.ai (../xrCDB/world_pager.h). The block belongs to
	// m_world, there is no flat run, and the pager has pages put in and taken out of m_slot through m_world_user
	class CWorldUser;
	class CPageWork;
	std::shared_ptr<CDB::WorldAi> m_world;
	CWorldUser* m_world_user = nullptr;
	GameGraph::_LEVEL_ID m_level_id; // unique level identifier
	u32 m_row_length;
	u32 m_column_length;
	u32 m_max_x;
	u32 m_max_z;
	u32 m_sorted_begin; // see sorted_begin()

private:
	u32 guess_vertex_id(u32 const& current_vertex_id, Fvector const& position) const;
	// A paged world: the cells of a side of a page, and where the nodes of the cell number xz are
	enum : u32 { page_cells = 181 };
	static ICF u32 page_entry(const u32 x, const u32 z) { return ((x / page_cells) << 8 | (z / page_cells)); }
	static ICF u32 page_local(const u32 x, const u32 z) { return (x % page_cells * page_cells + z % page_cells); }
	bool open_world();
	u32 world_ground_id(const Fvector& position) const; // no_vertex: no AI map there. The page may not be loaded
	Fvector far_position(u32 vertex_id) const;
	void empty_read(u32 vertex_id) const;
	// As vertex(), for who looks himself whether there is a node
	ICF CVertex* any_vertex(u32 vertex_id) const
	{
		return (m_slots + ((size_t(m_slot[vertex_id >> slot_shift]) << slot_shift) | (vertex_id & (slot_size - 1))));
	}
	ICF size_t mask_place(const u32 vertex_id) const { return (m_count ? size_t(vertex_id) : size_t(any_vertex(vertex_id) - m_slots)); }

public:
	u32 vertex(const Fvector& position) const;
	// the two ways of vertex(position): the loop over all nodes, and rings of cells around the position
	u32 vertex_by_loop(const Fvector& position) const;
	bool vertex_by_rings(const Fvector& position, u32& result) const;
	typedef u32 const_iterator;
	typedef u32 const_spawn_iterator;
	typedef u32 const_death_iterator;

private:
	typedef const CVertex* const_vertex_iterator;
	// The nodes from the cell of one position to that of the other, as iterate_vertices visits them
	IC void flat_range(const Fvector& min_position, const Fvector& max_position, const_vertex_iterator& I,
	                   const_vertex_iterator& E) const;
	void load_nodes(IReader& file, LPCSTR file_name);
	template <typename F>
	IC bool for_xz(u32 xz, const F& fn) const;

	struct vertex
	{
		static IC bool predicate(const u32& value, const CVertex& vertex)
		{
			return (value < vertex.position().xz());
		}

		static IC bool predicate2(const CVertex& vertex, const u32& value)
		{
			return (vertex.position().xz() < value);
		}
	};

public:
#ifndef AI_COMPILER
	CLevelGraph();
#else
					CLevelGraph					(LPCSTR file_name);
#endif
	virtual ~CLevelGraph();

	// All nodes of the cell, and of all cells in the rectangle (borders included, cells outside the level are left out),
	// in rising order of x, z and id. fn(u32 id, const CVertex& vertex) answers true to go on; false ends the walk, and
	// for_cell answers false then. Only loaded nodes
	template <typename F>
	IC bool for_cell(u32 x, u32 z, const F& fn) const;
	template <typename F>
	IC bool for_rect(int x0, int x1, int z0, int z1, const F& fn) const;
	// As for_cell, but looks behind sorted_begin() only and so misses none there. near_id: where to try first, a node
	// of that cell or any other number
	template <typename F>
	IC bool for_sorted_cell(u32 xz, u32 near_id, const F& fn) const;
	// The number of nodes of a stock level, whose ids are 0 to this less one: for tables with an entry a node
	IC u32 flat_vertex_count() const { return (m_count); }
	// For how many vertices a path search on this level needs memory. A paged world: 64 search tiles, those of the pages a
	// search enters; more pages count as closed
	IC u32 search_vertex_count() const { return (paged() ? u32(64 * slot_size) : m_count); }
	// A level of a paged world: nodes come and go with the ground around the player. flat_vertex_count() is 0
	IC bool paged() const { return (m_world != nullptr); }
	IC CDB::WorldAi* world() const { return (m_world.get()); }
	// Once a frame, from CLevel::OnFrame: pages whose ground went lose their nodes here and nowhere else
	void drop_far_pages() const;
	// A paged world has no guid of its own, it takes that of the level in the game graph
	void world_guid(const xrGUID& guid);
	// The game points by page in place of a number for each node of a level.ai
	void world_cross_table(CGameLevelCrossTable& table, const CGameGraph& graph, u32 level_id);
	// Last of all, when covers and cross table are there: from now on the pager brings pages
	void open_pages();

	IC void set_mask(const xr_vector<u32>& mask);
	IC void set_mask_no_check(const xr_vector<u32>& mask);

	IC void set_mask(u32 vertex_id);
	IC void set_mask_no_check(u32 vertex_id);

	IC void clear_mask(const xr_vector<u32>& mask);
	IC void clear_mask_no_check(const xr_vector<u32>& mask);

	IC void clear_mask(u32 vertex_id);
	IC void clear_mask_no_check(u32 vertex_id);

	IC bool is_accessible(const u32 vertex_id) const;
	IC void level_id(const GameGraph::_LEVEL_ID& level_id);
	IC u32 max_x() const;
	IC u32 max_z() const;
	IC void begin(const CVertex& vertex, const_iterator& begin, const_iterator& end) const;
	IC void begin(const CVertex* vertex, const_iterator& begin, const_iterator& end) const;
	IC void begin(u32 vertex_id, const_iterator& begin, const_iterator& end) const;
	IC u32 value(const CVertex& vertex, const_iterator& i) const;
	IC u32 value(const CVertex* vertex, const_iterator& i) const;
	IC u32 value(const u32 vertex_id, const_iterator& i) const;
	IC const CHeader& header() const;
	// From this size on the path search works with its large-level settings (paged table, node limit,
	// bucket range). Smaller levels keep the original ones
	enum { large_vertex_count = 4 * 1024 * 1024, large_visited_node_count = 2 * 1024 * 1024 };
	// A level path search on a large level that has visited this many nodes looks whether the goal is closed in,
	// among at most as many nodes around it. A power of two
	enum { goal_check_node_count = 64 * 1024 };
	IC bool large() const { return (paged() || (m_count >= u32(large_vertex_count))); }
	// From this node on all are sorted by cell, so that the nodes of a cell lie side by side. In front of them the map
	// tools put copies of game graph points, in cells that have nodes in the sorted part too. Looked for once, when the
	// level is loaded
	IC u32 sorted_begin() const { return (m_sorted_begin); }
	IC u32 find_sorted_begin() const
	{
		u32 result = 0;
		for (u32 i = 1; i < m_count; ++i)
			if (m_nodes[i].position().xz() < m_nodes[i - 1].position().xz())
				result = i;
		return (result);
	}
	// How many nodes the search for a way round an obstacle may visit. It goes on to the goal, and three to four
	// nodes for each cell of a straight way are visited: with 4096 alone no goal beyond about 900 m is ever found
	IC u32 obstacle_visited_node_count(const u32 start_vertex_id, const u32 dest_vertex_id) const
	{
		if (!large() || !valid_vertex_id(start_vertex_id) || !valid_vertex_id(dest_vertex_id))
			return (4096);
		int x0, z0, x1, z1;
		unpack_xz(vertex(start_vertex_id), x0, z0);
		unpack_xz(vertex(dest_vertex_id), x1, z1);
		return (_min(u32(4096 + 8 * (_abs(x1 - x0) + _abs(z1 - z0))), u32(32768)));
	}
	// The node is there and loaded. Any number may be asked about
	ICF bool valid_vertex_id(u32 vertex_id) const;
	IC const GameGraph::_LEVEL_ID& level_id() const;
	IC void unpack_xz(const CLevelGraph::CPosition& vertex_position, u32& x, u32& z) const;
	IC void unpack_xz(const CLevelGraph::CPosition& vertex_position, int& x, int& z) const;
	IC void unpack_xz(const CLevelGraph::CPosition& vertex_position, float& x, float& z) const;
	template <typename T>
	IC void unpack_xz(const CLevelGraph::CVertex& vertex, T& x, T& z) const;
	template <typename T>
	IC void unpack_xz(const CLevelGraph::CVertex* vertex, T& x, T& z) const;
	// Any number may be given: one without a node leads to an empty node
	ICF CVertex* vertex(u32 vertex_id) const;
	ICF u32 vertex(const CVertex* vertex_p) const;
	ICF u32 vertex(const CVertex& vertex_r) const;
	IC const Fvector vertex_position(const CLevelGraph::CPosition& source_position) const;
	IC const Fvector& vertex_position(Fvector& dest_position, const CLevelGraph::CPosition& source_position) const;
	IC const CLevelGraph::CPosition& vertex_position(CLevelGraph::CPosition& dest_position,
	                                                 const Fvector& source_position) const;
	IC const CLevelGraph::CPosition vertex_position(const Fvector& position) const;
	IC const Fvector vertex_position(u32 vertex_id) const;
	IC const Fvector vertex_position(const CVertex& vertex) const;
	IC const Fvector vertex_position(const CVertex* vertex) const;
	IC float vertex_plane_y(const CVertex& vertex, const float X, const float Z) const;
	IC float vertex_plane_y(const CVertex* vertex, const float X, const float Z) const;
	IC float vertex_plane_y(const u32 vertex_id, const float X, const float Z) const;
	IC float vertex_plane_y(const CVertex& vertex) const;
	IC float vertex_plane_y(const CVertex* vertex) const;
	IC float vertex_plane_y(const u32 vertex_id) const;
	IC bool inside(const CVertex& vertex, const CLevelGraph::CPosition& vertex_position) const;
	IC bool inside(const CVertex& vertex, const Fvector& vertex_position) const;
	IC bool inside(const CVertex* vertex, const CLevelGraph::CPosition& vertex_position) const;
	IC bool inside(const CVertex* vertex, const Fvector& vertex_position) const;
	IC bool inside(const u32 vertex_id, const CLevelGraph::CPosition& vertex_position) const;
	IC bool inside(const u32 vertex_id, const Fvector& position) const;
	IC bool inside(const u32 vertex_id, const Fvector2& position) const;
	IC bool inside(const CVertex& vertex, const CLevelGraph::CPosition& vertex_position, const float epsilon) const;
	IC bool inside(const CVertex& vertex, const Fvector& vertex_position, const float epsilon) const;
	IC bool inside(const CVertex* vertex, const CLevelGraph::CPosition& vertex_position, const float epsilon) const;
	IC bool inside(const CVertex* vertex, const Fvector& vertex_position, const float epsilon) const;
	IC bool inside(const u32 vertex_id, const CLevelGraph::CPosition& vertex_position, const float epsilon) const;
	IC bool inside(const u32 vertex_id, const Fvector& position, const float epsilon) const;
	IC void project_point(const Fplane& plane, Fvector& point) const;
	IC u32 row_length() const;
	float distance(const Fvector& position, const CVertex* vertex) const;
	float distance(const Fvector& position, const u32 vertex_id) const;
	float distance(const u32 vertex_id, const Fvector& position) const;
	IC float distance(const Fvector& position, const Fvector& point0, const Fvector& point1) const;
	IC float distance(u32 vertex_id0, u32 vertex_id1) const;
	IC float distance(const CVertex* tpNode0, u32 vertex_id1) const;
	IC float distance(u32 vertex_id0, const CVertex* vertex) const;
	IC float distance(const CVertex* node0, const CVertex* node1) const;
	IC float distance(const u32 vertex_id, const CPosition& position) const;
	IC float distance(const CPosition& position, const u32 vertex_id) const;
	IC ELineIntersections intersect(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4,
	                                float* x, float* y) const;
	IC ELineIntersections intersect_no_check(float x1, float y1, float x2, float y2, float x3, float y3, float x4,
	                                         float y4, float* x, float* y) const;
	IC bool similar(const Fvector& point0, const Fvector& point1) const;
	IC bool inside(const Fvector& point, const SContour& contour) const;
	IC void intersect(SSegment& segment, const SContour& contour0, const SContour& contour1) const;
	IC float nearest(Fvector& destination, const Fvector& position, const Fvector& point0, const Fvector& point1) const;
	IC void contour(SContour& contour, u32 vertex_id) const;
	IC void contour(SContour& contour, const CVertex* vertex) const;
	IC float nearest(Fvector& destination, const Fvector& position, const SContour& contour) const;
	IC bool intersect(Fvector& destination, const Fvector& v1, const Fvector& v2, const Fvector& v3,
	                  const Fvector& v4) const;
	IC float square(float a1, float b1, float alpha = PI_DIV_2) const;
	IC float compute_square(float angle, float AOV, float b0, float b1, float b2, float b3) const;
	IC float compute_high_square(float angle, float AOV, const CVertex* vertex) const;
	IC float compute_low_square(float angle, float AOV, const CVertex* vertex) const;
	IC float compute_high_square(float angle, float AOV, u32 dwNodeID) const;
	IC float compute_low_square(float angle, float AOV, u32 dwNodeID) const;
	IC float vertex_high_cover(const CLevelGraph::CVertex* vertex) const;
	IC float vertex_low_cover(const CLevelGraph::CVertex* vertex) const;
	IC float vertex_high_cover(const u32 vertex_id) const;
	IC float vertex_low_cover(const u32 vertex_id) const;
	float cover_in_direction(float angle, float b0, float b1, float b2, float b3) const;
	IC float high_cover_in_direction(float angle, const CVertex* vertex) const;
	IC float low_cover_in_direction(float angle, const CVertex* vertex) const;
	IC float high_cover_in_direction(float angle, u32 vertex_id) const;
	IC float low_cover_in_direction(float angle, u32 vertex_id) const;

	template <class _predicate>
	IC float vertex_high_cover_angle(u32 vertex_id, float inc_angle, _predicate compare_predicate) const;
	template <class _predicate>
	IC float vertex_low_cover_angle(u32 vertex_id, float inc_angle, _predicate compare_predicate) const;
	IC void set_invalid_vertex(u32& vertex_id, CVertex** vertex = NULL) const;
	IC const u32 vertex_id(const CLevelGraph::CVertex* vertex) const;
	u32 vertex_id(const Fvector& position) const;
	u32 vertex(u32 current_vertex_id, const Fvector& position) const;
	void choose_point(const Fvector& start_point, const Fvector& finish_point, const SContour& contour, int vertex_id,
	                  Fvector& temp_point, int& saved_index) const;
	IC bool check_vertex_in_direction(u32 start_vertex_id, const Fvector& start_position, u32 finish_vertex_id) const;
	IC u32 check_position_in_direction(u32 start_vertex_id, const Fvector& start_position,
	                                   const Fvector& finish_position) const;
	float check_position_in_direction(u32 start_vertex_id, const Fvector& start_position,
	                                  const Fvector& finish_position, const float max_distance) const;
	float mark_nodes_in_direction(u32 start_vertex_id, const Fvector& start_position, const Fvector& direction,
	                              float distance, xr_vector<u32>& vertex_stack, xr_vector<bool>* vertex_marks) const;
	float mark_nodes_in_direction(u32 start_vertex_id, const Fvector& start_position, u32 finish_node,
	                              xr_vector<u32>& vertex_stack, xr_vector<bool>* vertex_marks) const;
	float mark_nodes_in_direction(u32 start_vertex_id, const Fvector& start_position, const Fvector& finish_point,
	                              xr_vector<u32>& vertex_stack, xr_vector<bool>* vertex_marks) const;
	float farthest_vertex_in_direction(u32 start_vertex_id, const Fvector& start_point, const Fvector& finish_point,
	                                   u32& finish_vertex_id, xr_vector<bool>* tpaMarks,
	                                   bool check_accessability = false) const;
	bool create_straight_path(u32 start_vertex_id, const Fvector& start_point, const Fvector& finish_point,
	                          xr_vector<Fvector>& tpaOutputPoints, xr_vector<u32>& tpaOutputNodes, bool bAddFirstPoint,
	                          bool bClearPath = true) const;
	bool create_straight_path(u32 start_vertex_id, const Fvector2& start_point, const Fvector2& finish_point,
	                          xr_vector<Fvector>& tpaOutputPoints, xr_vector<u32>& tpaOutputNodes, bool bAddFirstPoint,
	                          bool bClearPath = true) const;
	template <bool bAssignY, typename T>
	IC bool create_straight_path(u32 start_vertex_id, const Fvector2& start_point, const Fvector2& finish_point,
	                             xr_vector<T>& tpaOutputPoints, const T& example, bool bAddFirstPoint,
	                             bool bClearPath = true) const;
	template <typename T>
	IC void assign_y_values(xr_vector<T>& path);
	template <typename P>
	IC void iterate_vertices(const Fvector& min_position, const Fvector& max_position, const P& predicate) const;
	// The same vertices in the same order, without those whose z lies outside [z_min, z_max]
	template <typename P>
	IC void iterate_vertices(const Fvector& min_position, const Fvector& max_position, float z_min, float z_max,
	                         const P& predicate) const;
	IC bool check_vertex_in_direction(u32 start_vertex_id, const Fvector2& start_position, u32 finish_vertex_id) const;
	IC u32 check_position_in_direction(u32 start_vertex_id, const Fvector2& start_position,
	                                   const Fvector2& finish_position) const;
	bool check_vertex_in_direction_slow(u32 start_vertex_id, const Fvector2& start_position,
	                                    u32 finish_vertex_id) const;
	u32 check_position_in_direction_slow(u32 start_vertex_id, const Fvector2& start_position,
	                                     const Fvector2& finish_position) const;
	IC Fvector v3d(const Fvector2& vector2d) const;
	IC Fvector2 v2d(const Fvector& vector3d) const;
	IC bool valid_vertex_position(const Fvector& position) const;
	bool neighbour_in_direction(const Fvector& direction, u32 start_vertex_id) const;
	void nearby_vertices(const Fvector &position, float radius, xr_vector<CVertex *> &res) const;


#ifdef DEBUG
#	ifndef AI_COMPILER
private:
	//ref_shader			sh_debug;
	debug_shader			sh_debug;

private:
	int					m_current_level_id;
	bool				m_current_actual;
	Fvector				m_current_center;
	Fvector				m_current_radius;

public:
			void		setup_current_level		(const int &level_id);

private:
			Fvector		convert_position		(const Fvector &position);
			void		draw_edge				(const int &vertex_id0, const int &vertex_id1);
			void		draw_vertex				(const int &vertex_id);
			void		draw_stalkers			(const int &vertex_id);
			void		draw_objects			(const int &vertex_id);
			void		update_current_info		();

private:
			void		draw_nodes				();
			void		draw_restrictions		();
			void		draw_covers				();
			void		draw_game_graph			();
			void		draw_objects			();
			void		draw_debug_node			();

public:
			void		render					();
#	endif
#endif
};

IC bool operator<(const CLevelGraph::CVertex& vertex, const u32& vertex_xz);
IC bool operator>(const CLevelGraph::CVertex& vertex, const u32& vertex_xz);
IC bool operator==(const CLevelGraph::CVertex& vertex, const u32& vertex_xz);
IC bool operator<(const u32& vertex_xz, const CLevelGraph::CVertex& vertex);
IC bool operator>(const u32& vertex_xz, const CLevelGraph::CVertex& vertex);
IC bool operator==(const u32& vertex_xz, const CLevelGraph::CVertex& vertex);

#ifdef DEBUG
#	ifndef AI_COMPILER
		extern BOOL	g_bDebugNode;
		extern u32	g_dwDebugNodeSource;
		extern u32	g_dwDebugNodeDest;
#	endif
#endif

#include "level_graph_inline.h"
#include "level_graph_vertex_inline.h"
