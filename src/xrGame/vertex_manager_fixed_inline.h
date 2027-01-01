////////////////////////////////////////////////////////////////////////////
//	Module 		: vertex_manager_fixed_inline.h
//	Created 	: 21.03.2002
//  Modified 	: 01.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Fixed vertex manager inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#define TEMPLATE_SPECIALIZATION \
	template <\
		typename _path_id_type,\
		typename _index_type\
	>\
	template <\
		template <typename _T> class _vertex,\
		template <typename _T1, typename _T2> class _index_vertex,\
		typename _data_storage\
	>

#define CFixedVertexManager	CVertexManagerFixed<_path_id_type,_index_type>::CDataStorage<_vertex,_index_vertex,_data_storage>

TEMPLATE_SPECIALIZATION
IC CFixedVertexManager::CDataStorage(const u32 vertex_count) :
	inherited(vertex_count)
{
	m_current_path_id = _path_id_type(0);
	// a tile number has 16 bits; 65535 tiles are 2.1 billion vertices
	m_tile_count = _min(_max(u32((u64(vertex_count) + tile_size - 1) >> tile_shift), u32(1)), u32(65535));
	m_tiles_real = 0;
	m_full = false;
	ZeroMemory((void*)&m_closed, sizeof(m_closed));

	m_tile_of = xr_alloc<u16>(page_count);
	ZeroMemory(m_tile_of, page_count * sizeof(u16));

	m_indexes = (CGraphIndexVertex*)VirtualAlloc(0, size_t(m_tile_count + 1) * tile_bytes, MEM_RESERVE, PAGE_READWRITE);
	if (!m_indexes || !VirtualAlloc(m_indexes, tile_bytes, MEM_COMMIT, PAGE_READWRITE))
		Debug.fatal(DEBUG_INFO, "No memory for the path search: %u vertices", vertex_count);
	for (u32 i = 0; i < u32(tile_size); ++i)
		m_indexes[i].m_vertex = &m_closed;
}

TEMPLATE_SPECIALIZATION
CFixedVertexManager::~CDataStorage()
{
	VirtualFree(m_indexes, 0, MEM_RELEASE);
	xr_free(m_tile_of);
}

TEMPLATE_SPECIALIZATION
IC void CFixedVertexManager::init()
{
	inherited::init();
	for (u32 i = 0, n = m_pages.size(); i < n; ++i)
		m_tile_of[m_pages[i]] = 0;
	m_pages.clear();
	m_full = false;

	// what earlier searches left in the tiles has an older number and so is not visited
	++m_current_path_id;
	if (!m_current_path_id)
	{
		// once in 4 billion searches
		ZeroMemory((void*)(m_indexes + tile_size), size_t(m_tiles_real) * tile_bytes);
		++m_current_path_id;
	}
}

TEMPLATE_SPECIALIZATION
void CFixedVertexManager::give_tile(const u32 page)
{
	// cannot be: is_visited() says yes for a page that gets none, and a new search has all tiles free
	R_ASSERT2(!m_full, "The path search has no search tile left");

	m_pages.push_back(page);
	const u32 tile = m_pages.size();
	if (tile > m_tiles_real)
	{
		// zero already
		if (!VirtualAlloc(m_indexes + size_t(tile) * tile_size, tile_bytes, MEM_COMMIT, PAGE_READWRITE))
			Debug.fatal(DEBUG_INFO, "No memory for the path search: tile %u of %u", tile, m_tile_count);
		m_tiles_real = tile;
	}
	m_tile_of[page] = u16(tile);
	m_full = (tile == m_tile_count);
}

TEMPLATE_SPECIALIZATION
IC typename CFixedVertexManager::CGraphIndexVertex&CFixedVertexManager::entry(const u32 vertex_id) const
{
	return (m_indexes[(size_t(m_tile_of[vertex_id >> tile_shift]) << tile_shift) + (vertex_id & (tile_size - 1))]);
}

TEMPLATE_SPECIALIZATION
IC bool CFixedVertexManager::is_opened(const CGraphVertex& vertex) const
{
	return (!!vertex.opened());
}

TEMPLATE_SPECIALIZATION
IC bool CFixedVertexManager::is_visited(const _index_type& vertex_id) const
{
	if (entry(vertex_id).m_path_id == m_current_path_id)
		return (true);
	return (m_full && !m_tile_of[u32(vertex_id) >> tile_shift]);
}

TEMPLATE_SPECIALIZATION
IC bool CFixedVertexManager::is_closed(const CGraphVertex& vertex) const
{
	return (is_visited(vertex.index()) && !is_opened(vertex));
}

TEMPLATE_SPECIALIZATION
IC typename CFixedVertexManager::CGraphVertex&CFixedVertexManager::get_node(const _index_type& vertex_id) const
{
	VERIFY(is_visited(vertex_id));
	return (*entry(vertex_id).m_vertex);
}

TEMPLATE_SPECIALIZATION
IC typename CFixedVertexManager::CGraphVertex&CFixedVertexManager::create_vertex(
	CGraphVertex& vertex, const _index_type& vertex_id)
{
	const u32 page = u32(vertex_id) >> tile_shift;
	if (!m_tile_of[page])
		give_tile(page);
	CGraphIndexVertex& index = entry(vertex_id);
	index.m_vertex = &vertex;
	index.m_path_id = m_current_path_id;
	vertex._index = vertex_id;
	return (vertex);
}

TEMPLATE_SPECIALIZATION
IC void CFixedVertexManager::add_opened(CGraphVertex& vertex)
{
	vertex._opened = 1;
}

TEMPLATE_SPECIALIZATION
IC void CFixedVertexManager::add_closed(CGraphVertex& vertex)
{
	vertex._opened = 0;
}

TEMPLATE_SPECIALIZATION
IC typename CFixedVertexManager::_path_id_type CFixedVertexManager::current_path_id() const
{
	return (m_current_path_id);
}

#undef TEMPLATE_SPECIALIZATION
#undef CFixedVertexManager
