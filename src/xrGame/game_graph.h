////////////////////////////////////////////////////////////////////////////
//	Module 		: game_graph.h
//	Created 	: 18.02.2003
//  Modified 	: 13.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Game graph class
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "game_graph_space.h"
#include "script_export_space.h"
#include "game_level_cross_table.h"
#include <memory>

// 1: the cross table of a level from a pack is read in the file of the pack, 0: written anew into memory (as before)
extern int psPackTableInFile;

class CGameGraph
{
private:
	friend class CRenumbererConverter;
	friend class CGameGraphBuilder;

public:
	typedef GameGraph::_GRAPH_ID _GRAPH_ID;
	typedef GameGraph::_LEVEL_ID _LEVEL_ID;
	typedef GameGraph::_LOCATION_ID _LOCATION_ID;
	typedef GameGraph::SLevel SLevel;
	typedef GameGraph::CEdge CEdge;
	typedef GameGraph::CVertex CVertex;
	typedef GameGraph::CHeader CHeader;
	typedef GameGraph::CLevelPoint CLevelPoint;

public:
	typedef const CEdge* const_iterator;
	typedef const CLevelPoint* const_spawn_iterator;
	typedef xr_vector<CLevelPoint> LEVEL_POINT_VECTOR;
	typedef xr_vector<bool> ENABLED;

private:
	CHeader m_header;
#ifdef AI_COMPILER
	IReader							*m_reader;
#endif // AI_COMPILER
	const CVertex* m_nodes;
	const CEdge* m_edges;
	const CLevelPoint* m_points;
	void* m_converted; // vertices and edges of a graph of version 10 or 13 in the wide form
	mutable ENABLED m_enabled;
	_GRAPH_ID m_current_level_some_vertex_id;

private:
	// The table of a level in a graph with levels from packs, as the base spawn or the pack stores it
	struct SLevelTable
	{
		const void* data;
		xr_vector<u32> vertex_map; // pack vertex id -> vertex id of this graph; empty: the table is used as it is
		std::shared_ptr<const void> file; // keeps data open; null when it belongs to the base spawn
	};

	const void* m_cross_tables; // the first of the tables, see next_cross_table. nullptr with m_level_tables
	xr_vector<SLevelTable> m_level_tables; // in the order of the level ids; empty without levels from packs
	void* m_joined_table; // the current level's table in the ids of this graph, when it had to be remapped
	CGameLevelCrossTable* m_current_level_cross_table;
	IReader* m_level_table_file; // level.gct of the current level when the graph has no table for it
	IReader* m_level_table_cells;

public:
#ifdef AI_COMPILER
	IC 								CGameGraph				(LPCSTR file_name, u32 current_version = XRAI_CURRENT_VERSION);
#endif // AI_COMPILER

public:
	IC CGameGraph(const IReader& stream);
	// vertices, edges and death points in the wide form; cross_tables may live in a different buffer. None is
	// owned.
	IC CGameGraph(const CHeader& header, const CVertex* nodes, const CEdge* edges, const CLevelPoint* points, const void* cross_tables);
	IC static bool readable_version(u32 version);
	IC void save(IWriter& stream);

	// The tables follow each other in the order of the level ids, each with its own size in bytes (u32, the size
	// counted in) in front. A size of 4 is no table: it is in level.gct of the level. The table of a level
	// starts with CGameLevelCrossTable::CHeader.
	IC static const CGameLevelCrossTable::CHeader* cross_table_header(const void* table);
	IC static const void* next_cross_table(const void* table);
	IC const CGameLevelCrossTable& cross_table() const;

private:
	IC void load(IReader& stream);
	IC void init();
	IC void close_level_table();
	void open_level_table(const SLevel& level);
	// Entry index of m_level_tables in the ids of this graph. A remapped one is made in buffer (xr_free)
	const void* joined_level_table(u32 index, void*& buffer) const;
	// The same table read where it is, without a copy. nullptr when the entry needs no other ids or the setting is 0
	CGameLevelCrossTable* level_table_in_file(u32 index) const;
	void save_joined_tables(IWriter& stream) const;

public:
	CGameGraph(const CGameGraph&) = delete;
	CGameGraph& operator=(const CGameGraph&) = delete;
	IC virtual ~CGameGraph();
	IC const CHeader& header() const;
	IC bool mask(const svector<_LOCATION_ID, GameGraph::LOCATION_TYPE_COUNT>& M,
	             const _LOCATION_ID E[GameGraph::LOCATION_TYPE_COUNT]) const;
	IC bool mask(const _LOCATION_ID M[GameGraph::LOCATION_TYPE_COUNT],
	             const _LOCATION_ID E[GameGraph::LOCATION_TYPE_COUNT]) const;
	IC float distance(const _GRAPH_ID tGraphID0, const _GRAPH_ID tGraphID1) const;
	IC bool accessible(u32 vertex_id) const;
	IC void accessible(u32 vertex_id, bool value) const;
	IC bool valid_vertex_id(u32 vertex_id) const;
	IC void begin(u32 vertex_id, const_iterator& start, const_iterator& end) const;
	IC void begin_spawn(u32 vertex_id, const_spawn_iterator& start, const_spawn_iterator& end) const;
	IC _GRAPH_ID value(u32 vertex_id, const_iterator& i) const;
	IC const float& edge_weight(const_iterator i) const;
	IC const CVertex* vertex(u32 vertex_id) const;
	// Nearest vertex of level_id by level_point; false when the level has no vertices (distance is then
	// undefined).
	IC bool nearest_vertex(_LEVEL_ID level_id, const Fvector& level_point, u32& vertex_id, float& distance) const;
	IC void set_invalid_vertex(_GRAPH_ID& vertex_id) const;
	IC _GRAPH_ID vertex_id(const CVertex* vertex) const;
	IC void set_current_level(u32 level_id);
	IC const _GRAPH_ID& current_level_vertex() const;
DECLARE_SCRIPT_REGISTER_FUNCTION
};

#include "game_graph_inline.h"
