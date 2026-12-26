////////////////////////////////////////////////////////////////////////////
//	Module 		: game_level_cross_table.h
//	Created 	: 20.02.2003
//  Modified 	: 13.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Cross table between game and level graphs
////////////////////////////////////////////////////////////////////////////

#pragma once

#ifdef AI_COMPILER
#	include "../../xrEngine/xrLevel.h"
#else // AI_COMPILER
#	include "../xrEngine/xrLevel.h"
#endif // AI_COMPILER

#include "alife_space.h"
#include "game_graph_space.h"

#define CROSS_TABLE_NAME					"level.gct"

#define CROSS_TABLE_CHUNK_VERSION			0
#define CROSS_TABLE_CHUNK_DATA				1

class CGameLevelCrossTable
{
#ifdef AI_COMPILER
	friend class CLevelGameGraph;
	friend class CCrossTableBuilder;
	friend class CRenumbererConverter;
	friend class CGameGraphBuilder;
#endif // AI_COMPILER

public:
#pragma pack(push,2)
	class CHeader
	{
		u32 dwVersion;
		u32 dwNodeCount;
		u32 dwGraphPointCount;
		xrGUID m_level_guid;
		xrGUID m_game_guid;

	public:
		IC u32 version() const;
		IC u32 level_vertex_count() const;
		IC u32 game_vertex_count() const;
		IC const xrGUID& level_guid() const;
		IC const xrGUID& game_guid() const;

		friend class CGameLevelCrossTable;
#ifndef AI_COMPILER
		friend class ::CGameGraphBuilder;
#else
		friend class CLevelGameGraph;
		friend class CCrossTableBuilder;
		friend class CRenumbererConverter;
		friend class CGameGraphBuilder;
#endif // AI_COMPILER
	};

	// versions 10 and 13
	struct SCell10
	{
		u16 tGraphIndex;
		float fDistance;
	};

	// version 14
	class CCell
	{
		u32 tGraphIndex;
		float fDistance;
	public:
		CCell() = default;
		CCell(u32 game_vertex_id, float distance) : tGraphIndex(game_vertex_id), fDistance(distance)
		{
		}
		IC GameGraph::_GRAPH_ID game_vertex_id() const;
		IC float distance() const;
	};
#pragma pack(pop)

private:
	CHeader m_tCrossTableHeader;
	const void* m_tpaCrossTable; // SCell10 or CCell, in the file
	bool m_wide;
	// The table of a level pack stays in the file with the numbers of the pack: number there -> number in the game graph
	const u32* m_vertex_map = nullptr;
	u32 m_vertex_map_size = 0;

#ifdef AI_COMPILER
private:
	IReader					*m_tpCrossTableVFS;
	IReader					*m_chunk;
#endif // AI_COMPILER

public:
	// buffer: the header with the cells behind it
	IC CGameLevelCrossTable(const void* buffer);
	// cells anywhere else
	IC CGameLevelCrossTable(const CHeader& header, const void* cells);
	// buffer as above, read through vertex_map; the header says what a table written anew in the wide form would. Both
	// have to live as long as this object
	IC CGameLevelCrossTable(const void* buffer, const u32* vertex_map, u32 vertex_map_size, const xrGUID& game_guid);
	IC static bool readable_version(u32 version);
	IC static u32 cell_size(u32 version);
#ifdef AI_COMPILER
	IC						CGameLevelCrossTable	(LPCSTR fName);
#endif // AI_COMPILER

public:
	IC virtual ~CGameLevelCrossTable();
	IC CCell vertex(u32 level_vertex_id) const;
	IC const CHeader& header() const;
};

#include "game_level_cross_table_inline.h"
