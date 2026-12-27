////////////////////////////////////////////////////////////////////////////
//	Module 		: vertex_allocator_fixed_inline.h
//	Created 	: 21.03.2002
//  Modified 	: 27.02.2004
//	Author		: Dmitriy Iassenev
//	Description : Fixed vertex allocator inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#define TEMPLATE_SPECIALIZATION \
	template<u32 reserved_vertex_count>\
	template<typename _vertex>

#define CFixedVertexAllocator	CVertexAllocatorFixed<reserved_vertex_count>::CDataStorage<_vertex>

TEMPLATE_SPECIALIZATION
IC CFixedVertexAllocator::CDataStorage()
{
	u32 memory_usage = 0;
	u32 byte_count;

	byte_count = (reserved_vertex_count) * sizeof(CGraphVertex);
	//	m_vertices				= xr_alloc<CGraphVertex>(reserved_vertex_count);
	//	ZeroMemory				(m_vertices,byte_count);
	m_vertices.resize(reserved_vertex_count);
	memory_usage += byte_count;
}

TEMPLATE_SPECIALIZATION
CFixedVertexAllocator::~CDataStorage()
{
	//	xr_free					(m_vertices);
	for (u32 i = 0; i < m_more.size(); ++i)
		xr_delete(m_more[i]);
}

TEMPLATE_SPECIALIZATION
IC void CFixedVertexAllocator::init()
{
	m_vertex_count = 0;
	// The blocks of a long search on a large level are not kept for ever: every search space would
	// stay at its highest mark. The small allocators (solver, strings) are left as they were
	if (reserved_vertex_count >= 64 * 1024)
		while (m_more.size() > 8)
		{
			xr_delete(m_more.back());
			m_more.pop_back();
		}
}

TEMPLATE_SPECIALIZATION
IC u32 CFixedVertexAllocator::get_visited_node_count() const
{
	return (m_vertex_count);
}

TEMPLATE_SPECIALIZATION
IC typename CFixedVertexAllocator::CGraphVertex&CFixedVertexAllocator::create_vertex()
{
	if (m_vertex_count >= reserved_vertex_count)
		return (create_more());
	return (*(m_vertices.begin() + m_vertex_count++));
}

TEMPLATE_SPECIALIZATION
typename CFixedVertexAllocator::CGraphVertex&CFixedVertexAllocator::create_more()
{
	const u32 block = m_vertex_count / reserved_vertex_count - 1;
	if (block == m_more.size())
	{
		m_more.push_back(xr_new<VERTICES>(size_t(reserved_vertex_count)));
	}
	return ((*m_more[block])[m_vertex_count++ % reserved_vertex_count]);
}

#undef TEMPLATE_SPECIALIZATION
#undef CFixedVertexAllocator
