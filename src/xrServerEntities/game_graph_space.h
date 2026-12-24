////////////////////////////////////////////////////////////////////////////
//	Module 		: game_graph_space.h
//	Created 	: 18.02.2003
//  Modified 	: 11.12.2004
//	Author		: Dmitriy Iassenev
//	Description : Game graph namespace
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "associative_vector.h"

#ifdef XRGAME_EXPORTS
#	include "../xrEngine/xrLevel.h"
#else
#	include "../../xrEngine/xrLevel.h"
#endif

class CGameGraph;
class CGameGraphBuilder;

namespace GameGraph
{
	typedef xr_graph_id _GRAPH_ID; // 0xffff is no vertex (xrCore/wide_id.h)
	typedef u8 _LEVEL_ID;
	typedef u8 _LOCATION_ID;

	enum
	{
		LOCATION_TYPE_COUNT = 4,
		LOCATION_COUNT = (u32(1) << (8 * sizeof(_LOCATION_ID))),
	};

#ifdef AI_COMPILER
	struct
#else
	class
#endif
		SLevel
	{
		shared_str m_name;
		Fvector m_offset;
		_LEVEL_ID m_id;
		shared_str m_section;
		xrGUID m_guid;

	public:
		IC const shared_str& name() const
		{
			return (m_name);
		}

		IC const Fvector& offset() const
		{
			return (m_offset);
		}

		IC const _LEVEL_ID& id() const
		{
			return (m_id);
		}

		IC const shared_str& section() const
		{
			return (m_section);
		}

		IC const xrGUID& guid() const
		{
			return (m_guid);
		}

		IC void load(IReader* reader);
		IC void save(IWriter* writer);

		friend class ::CGameGraph;
		friend class ::CGameGraphBuilder;
	};

	typedef associative_vector<_LEVEL_ID, SLevel> LEVEL_MAP;

	// CEdge and CVertex are what version 14 stores and what the engine works with. The records of versions 10
	// and 13 are only read (CGameGraph::load)
#pragma pack(push,1)
	struct SEdge10
	{
		u16 m_vertex_id;
		float m_path_distance;
	};

	struct SVertex10
	{
		Fvector tLocalPoint;
		Fvector tGlobalPoint;
		u32 tLevelID:8;
		u32 tNodeID:24;
		u8 tVertexTypes[LOCATION_TYPE_COUNT];
		u32 dwEdgeOffset; // in bytes from the first vertex
		u32 dwPointOffset; // the same
		u8 tNeighbourCount;
		u8 tDeathPointCount;
	};

#ifdef AI_COMPILER
	struct
#else
	class
#endif
		CEdge
	{
		u32 m_vertex_id;
		float m_path_distance;
	public:
		IC _GRAPH_ID vertex_id() const;
		IC const float& distance() const;
		friend class ::CGameGraph;
		friend class ::CGameGraphBuilder;
	};

#ifdef AI_COMPILER
	struct
#else
	class
#endif
		CVertex
	{
		Fvector tLocalPoint;
		Fvector tGlobalPoint;
		u32 tNodeID;
		u32 dwEdgeIndex; // the first of its edges in the edge array
		u32 dwPointIndex; // the first of its points in the death point array
		u8 tVertexTypes[LOCATION_TYPE_COUNT];
		u8 tLevelID;
		u8 tNeighbourCount;
		u8 tDeathPointCount;
		u8 tReserved; // 0
	public:
		IC const Fvector& level_point() const;
		IC const Fvector& game_point() const;
		IC _LEVEL_ID level_id() const;
		IC u32 level_vertex_id() const;
		IC const u8* vertex_type() const;
		IC const u8& edge_count() const;
		IC const u32& edge_index() const;
		IC const u8& death_point_count() const;
		IC const u32& death_point_index() const;
		friend class ::CGameGraph;
		friend class ::CGameGraphBuilder;
	};

#ifdef AI_COMPILER
	struct
#else
	class
#endif
		CHeader
	{
		u8 m_version;
		u32 m_vertex_count;
		u32 m_edge_count;
		u32 m_death_point_count;
		xrGUID m_guid;
		LEVEL_MAP m_levels;

	public:
		IC const u8& version() const;
		IC _LEVEL_ID level_count() const;
		IC const u32& vertex_count() const;
		IC const u32& edge_count() const;
		IC const u32& death_point_count() const;
		IC const xrGUID& guid() const;
		IC const LEVEL_MAP& levels() const;
		IC const SLevel& level(const _LEVEL_ID& id) const;
		IC const SLevel& level(LPCSTR level_name) const;
		IC const SLevel* level(LPCSTR level_name, bool) const;
		IC void load(IReader* reader);
		IC void save(IWriter* reader);
		friend class ::CGameGraph;
		friend class ::CGameGraphBuilder;
	};
#pragma pack(pop)

	static_assert(sizeof(SEdge10) == 6 && sizeof(SVertex10) == 42, "game graph records of versions 10 and 13");
	static_assert(sizeof(CEdge) == 8 && sizeof(CVertex) == 44, "game graph records of version 14");

#ifdef AI_COMPILER
	struct
#else
	class
#endif
		CLevelPoint
	{
		Fvector tPoint;
		u32 tNodeID;
		float fDistance;
	public:
		IC const Fvector& level_point() const
		{
			return (tPoint);
		}

		IC u32 level_vertex_id() const
		{
			return (tNodeID);
		}

		IC float distance() const
		{
			return (fDistance);
		}
	};

	struct STerrainPlace
	{
		svector<_LOCATION_ID, LOCATION_TYPE_COUNT> tMask;
	};

	DEFINE_VECTOR(STerrainPlace, TERRAIN_VECTOR, TERRAIN_IT);
}
