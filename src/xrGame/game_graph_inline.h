////////////////////////////////////////////////////////////////////////////
//	Module 		: game_graph_inline.h
//	Created 	: 18.02.2003
//  Modified 	: 13.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Game graph inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

IC bool CGameGraph::readable_version(const u32 version)
{
	return version == XRAI_CURRENT_VERSION || version == XRAI_LARGE_VERSION || version == XRAI_WIDE_VERSION;
}

IC void CGameGraph::init()
{
	m_converted = nullptr;
	m_current_level_some_vertex_id = _GRAPH_ID(-1);
	m_current_level_cross_table = nullptr;
	m_joined_table = nullptr;
	m_level_table_file = nullptr;
	m_level_table_cells = nullptr;
}

IC void CGameGraph::load(IReader& stream)
{
	m_header.load(&stream);
	R_ASSERT2(readable_version(header().version()), "Graph version mismatch!");
	R_ASSERT2(header().vertex_count() <= xr_wide_id_max + 1, "Too many game graph vertices");
	m_enabled.assign(header().vertex_count(), true);

	const u32 vertex_count = header().vertex_count();
	const u32 edge_count = header().edge_count();
	const u8* const start = (const u8*)stream.pointer();
	if (header().version() == XRAI_WIDE_VERSION)
	{
		m_nodes = (const CVertex*)start;
		m_edges = (const CEdge*)(m_nodes + vertex_count);
		m_points = (const CLevelPoint*)(m_edges + edge_count);
		m_cross_tables = m_points + header().death_point_count();
		return;
	}

	const auto* old_vertices = (const GameGraph::SVertex10*)start;
	const auto* old_edges = (const GameGraph::SEdge10*)(old_vertices + vertex_count);
	m_points = (const CLevelPoint*)(old_edges + edge_count);
	m_cross_tables = m_points + header().death_point_count();

	m_converted = xr_malloc(vertex_count * sizeof(CVertex) + edge_count * sizeof(CEdge) + 1);
	auto* vertices = (CVertex*)m_converted;
	auto* edges = (CEdge*)(vertices + vertex_count);
	const u32 edges_start = vertex_count * sizeof(GameGraph::SVertex10);
	const u32 points_start = edges_start + edge_count * sizeof(GameGraph::SEdge10);
	for (u32 i = 0; i < vertex_count; ++i)
	{
		const GameGraph::SVertex10& from = old_vertices[i];
		CVertex& to = vertices[i];
		to.tLocalPoint = from.tLocalPoint;
		to.tGlobalPoint = from.tGlobalPoint;
		to.tNodeID = from.tNodeID;
		to.dwEdgeIndex = (from.dwEdgeOffset - edges_start) / sizeof(GameGraph::SEdge10);
		to.dwPointIndex = (from.dwPointOffset - points_start) / sizeof(CLevelPoint);
		for (u32 j = 0; j < GameGraph::LOCATION_TYPE_COUNT; ++j)
			to.tVertexTypes[j] = from.tVertexTypes[j];
		to.tLevelID = from.tLevelID;
		to.tNeighbourCount = from.tNeighbourCount;
		to.tDeathPointCount = from.tDeathPointCount;
		to.tReserved = 0;
	}
	for (u32 i = 0; i < edge_count; ++i)
	{
		edges[i].m_vertex_id = old_edges[i].m_vertex_id;
		edges[i].m_path_distance = old_edges[i].m_path_distance;
	}
	m_nodes = vertices;
	m_edges = edges;
}

#ifdef AI_COMPILER
IC CGameGraph::CGameGraph									(LPCSTR file_name, u32 current_version)
{
	init							();
	m_reader						= FS.r_open(file_name);
	VERIFY							(m_reader);
	load							(*m_reader);
}
#endif // AI_COMPILER

IC CGameGraph::CGameGraph(const IReader& _stream)
{
	init();
	load(const_cast<IReader&>(_stream));
}

IC CGameGraph::CGameGraph(const CHeader& header, const CVertex* nodes, const CEdge* edges, const CLevelPoint* points, const void* cross_tables)
{
	init();
	m_header = header;
	m_nodes = nodes;
	m_edges = edges;
	m_points = points;
	m_cross_tables = cross_tables;
	m_enabled.assign(this->header().vertex_count(), true);
}

IC void CGameGraph::close_level_table()
{
	xr_delete(m_current_level_cross_table);
	xr_free(m_joined_table);
	if (m_level_table_cells)
		m_level_table_cells->close();
	m_level_table_cells = nullptr;
	if (m_level_table_file)
		FS.r_close(m_level_table_file);
	m_level_table_file = nullptr;
}

IC CGameGraph::~CGameGraph()
{
	close_level_table();
	xr_free(m_converted);
#ifdef AI_COMPILER
	FS.r_close					(m_reader);
#endif // AI_COMPILER
}

IC const CGameLevelCrossTable::CHeader* CGameGraph::cross_table_header(const void* table)
{
	const u32 size = *(const u32*)table;
	return size > sizeof(u32) ? (const CGameLevelCrossTable::CHeader*)((const u8*)table + sizeof(u32)) : nullptr;
}

IC const void* CGameGraph::next_cross_table(const void* table)
{
	return (const u8*)table + *(const u32*)table;
}

IC const CGameGraph::CHeader& CGameGraph::header() const
{
	return (m_header);
}

IC bool CGameGraph::mask(const svector<_LOCATION_ID, GameGraph::LOCATION_TYPE_COUNT>& M,
                         const _LOCATION_ID E[GameGraph::LOCATION_TYPE_COUNT]) const
{
	for (int i = 0; i < GameGraph::LOCATION_TYPE_COUNT; ++i)
		if ((M[i] != E[i]) && (255 != M[i]))
			return (false);
	return (true);
}

IC bool CGameGraph::mask(const _LOCATION_ID M[GameGraph::LOCATION_TYPE_COUNT],
                         const _LOCATION_ID E[GameGraph::LOCATION_TYPE_COUNT]) const
{
	for (int i = 0; i < GameGraph::LOCATION_TYPE_COUNT; ++i)
		if ((M[i] != E[i]) && (255 != M[i]))
			return (false);
	return (true);
}

IC float CGameGraph::distance(const _GRAPH_ID tGraphID0, const _GRAPH_ID tGraphID1) const
{
	const_iterator i, e;
	begin(tGraphID0, i, e);
	for (; i != e; ++i)
		if (value(tGraphID0, i) == tGraphID1)
			return (edge_weight(i));
	R_ASSERT2(false, "There is no proper graph point neighbour!");
	return (_GRAPH_ID(-1));
}

IC bool CGameGraph::accessible(u32 const vertex_id) const
{
	VERIFY(valid_vertex_id(vertex_id));
	return (m_enabled[vertex_id]);
}

IC void CGameGraph::accessible(u32 const vertex_id, bool value) const
{
	VERIFY(valid_vertex_id(vertex_id));
	m_enabled[vertex_id] = value;
}

IC bool CGameGraph::valid_vertex_id(u32 const vertex_id) const
{
	// 65535 is the invalid id. A graph that goes on beyond it holds a copy of vertex 65534 there
	return (vertex_id < header().vertex_count() && vertex_id != xr_wide_id_invalid);
}

IC void CGameGraph::begin(u32 const vertex_id, const_iterator& start, const_iterator& end) const
{
	const CVertex* object = vertex(vertex_id);
	end = (start = m_edges + object->edge_index()) + object->edge_count();
}

IC CGameGraph::_GRAPH_ID CGameGraph::value(u32 const vertex_id, const_iterator& i) const
{
	return (i->vertex_id());
}

IC const float& CGameGraph::edge_weight(const_iterator i) const
{
	return (i->distance());
}

IC const CGameGraph::CVertex* CGameGraph::vertex(u32 const vertex_id) const
{
	return (m_nodes + vertex_id);
}

IC const u8& CGameGraph::CHeader::version() const
{
	return (m_version);
}

IC GameGraph::_LEVEL_ID GameGraph::CHeader::level_count() const
{
	VERIFY(m_levels.size() < (u32(1) << (8*sizeof(GameGraph::_LEVEL_ID))));
	return ((GameGraph::_LEVEL_ID)m_levels.size());
}

IC const u32& GameGraph::CHeader::vertex_count() const
{
	return (m_vertex_count);
}

IC const u32& GameGraph::CHeader::edge_count() const
{
	return (m_edge_count);
}

IC const u32& GameGraph::CHeader::death_point_count() const
{
	return (m_death_point_count);
}

IC const GameGraph::LEVEL_MAP& GameGraph::CHeader::levels() const
{
	return (m_levels);
}

IC const GameGraph::SLevel& GameGraph::CHeader::level(const _LEVEL_ID& id) const
{
	LEVEL_MAP::const_iterator I = levels().find(id);
	if (I == levels().end())
	{
		R_ASSERT2(false, make_string("there is no specified level in the game graph : %d", id));
	}
	return ((*I).second);
}

IC const GameGraph::SLevel& GameGraph::CHeader::level(LPCSTR level_name) const
{
	LEVEL_MAP::const_iterator I = levels().begin();
	LEVEL_MAP::const_iterator E = levels().end();
	for (; I != E; ++I)
		if (!xr_strcmp((*I).second.name(), level_name))
			return ((*I).second);

#ifdef DEBUG
	Msg							("! There is no specified level %s in the game graph!",level_name);
	return						(levels().begin()->second);
#else
	R_ASSERT3(false, "There is no specified level in the game graph!", level_name);
	NODEFAULT;
#endif
}

IC const GameGraph::SLevel* GameGraph::CHeader::level(LPCSTR level_name, bool) const
{
	LEVEL_MAP::const_iterator I = levels().begin();
	LEVEL_MAP::const_iterator E = levels().end();
	for (; I != E; ++I)
		if (!xr_strcmp((*I).second.name(), level_name))
			return (&(*I).second);

	return (0);
}

IC const xrGUID& CGameGraph::CHeader::guid() const
{
	return (m_guid);
}

IC const Fvector& GameGraph::CVertex::level_point() const
{
	return (tLocalPoint);
}

IC const Fvector& GameGraph::CVertex::game_point() const
{
	return (tGlobalPoint);
}

IC GameGraph::_LEVEL_ID GameGraph::CVertex::level_id() const
{
	return (tLevelID);
}

IC u32 GameGraph::CVertex::level_vertex_id() const
{
	return (tNodeID);
}

IC const u8* GameGraph::CVertex::vertex_type() const
{
	return (tVertexTypes);
}

IC const u8& GameGraph::CVertex::edge_count() const
{
	return (tNeighbourCount);
}

IC const u8& GameGraph::CVertex::death_point_count() const
{
	return (tDeathPointCount);
}

IC const u32& GameGraph::CVertex::edge_index() const
{
	return (dwEdgeIndex);
}

IC const u32& GameGraph::CVertex::death_point_index() const
{
	return (dwPointIndex);
}

IC bool CGameGraph::nearest_vertex(const _LEVEL_ID level_id, const Fvector& level_point, u32& vertex_id, float& distance) const
{
	distance = flt_max;
	vertex_id = u32(-1);
	for (u32 i = 0, n = header().vertex_count(); i < n; ++i)
	{
		const CVertex* candidate = vertex(i);
		if (candidate->level_id() != level_id)
			continue;
		const float current = candidate->level_point().distance_to(level_point);
		if (current >= distance)
			continue;
		distance = current;
		vertex_id = i;
	}
	return vertex_id != u32(-1);
}

IC GameGraph::_GRAPH_ID GameGraph::CEdge::vertex_id() const
{
	return (m_vertex_id);
}

IC const float& GameGraph::CEdge::distance() const
{
	return (m_path_distance);
}

IC void CGameGraph::begin_spawn(u32 const vertex_id, const_spawn_iterator& start, const_spawn_iterator& end) const
{
	const CVertex* object = vertex(vertex_id);
	start = m_points + object->death_point_index();
	end = start + object->death_point_count();
}

IC void CGameGraph::set_invalid_vertex(_GRAPH_ID& vertex_id) const
{
	vertex_id = _GRAPH_ID(-1);
	VERIFY(!valid_vertex_id(vertex_id));
}

IC GameGraph::_GRAPH_ID CGameGraph::vertex_id(const CGameGraph::CVertex* vertex) const
{
	VERIFY(valid_vertex_id(_GRAPH_ID(vertex - m_nodes)));
	return (_GRAPH_ID(vertex - m_nodes));
}

IC const GameGraph::_GRAPH_ID& CGameGraph::current_level_vertex() const
{
	VERIFY(valid_vertex_id(m_current_level_some_vertex_id));
	return (m_current_level_some_vertex_id);
}

IC void GameGraph::SLevel::load(IReader* reader)
{
	reader->r_stringZ(m_name);
	reader->r_fvector3(m_offset);
	reader->r(&m_id, sizeof(m_id));
	reader->r_stringZ(m_section);
	reader->r(&m_guid, sizeof(m_guid));
}

IC void GameGraph::SLevel::save(IWriter* writer)
{
	writer->w_stringZ(m_name);
	writer->w_fvector3(m_offset);
	writer->w(&m_id, sizeof(m_id));
	writer->w_stringZ(m_section);
	writer->w(&m_guid, sizeof(m_guid));
}

IC void GameGraph::CHeader::load(IReader* reader)
{
	reader->r(&m_version, sizeof(m_version));
	m_vertex_count = m_version == XRAI_WIDE_VERSION ? reader->r_u32() : reader->r_u16();
	reader->r(&m_edge_count, sizeof(m_edge_count));
	reader->r(&m_death_point_count, sizeof(m_death_point_count));
	reader->r(&m_guid, sizeof(m_guid));

	u32 level_count = reader->r_u8();

	m_levels.clear();
	for (u32 i = 0; i < level_count; ++i)
	{
		SLevel l_tLevel;
		l_tLevel.load(reader);
		m_levels.insert(mk_pair(l_tLevel.id(), l_tLevel));
	}
}

IC void GameGraph::CHeader::save(IWriter* writer)
{
	writer->w_u8(u8(XRAI_WIDE_VERSION)); // the only form that is written
	writer->w_u32(m_vertex_count);
	writer->w(&m_edge_count, sizeof(m_edge_count));
	writer->w(&m_death_point_count, sizeof(m_death_point_count));
	writer->w(&m_guid, sizeof(m_guid));

	VERIFY(m_levels.size() < u32((1) << (8*sizeof(u8))));
	writer->w_u8((u8)m_levels.size());

	LEVEL_MAP::iterator I = m_levels.begin();
	LEVEL_MAP::iterator E = m_levels.end();
	for (; I != E; ++I)
		(*I).second.save(writer);
}

IC void CGameGraph::set_current_level(u32 const level_id)
{
	close_level_table();
	const void* table = m_cross_tables;
	GameGraph::LEVEL_MAP::const_iterator I = header().levels().begin();
	GameGraph::LEVEL_MAP::const_iterator E = header().levels().end();
	for (u32 index = 0; I != E; ++I, ++index)
	{
		if (level_id != (*I).first)
		{
			if (m_level_tables.empty())
				table = next_cross_table(table);
			continue;
		}

		if (!m_level_tables.empty())
		{
			m_current_level_cross_table = level_table_in_file(index);
			if (m_current_level_cross_table)
				break;
			table = joined_level_table(index, m_joined_table);
		}
		if (const auto* table_header = cross_table_header(table))
			m_current_level_cross_table = xr_new<CGameLevelCrossTable>(table_header);
		else
			open_level_table((*I).second);
		break;
	}

	VERIFY(m_current_level_cross_table);

	m_current_level_some_vertex_id = _GRAPH_ID(-1);
	for (u32 i = 0, n = header().vertex_count(); i < n; ++i)
	{
		if (level_id != vertex(i)->level_id())
			continue;

		m_current_level_some_vertex_id = i;
		break;
	}

	VERIFY(valid_vertex_id(m_current_level_some_vertex_id));
}

IC const CGameLevelCrossTable& CGameGraph::cross_table() const
{
	VERIFY(m_current_level_cross_table);
	return (*m_current_level_cross_table);
}

IC void CGameGraph::save(IWriter& stream)
{
	m_header.save(&stream);
	stream.w(m_nodes, header().vertex_count() * sizeof(CVertex));
	stream.w(m_edges, header().edge_count() * sizeof(CEdge));
	stream.w(m_points, header().death_point_count() * sizeof(CLevelPoint));

	if (!m_level_tables.empty())
	{
		save_joined_tables(stream);
		return;
	}

	const void* table = m_cross_tables;
	for (u32 i = 0, n = header().levels().size(); i < n; ++i, table = next_cross_table(table))
		stream.w(table, *(const u32*)table);
}
