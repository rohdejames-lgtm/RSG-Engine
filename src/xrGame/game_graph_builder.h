////////////////////////////////////////////////////////////////////////////
//	Module 		: game_graph_builder.h
//	Created 	: 16.09.2026
//	Description : Editable copy of a game graph that re-serializes into a spawn-chunk layout
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "game_graph.h"

// An open level pack. The graph built from it shares it, because the cross tables stay in the file.
struct SLevelPackFile
{
	string_path name; // full path
	u64 size;
	u64 time;
	IReader* file;
	IReader* graph_chunk;

	// takes over both readers
	SLevelPackFile(LPCSTR full_name, IReader* pack_file, IReader* pack_graph_chunk);
	~SLevelPackFile();
	SLevelPackFile(const SLevelPackFile&) = delete;
	SLevelPackFile& operator=(const SLevelPackFile&) = delete;
};
typedef std::shared_ptr<const SLevelPackFile> LEVEL_PACK_FILE;

class CGameGraphBuilder
{
public:
	struct SEdge
	{
		GameGraph::_GRAPH_ID vertex_id;
		float distance;
	};

	struct SVertex
	{
		GameGraph::CVertex data;
		xr_vector<SEdge> edges;
		xr_vector<GameGraph::CLevelPoint> points;
	};

	// One level's embedded cross table (CGameGraph::next_cross_table); vertex_map != nullptr means the cells are
	// pack-numbered and get remapped when the level becomes the current one or the graph is saved.
	struct SCrossTable
	{
		const void* data;
		const xr_vector<u32>* vertex_map;
		LEVEL_PACK_FILE file; // the pack, null for a table of the base
	};

private:
	friend class CGameGraph;

	GameGraph::CHeader m_header;
	xr_vector<SVertex> m_vertices;
	const void* m_cross_tables;
	xr_map<GameGraph::_LEVEL_ID, SCrossTable> m_level_cross_tables;
	u32 m_edge_count;
	bool m_dirty;
	bool m_appended;

private:
	static const void* level_cross_table(const CGameGraph& graph, GameGraph::_LEVEL_ID level_id);
	// The cells of a table that passed are not walked again in this session while the pack file stays the same.
	static const void* validate_cross_table(const CGameGraph& pack, const SLevelPackFile& file, GameGraph::_LEVEL_ID pack_level_id, string256& reason);
	// The table in the wide form with the graph ids of vertex_map, in a new buffer (xr_free)
	static const void* remap_cross_table(const void* data, const xr_vector<u32>& vertex_map, const xrGUID& game_guid, void*& buffer);
	static void clear_vertex_map(const CGameGraph& pack, GameGraph::_LEVEL_ID pack_level_id, xr_vector<u32>& vertex_map);
	// Room for count more vertices below xr_wide_id_max.
	bool has_room(u32 count) const;
	// The id of a new vertex. Id 65535 is the invalid one: it gets a copy of vertex 65534 without edges and points.
	u32 append_vertex(const SVertex& vertex);
	// Recomputes the weight of every edge between level_id and another level from the vertices' global points.
	u32 reweight_cross_edges(GameGraph::_LEVEL_ID level_id);

public:
	// nullptr when the version is not readable
	static CGameGraph* open_graph(IReader& stream);

	explicit CGameGraphBuilder(const CGameGraph& base);
	IC const GameGraph::CHeader& header() const { return m_header; }
	IC u32 vertex_count() const { return m_vertices.size(); }
	IC const SVertex& vertex(u32 vertex_id) const { return m_vertices[vertex_id]; }
	IC bool dirty() const { return m_dirty; }

	const GameGraph::SLevel* level(LPCSTR level_name) const;
	bool find_vertex(GameGraph::_LEVEL_ID level_id, const Fvector& level_point, float tolerance, u32& vertex_id, float& distance) const;
	bool has_edge(u32 from, u32 to) const;
	bool add_edge(u32 from, u32 to);
	bool add_edge(u32 from, u32 to, float distance);
	u32 remove_edge(u32 from, u32 to);
	u32 remove_level_edges(GameGraph::_LEVEL_ID level_a, GameGraph::_LEVEL_ID level_b);
	// Removes every edge between a vertex of level_id and a vertex of another level, both directions.
	u32 isolate_level(GameGraph::_LEVEL_ID level_id);
	u32 set_level_offset(GameGraph::_LEVEL_ID level_id, const Fvector& offset);

	// Appends pack level pack_level_id as level_id (name, section, guid from the pack header, offset as given) with
	// its vertices, death points and cross table. vertex_map is sized to the pack and receives the new ids of the
	// appended vertices (u32(-1) elsewhere); edges are added by append_edges. Needs the pack and vertex_map alive
	// until build() called.
	bool append_level(const CGameGraph& pack, const LEVEL_PACK_FILE& file, GameGraph::_LEVEL_ID pack_level_id, GameGraph::_LEVEL_ID level_id, const Fvector& offset, xr_vector<u32>& vertex_map, string256& reason);
	// Replaces a level the graph already has (same name) with the pack's build of it: graph points, AI nodes, death
	// points, intra-level edges, cross table and level GUID. The pack's vertices of the level take the level's
	// vertex ids in order (reused); pack vertices past them are appended (added); level vertices past the pack's
	// count stay as placeholders, copies of the level's first vertex with a one-way edge to it. Cross-level edges
	// keep their vertex ids and are reweighted. vertex_map as in append_level; level_id receives the level's id in
	// this graph. reused, added and placeholders are set on success only.
	bool substitute_level(const CGameGraph& pack, const LEVEL_PACK_FILE& file, GameGraph::_LEVEL_ID pack_level_id, xr_vector<u32>& vertex_map, GameGraph::_LEVEL_ID& level_id, u32& reused, u32& added, u32& placeholders, string256& reason);
	// AI node count of the level's cross table: in this graph, or in the given graph. 0 when there is none.
	u32 level_node_count(GameGraph::_LEVEL_ID level_id) const;
	static u32 level_node_count(const CGameGraph& graph, GameGraph::_LEVEL_ID level_id);
	// Adds the pack edges that touch an appended vertex, with the pack's weights. An endpoint on a level the base
	// already has is the nearest base vertex of that level to its level point. Returns edges added; no_level
	// counts edges to a level not installed, unresolved counts the rest.
	u32 append_edges(const CGameGraph& pack, const xr_vector<u32>& vertex_map, float tolerance, u32& no_level, u32& unresolved);

	// Lays vertices, edges and death points out into buffer (xr_malloc, caller owns) and returns a graph
	// over it. Without appended levels the graph keeps using the base cross tables. With them it notes where each
	// level's table is, in the base or in a pack file it keeps open. The current level alone gets a table with the ids
	// of the new graph and the base graph GUID: read in the file, or with psPackTableInFile 0 remapped into memory.
	CGameGraph* build(void*& buffer) const;
};
