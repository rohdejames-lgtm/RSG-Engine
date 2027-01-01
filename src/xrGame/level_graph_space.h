////////////////////////////////////////////////////////////////////////////
//	Module 		: level_graph_space.h
//	Created 	: 02.10.2001
//  Modified 	: 08.12.2004
//	Author		: Dmitriy Iassenev
//	Description : Level graph space
////////////////////////////////////////////////////////////////////////////

#pragma once

class CLevelGraph;
class CLevelGraphCheck;

namespace LevelGraph
{
	class CHeader : private hdrNODES
	{
	private:
		friend class CRenumbererConverter;
		friend class ::CLevelGraph;

		// The number of nodes in the file. Outside, ids are asked about with CLevelGraph::valid_vertex_id, and nodes
		// are gone through with for_cell and for_rect: ids of a tiled level have gaps
		ICF u32 vertex_count() const;

	public:
		ICF u32 version() const;
		ICF float cell_size() const;
		ICF float factor_y() const;
		ICF const Fbox& box() const;
		ICF const xrGUID& guid() const;
	};

	typedef NodePosition13 CPosition;

	// A node in memory. The files hold packed ones (versions 10 and 13), CLevelGraph expands them. Links are full 32-bit
	// ids; all ones: no link. All ones in xz: no such node (hole, unused id, page that is not loaded)
	class CVertex
	{
	private:
		friend class CRenumbererConverter;
		friend class ::CLevelGraph;
		friend class ::CLevelGraphCheck;

		u32 m_link[4];
		CPosition m_position;
		u16 m_plane;
		NodeCompressed::SCover m_high;
		NodeCompressed::SCover m_low;

	public:
		ICF u32 link(int i) const;
		ICF u16 high_cover(u8 index) const;
		ICF u16 low_cover(u8 index) const;
		ICF u16 plane() const;
		ICF const CPosition& position() const;
		ICF bool operator<(const LevelGraph::CVertex& vertex) const;
		ICF bool operator>(const LevelGraph::CVertex& vertex) const;
		ICF bool operator==(const LevelGraph::CVertex& vertex) const;
	};
	static_assert(sizeof(CVertex) == 28, "Unexpected level graph vertex size");

	struct SSegment
	{
		Fvector v1;
		Fvector v2;
	};

	struct SContour : public SSegment
	{
		Fvector v3;
		Fvector v4;
	};
};
