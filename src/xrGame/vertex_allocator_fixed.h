////////////////////////////////////////////////////////////////////////////
//	Module 		: vertex_allocator_fixed.h
//	Created 	: 21.03.2002
//  Modified 	: 27.02.2004
//	Author		: Dmitriy Iassenev
//	Description : Fixed vertex allocator
////////////////////////////////////////////////////////////////////////////

#pragma once

template <u32 reserved_vertex_count>
struct CVertexAllocatorFixed
{
	template <typename _vertex>
	class CDataStorage
	{
	public:
		typedef _vertex CGraphVertex;
		typedef typename CGraphVertex::_index_type _index_type;
		typedef xr_vector<CGraphVertex> VERTICES;

	protected:
		u32 m_vertex_count;
		VERTICES m_vertices;
		// A search over more vertices than reserved (a game graph beyond 65536 vertices) goes on in blocks of
		// the same size. A vertex never moves: the search keeps pointers. So the list holds pointers to the blocks:
		// a growing xr_vector copies its elements (xalloc::construct takes a const T&) and frees the old ones
		xr_vector<VERTICES*> m_more;

		CGraphVertex& create_more();

	public:
		IC CDataStorage();
		virtual ~CDataStorage();
		IC void init();
		IC u32 get_visited_node_count() const;
		IC CGraphVertex& create_vertex();
	};
};

#include "vertex_allocator_fixed_inline.h"
