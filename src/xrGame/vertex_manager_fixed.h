////////////////////////////////////////////////////////////////////////////
//	Module 		: vertex_manager_fixed.h
//	Created 	: 21.03.2002
//  Modified 	: 01.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Fixed vertex manager
////////////////////////////////////////////////////////////////////////////

#pragma once

// The memory of a search: which vertices it has visited, and where their search vertex is.
//
// It is held in search tiles of 32768 entries. A table leads from the upper 17 bits of a vertex number (its page) to a
// tile. A page gets its tile when the search first makes a vertex in it, and all tiles are free again when the next
// search starts. So a vertex may have any number of 32 bits, and memory is taken from the system only for as many tiles
// as the widest search so far has used.
// There are as many tiles as the graph has pages (the constructor is given the number of vertices): a graph whose
// numbers run from 0 on never lacks one. Where pages can have higher numbers than that, the tiles may run out: the
// pages without one then count as visited and closed until the search ends.
template <
	typename _path_id_type,
	typename _index_type
>
struct CVertexManagerFixed
{
	template <template <typename _T> class T1>
	struct VertexManager
	{
		template <typename T2>
		struct _vertex : public T1<T2>
		{
			typedef _index_type _index_type;
			_index_type _index;
			_index_type _opened; // 0 or 1

			IC _index_type index() const
			{
				return (_index);
			}

			IC _index_type opened() const
			{
				return (_opened);
			}
		};
	};

	template <
		template <typename _T> class _vertex = CEmptyClassTemplate,
		template <typename _T1, typename _T2> class _index_vertex = CEmptyClassTemplate2,
		typename _data_storage = CBuilderAllocatorConstructor
	>
	class CDataStorage : public _data_storage::template CDataStorage<VertexManager<_vertex>::_vertex>
	{
	public:
		typedef typename _data_storage::template CDataStorage<
			VertexManager<_vertex>::_vertex
		> inherited;
		typedef typename inherited::CGraphVertex CGraphVertex;
		typedef typename CGraphVertex::_index_type _index_type;

#pragma pack(push,1)
		template <typename _path_id_type>
		struct SGraphIndexVertex : public _index_vertex<CGraphVertex, SGraphIndexVertex<_path_id_type>>
		{
			_path_id_type m_path_id;
			CGraphVertex* m_vertex;
		};
#pragma pack(pop)

		typedef _path_id_type _path_id_type;
		typedef SGraphIndexVertex<_path_id_type> CGraphIndexVertex;

		enum
		{
			tile_shift = 15,
			tile_size = 1 << tile_shift,
			page_count = 1 << (32 - tile_shift),
			tile_bytes = tile_size * sizeof(CGraphIndexVertex)
		};

	protected:
		_path_id_type m_current_path_id;
		u32 m_tile_count; // without tile 0
		u32 m_tiles_real; // tiles 1 to this one have memory
		bool m_full; // this search has used all tiles
		// The tiles side by side, address space for all of them. Tile 0 stands for "no tile": nothing in it is ever
		// visited, and each of its entries leads to m_closed
		CGraphIndexVertex* m_indexes;
		u16* m_tile_of; // for each page its tile
		xr_vector<u32> m_pages; // the pages with a tile; the first has tile 1, and so on
		CGraphVertex m_closed; // what get_node answers for a page that got no tile: closed, and no way to it is shorter

		IC CGraphIndexVertex& entry(const u32 vertex_id) const;
		void give_tile(u32 page);

	private:
		CDataStorage(const CDataStorage&);
		CDataStorage& operator=(const CDataStorage&);

	public:
		IC CDataStorage(const u32 vertex_count);
		virtual ~CDataStorage();
		IC void init();
		IC bool is_opened(const CGraphVertex& vertex) const;
		IC bool is_visited(const _index_type& vertex_id) const;
		IC bool is_closed(const CGraphVertex& vertex) const;
		IC CGraphVertex& get_node(const _index_type& vertex_id) const;
		IC CGraphVertex& create_vertex(CGraphVertex& vertex, const _index_type& vertex_id);
		IC void add_opened(CGraphVertex& vertex);
		IC void add_closed(CGraphVertex& vertex);
		IC _path_id_type current_path_id() const;
		// how many tiles there are, and how many the widest search so far has used
		IC u32 tile_count() const { return (m_tile_count); }
		IC u32 tiles_used() const { return (m_tiles_real); }
		// bytes taken for the tiles and their table
		IC size_t index_memory() const
		{
			return (size_t(m_tiles_real + 1) * tile_bytes + page_count * sizeof(u16));
		}
	};
};

#include "vertex_manager_fixed_inline.h"
