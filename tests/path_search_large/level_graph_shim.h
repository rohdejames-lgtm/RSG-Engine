// Stands in for level_graph.h: the members of CLevelGraph that the path search uses. Their code is the engine's,
// cut out of level_graph_inline.h by run.ps1
#pragma once
#include "level_graph_space.h"
#include "path_batch.h"
class CLevelGraph
{
public:
	typedef LevelGraph::CPosition CPosition;
	typedef LevelGraph::CHeader CHeader;
	typedef LevelGraph::CVertex CVertex;
	typedef u32 const_iterator;

	CHeader* m_header;
	CVertex* m_nodes;
	xr_vector<bool> m_access_mask;
	u32 m_row_length;
	u32 m_sorted_begin;

	void create(void* file)
	{
		m_header = (CHeader*)file;
		m_nodes = (CVertex*)((char*)file + sizeof(CHeader));
		m_row_length = iFloor((header().box().max.z - header().box().min.z) / header().cell_size() + 1.501f);
		m_access_mask.assign(header().vertex_count(), true);
#ifdef SORTED_BEGIN
		m_sorted_begin = find_sorted_begin(); // as in the constructor of the engine
#endif
	}
	IC const CHeader& header() const;
#include "graph_large.inc"
	ICF bool valid_vertex_id(u32 vertex_id) const;
	IC u32 row_length() const;
	ICF CVertex* vertex(u32 vertex_id) const;
	IC void unpack_xz(const CPosition& vertex_position, u32& x, u32& z) const;
	IC void unpack_xz(const CPosition& vertex_position, int& x, int& z) const;
	IC void unpack_xz(const CPosition& vertex_position, float& x, float& z) const;
	template <typename T> IC void unpack_xz(const CVertex& vertex, T& x, T& z) const;
	template <typename T> IC void unpack_xz(const CVertex* vertex, T& x, T& z) const;
	IC const Fvector vertex_position(const CPosition& source_position) const;
	const Fvector vertex_position(const CVertex* v) const { return vertex_position(v->position()); }
	IC void begin(const CVertex& vertex, const_iterator& begin, const_iterator& end) const;
	IC void begin(const CVertex* vertex, const_iterator& begin, const_iterator& end) const;
	IC u32 value(const CVertex& vertex, const_iterator& i) const;
	IC u32 value(const CVertex* vertex, const_iterator& i) const;
	IC bool is_accessible(const u32 vertex_id) const;
};
#include "graph_functions.inc"
