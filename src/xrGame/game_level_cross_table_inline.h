////////////////////////////////////////////////////////////////////////////
//	Module 		: game_level_cross_table_inline.h
//	Created 	: 20.02.2003
//  Modified 	: 13.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Cross table between game and level graphs inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#ifdef AI_COMPILER
IC CGameLevelCrossTable::CGameLevelCrossTable(LPCSTR fName)
{
	m_tpCrossTableVFS	= FS.r_open(fName);
	R_ASSERT2			(m_tpCrossTableVFS,"Can't open cross table!");
	
	IReader				*chunk = m_tpCrossTableVFS->open_chunk(CROSS_TABLE_CHUNK_VERSION);
	R_ASSERT2			(chunk,"Cross table is corrupted!");
	chunk->r			(&m_tCrossTableHeader,sizeof(m_tCrossTableHeader));
	chunk->close		();
	
	R_ASSERT2(readable_version(m_tCrossTableHeader.version()), "Cross table version mismatch!");
	m_wide = m_tCrossTableHeader.version() == XRAI_WIDE_VERSION;

	m_chunk				= m_tpCrossTableVFS->open_chunk(CROSS_TABLE_CHUNK_DATA);
	R_ASSERT2			(m_chunk,"Cross table is corrupted!");
	m_tpaCrossTable		= m_chunk->pointer();
}
#endif // AI_COMPILER

IC bool CGameLevelCrossTable::readable_version(const u32 version)
{
	return version == XRAI_CURRENT_VERSION || version == XRAI_LARGE_VERSION || version == XRAI_WIDE_VERSION;
}

IC u32 CGameLevelCrossTable::cell_size(const u32 version)
{
	return version == XRAI_WIDE_VERSION ? sizeof(CCell) : sizeof(SCell10);
}

IC CGameLevelCrossTable::CGameLevelCrossTable(const CHeader& header, const void* cells)
{
	m_tCrossTableHeader = header;
	R_ASSERT2(readable_version(header.version()), "Cross table version mismatch!");
	m_wide = header.version() == XRAI_WIDE_VERSION;
	m_tpaCrossTable = cells;
}

IC CGameLevelCrossTable::CGameLevelCrossTable(const void* buffer)
	: CGameLevelCrossTable(*(const CHeader*)buffer, (const u8*)buffer + sizeof(CHeader))
{
}

IC CGameLevelCrossTable::CGameLevelCrossTable(const void* buffer, const u32* vertex_map, const u32 vertex_map_size, const xrGUID& game_guid)
	: CGameLevelCrossTable(buffer)
{
	m_tCrossTableHeader.dwVersion = XRAI_WIDE_VERSION; // m_wide keeps the form of the cells
	m_tCrossTableHeader.m_game_guid = game_guid;
	m_vertex_map = vertex_map;
	m_vertex_map_size = vertex_map_size;
}

IC CGameLevelCrossTable::CGameLevelCrossTable(const xrGUID& level_guid, const xrGUID& game_guid, const u32 game_vertex_count,
                                              const SPoint& anywhere)
{
	m_tCrossTableHeader.dwVersion = XRAI_WIDE_VERSION;
	m_tCrossTableHeader.dwNodeCount = 0;
	m_tCrossTableHeader.dwGraphPointCount = game_vertex_count;
	m_tCrossTableHeader.m_level_guid = level_guid;
	m_tCrossTableHeader.m_game_guid = game_guid;
	m_wide = true;
	m_tpaCrossTable = nullptr;
	m_pages = std::make_shared<SPages>();
	m_pages->far_points.assign(PAGE_COUNT, anywhere);
	m_pages->loaded.resize(PAGE_COUNT);
}

IC void CGameLevelCrossTable::set_far_point(const u32 page, const SPoint& point)
{
	m_pages->far_points[page & (PAGE_COUNT - 1)] = point;
}

IC void CGameLevelCrossTable::load_page(const u32 page, xr_vector<SPoint>&& points, xr_vector<u8>&& nodes)
{
	R_ASSERT2(nodes.empty() || (nodes.size() == PAGE_NODES), "Cross table: a page with a wrong number of nodes");
	std::unique_ptr<SPage> loaded(new SPage());
	loaded->points = std::move(points);
	loaded->nodes = std::move(nodes);
	m_pages->loaded[page & (PAGE_COUNT - 1)] = std::move(loaded);
}

IC void CGameLevelCrossTable::drop_page(const u32 page)
{
	m_pages->loaded[page & (PAGE_COUNT - 1)].reset();
}

IC CGameLevelCrossTable::CCell CGameLevelCrossTable::page_vertex(const u32 level_vertex_id) const
{
	const u32 page = (level_vertex_id >> PAGE_SHIFT) & (PAGE_COUNT - 1), local = level_vertex_id & (PAGE_NODES - 1);
	const SPoint* point = &m_pages->far_points[page];
	if (const SPage* const loaded = m_pages->loaded[page].get())
	{
		const u32 place = loaded->nodes.empty() ? 0 : loaded->nodes[local];
		if (place < loaded->points.size())
			point = &loaded->points[place];
	}
	// world_ai::ground_place: pages of 128 m with 181 x 181 cells
	const float cell = 128.f / 181.f;
	const float x = (int(page >> 8) - 128) * 128.f + (float(local / 181) + .5f) * cell;
	const float z = (int(page & 255) - 128) * 128.f + (float(local % 181) + .5f) * cell;
	return (CCell(point->game_vertex_id, _sqrt(_sqr(point->x - x) + _sqr(point->z - z))));
}

IC CGameLevelCrossTable::~CGameLevelCrossTable()
{
};

IC CGameLevelCrossTable::CCell CGameLevelCrossTable::vertex(u32 level_vertex_id) const
{
	if (m_pages)
		return (page_vertex(level_vertex_id));

	VERIFY(level_vertex_id < header().level_vertex_count());
	CCell result;
	if (m_wide)
		result = static_cast<const CCell*>(m_tpaCrossTable)[level_vertex_id];
	else
	{
		const SCell10& cell = static_cast<const SCell10*>(m_tpaCrossTable)[level_vertex_id];
		result = CCell(cell.tGraphIndex, cell.fDistance);
	}
	// every cell was checked when the pack was joined; the size only guards against a node number outside of the level
	if (m_vertex_map && result.game_vertex_id() < m_vertex_map_size)
		result = CCell(m_vertex_map[result.game_vertex_id()], result.distance());
	return (result);
}

IC u32 CGameLevelCrossTable::CHeader::version() const
{
	return (dwVersion);
}

IC u32 CGameLevelCrossTable::CHeader::level_vertex_count() const
{
	return (dwNodeCount);
}

IC u32 CGameLevelCrossTable::CHeader::game_vertex_count() const
{
	return (dwGraphPointCount);
}

IC const xrGUID& CGameLevelCrossTable::CHeader::level_guid() const
{
	return (m_level_guid);
}

IC const xrGUID& CGameLevelCrossTable::CHeader::game_guid() const
{
	return (m_game_guid);
}

IC GameGraph::_GRAPH_ID CGameLevelCrossTable::CCell::game_vertex_id() const
{
	return (tGraphIndex);
}

IC float CGameLevelCrossTable::CCell::distance() const
{
	return (fDistance);
}

IC const CGameLevelCrossTable::CHeader& CGameLevelCrossTable::header() const
{
	return (m_tCrossTableHeader);
}
