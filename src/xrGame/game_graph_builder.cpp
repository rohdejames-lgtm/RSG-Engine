////////////////////////////////////////////////////////////////////////////
//	Module 		: game_graph_builder.cpp
//	Created 	: 16.09.2026
//	Description : Editable copy of a game graph that re-serializes into a spawn-chunk layout
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "game_graph_builder.h"
#include "../xrCore/block_ranges.h"

int psPackTableInFile = 1;

namespace
{
	const u32 CELL_BLOCK = 128 * 1024;
	const u32 PAGE_BYTES = 4096;
	const u32 PAGE_BLOCK = 256;

	// A pack level whose cells passed validate_cross_table
	struct SCheckedTable
	{
		xr_string file;
		u64 file_size;
		u64 file_time;
		xrGUID game_guid;
		xrGUID level_guid;
		GameGraph::_LEVEL_ID level_id;
		u32 vertex_count;
		u32 table_size;

		bool operator==(const SCheckedTable& other) const
		{
			return file == other.file && file_size == other.file_size && file_time == other.file_time && game_guid == other.game_guid &&
				level_guid == other.level_guid && level_id == other.level_id && vertex_count == other.vertex_count && table_size == other.table_size;
		}
	};
	xr_vector<SCheckedTable> checked_tables; // of this session; the loading thread alone uses it
}

SLevelPackFile::SLevelPackFile(LPCSTR full_name, IReader* pack_file, IReader* pack_graph_chunk)
	: size(0), time(0), file(pack_file), graph_chunk(pack_graph_chunk)
{
	xr_strcpy(name, full_name);
	WIN32_FILE_ATTRIBUTE_DATA attributes;
	if (GetFileAttributesExA(full_name, GetFileExInfoStandard, &attributes))
	{
		size = u64(attributes.nFileSizeHigh) << 32 | attributes.nFileSizeLow;
		time = u64(attributes.ftLastWriteTime.dwHighDateTime) << 32 | attributes.ftLastWriteTime.dwLowDateTime;
	}
	else
	{
		// in an archive, which does not change while the game runs
		size = u64(file->length64());
		time = FS.get_file_age(full_name);
	}
}

SLevelPackFile::~SLevelPackFile()
{
	graph_chunk->close();
	FS.r_close(file);
}

CGameGraph* CGameGraphBuilder::open_graph(IReader& stream)
{
	if (!stream.elapsed() || !CGameGraph::readable_version(*static_cast<const u8*>(stream.pointer())))
		return nullptr;
	return xr_new<CGameGraph>(stream);
}

void CGameGraph::open_level_table(const SLevel& level)
{
	string_path file_name;
	xr_strconcat(file_name, *level.name(), "\\" CROSS_TABLE_NAME);
	R_ASSERT3(FS.exist(file_name, "$game_levels$", file_name), "The game graph has no cross table for the level and there is no file", file_name);
	m_level_table_file = FS.r_open(file_name);
	R_ASSERT3(m_level_table_file, "Can't open", file_name);

	CGameLevelCrossTable::CHeader table_header;
	IReader* chunk = m_level_table_file->open_chunk(CROSS_TABLE_CHUNK_VERSION);
	R_ASSERT3(chunk && chunk->length() >= int(sizeof(table_header)), "No cross table header in", file_name);
	chunk->r(&table_header, sizeof(table_header));
	chunk->close();

	m_level_table_cells = m_level_table_file->open_chunk(CROSS_TABLE_CHUNK_DATA);
	R_ASSERT3(m_level_table_cells && u64(m_level_table_cells->length()) >= u64(table_header.level_vertex_count()) * CGameLevelCrossTable::cell_size(table_header.version()),
		"The cross table is too short in", file_name);
	m_current_level_cross_table = xr_new<CGameLevelCrossTable>(table_header, m_level_table_cells->pointer());
}

bool CGameGraphBuilder::has_room(const u32 count) const
{
	// one more for the unused id 65535
	return u64(m_vertices.size()) + count + 1 <= u64(xr_wide_id_max) + 1;
}

u32 CGameGraphBuilder::append_vertex(const SVertex& vertex)
{
	if (m_vertices.size() == xr_wide_id_invalid)
	{
		SVertex unused;
		unused.data = m_vertices.back().data;
		m_vertices.push_back(unused);
	}
	m_vertices.push_back(vertex);
	return m_vertices.size() - 1;
}

CGameGraphBuilder::CGameGraphBuilder(const CGameGraph& base)
{
	m_header = base.header();
	m_cross_tables = base.m_cross_tables;
	m_edge_count = 0;
	m_dirty = false;
	m_appended = false;

	{
		auto I = base.header().levels().begin();
		auto E = base.header().levels().end();
		for (; I != E; ++I)
		{
			SCrossTable entry{};
			entry.data = level_cross_table(base, (*I).first);
			entry.vertex_map = nullptr;
			m_level_cross_tables[I->first] = entry;
		}
	}

	const u32 vertex_count = base.header().vertex_count();
	m_vertices.resize(vertex_count);
	m_header.m_version = u8(XRAI_WIDE_VERSION);
	for (u32 i = 0; i < vertex_count; ++i)
	{
		const GameGraph::CVertex* source = base.vertex(i);
		SVertex& vertex = m_vertices[i];
		vertex.data = *source;

		CGameGraph::const_iterator e_begin, e_end;
		base.begin(i, e_begin, e_end);
		vertex.edges.reserve(e_end - e_begin);
		for (const auto* e = e_begin; e != e_end; ++e)
		{
			SEdge edge{};
			edge.vertex_id = e->vertex_id();
			edge.distance = e->distance();
			vertex.edges.push_back(edge);
		}
		m_edge_count += vertex.edges.size();

		CGameGraph::const_spawn_iterator p_begin, p_end;
		base.begin_spawn(i, p_begin, p_end);
		vertex.points.assign(p_begin, p_end);
	}
	VERIFY(m_edge_count == base.header().edge_count());
}

const GameGraph::SLevel* CGameGraphBuilder::level(LPCSTR level_name) const
{
	return m_header.level(level_name, true);
}

bool CGameGraphBuilder::find_vertex(GameGraph::_LEVEL_ID level_id, const Fvector& level_point, float tolerance, u32& vertex_id, float& distance) const
{
	float best = flt_max;
	vertex_id = u32(-1);
	for (u32 i = 0, n = m_vertices.size(); i < n; ++i)
	{
		const GameGraph::CVertex& vertex = m_vertices[i].data;
		if (vertex.level_id() != level_id)
			continue;
		const float current = vertex.level_point().distance_to(level_point);
		if (current >= best)
			continue;
		best = current;
		vertex_id = i;
	}
	distance = best;
	return vertex_id != u32(-1) && best <= tolerance;
}

bool CGameGraphBuilder::has_edge(u32 from, u32 to) const
{
	for (const SEdge& edge : m_vertices[from].edges)
		if (edge.vertex_id == to)
			return true;
	return false;
}

bool CGameGraphBuilder::add_edge(u32 from, u32 to)
{
	const float distance = m_vertices[from].data.game_point().distance_to(m_vertices[to].data.game_point());
	return add_edge(from, to, distance);
}

bool CGameGraphBuilder::add_edge(u32 from, u32 to, const float distance)
{
	SVertex& vertex = m_vertices[from];
	if (vertex.edges.size() >= 255)
		return false;

	SEdge edge{};
	edge.vertex_id = static_cast<GameGraph::_GRAPH_ID>(to);
	edge.distance = distance;
	vertex.edges.push_back(edge);
	++m_edge_count;
	m_dirty = true;
	return true;
}

u32 CGameGraphBuilder::remove_edge(u32 from, u32 to)
{
	xr_vector<SEdge>& edges = m_vertices[from].edges;
	u32 removed = 0;
	for (u32 i = 0; i < edges.size();)
	{
		if (edges[i].vertex_id != to)
		{
			++i;
			continue;
		}
		edges.erase(edges.begin() + i);
		++removed;
	}
	m_edge_count -= removed;
	if (removed)
		m_dirty = true;
	return removed;
}

u32 CGameGraphBuilder::remove_level_edges(const GameGraph::_LEVEL_ID level_a, const GameGraph::_LEVEL_ID level_b)
{
	u32 removed = 0;
	for (SVertex& vertex : m_vertices)
	{
		const GameGraph::_LEVEL_ID from = vertex.data.level_id();
		if (from != level_a && from != level_b)
			continue;
		const GameGraph::_LEVEL_ID other = (from == level_a) ? level_b : level_a;
		xr_vector<SEdge>& edges = vertex.edges;
		for (u32 j = 0; j < edges.size();)
		{
			if (m_vertices[edges[j].vertex_id].data.level_id() != other)
			{
				++j;
				continue;
			}
			edges.erase(edges.begin() + j);
			++removed;
		}
	}
	m_edge_count -= removed;
	if (removed)
		m_dirty = true;
	return removed;
}

u32 CGameGraphBuilder::isolate_level(const GameGraph::_LEVEL_ID level_id)
{
	u32 removed = 0;
	for (SVertex& vertex : m_vertices)
	{
		const bool from_level = vertex.data.level_id() == level_id;
		xr_vector<SEdge>& edges = vertex.edges;
		for (u32 j = 0; j < edges.size();)
		{
			if (from_level == (m_vertices[edges[j].vertex_id].data.level_id() == level_id))
			{
				++j;
				continue;
			}
			edges.erase(edges.begin() + j);
			++removed;
		}
	}
	m_edge_count -= removed;
	if (removed)
		m_dirty = true;
	return removed;
}

u32 CGameGraphBuilder::set_level_offset(const GameGraph::_LEVEL_ID level_id, const Fvector& offset)
{
	const auto level = m_header.m_levels.find(level_id);
	VERIFY(level != m_header.m_levels.end());

	Fvector delta;
	delta.sub(offset, level->second.m_offset);
	level->second.m_offset = offset;

	for (SVertex& vertex : m_vertices)
		if (vertex.data.level_id() == level_id)
			vertex.data.tGlobalPoint.add(delta);

	m_dirty = true;
	return reweight_cross_edges(level_id);
}

u32 CGameGraphBuilder::reweight_cross_edges(const GameGraph::_LEVEL_ID level_id)
{
	u32 reweighted = 0;
	for (SVertex& vertex : m_vertices)
	{
		const bool from_level = vertex.data.level_id() == level_id;
		for (u32 j = 0, m = vertex.edges.size(); j < m; ++j)
		{
			const SVertex& target = m_vertices[vertex.edges[j].vertex_id];
			if (from_level == (target.data.level_id() == level_id))
				continue;
			vertex.edges[j].distance = vertex.data.game_point().distance_to(target.data.game_point());
			++reweighted;
		}
	}
	return reweighted;
}

const void* CGameGraphBuilder::level_cross_table(const CGameGraph& graph, const GameGraph::_LEVEL_ID level_id)
{
	VERIFY(graph.m_level_tables.empty());
	const void* table = graph.m_cross_tables;
	auto I = graph.header().levels().begin();
	auto E = graph.header().levels().end();
	for (; I != E; ++I)
	{
		if (I->first == level_id)
			return table;
		table = CGameGraph::next_cross_table(table);
	}
	return nullptr;
}

void CGameGraphBuilder::clear_vertex_map(const CGameGraph& pack, const GameGraph::_LEVEL_ID pack_level_id, xr_vector<u32>& vertex_map)
{
	for (u32 i = 0, n = pack.header().vertex_count(); i < n; ++i)
		if (pack.vertex(i)->level_id() == pack_level_id)
			vertex_map[i] = u32(-1);
}

const void* CGameGraphBuilder::validate_cross_table(const CGameGraph& pack, const SLevelPackFile& file, const GameGraph::_LEVEL_ID pack_level_id, string256& reason)
{
	const GameGraph::SLevel& source = pack.header().level(pack_level_id);
	const void* table = level_cross_table(pack, pack_level_id);
	const CGameLevelCrossTable::CHeader* table_header = table ? CGameGraph::cross_table_header(table) : nullptr;
	if (!table_header)
	{
		xr_strcpy(reason, "no cross table in the pack");
		return nullptr;
	}
	const u32 size = *static_cast<const u32*>(table);
	if (!CGameLevelCrossTable::readable_version(table_header->version()))
	{
		xr_sprintf(reason, "cross table version %d is not readable", table_header->version());
		return nullptr;
	}
	if (u64(size) < sizeof(u32) + sizeof(CGameLevelCrossTable::CHeader) + u64(table_header->level_vertex_count()) * CGameLevelCrossTable::cell_size(table_header->version()))
	{
		xr_sprintf(reason, "cross table of %u bytes is too short for %d AI nodes", size, table_header->level_vertex_count());
		return nullptr;
	}
	if (table_header->level_guid() != source.guid())
	{
		xr_strcpy(reason, "cross table does not match the level");
		return nullptr;
	}

	const SCheckedTable checked = {file.name, file.size, file.time, pack.header().guid(), source.guid(), pack_level_id, pack.header().vertex_count(), size};
	if (std::find(checked_tables.begin(), checked_tables.end(), checked) != checked_tables.end())
		return table;

	const CGameLevelCrossTable cells(table_header);
	const u32 count = table_header->level_vertex_count();
	const u32 bad = xr_first_in_blocks(count, CELL_BLOCK, [&](const u32 i)
	{
		const GameGraph::_GRAPH_ID gvid = cells.vertex(i).game_vertex_id();
		return !pack.valid_vertex_id(gvid) || pack.vertex(gvid)->level_id() != pack_level_id;
	});
	if (bad != count)
	{
		xr_sprintf(reason, "cross table cell %d points outside the level", bad);
		return nullptr;
	}
	checked_tables.push_back(checked);
	return table;
}

bool CGameGraphBuilder::append_level(const CGameGraph& pack, const LEVEL_PACK_FILE& file, const GameGraph::_LEVEL_ID pack_level_id, const GameGraph::_LEVEL_ID level_id, const Fvector& offset, xr_vector<u32>& vertex_map, string256& reason)
{
	const GameGraph::SLevel& source = pack.header().level(pack_level_id);
	if (m_header.m_levels.find(level_id) != m_header.m_levels.end())
	{
		xr_sprintf(reason, "level id %d is already used by '%s'", level_id, *m_header.level(level_id).name());
		return false;
	}

	const void* table = validate_cross_table(pack, *file, pack_level_id, reason);
	if (!table)
		return false;

	const u32 pack_count = pack.header().vertex_count();
	if (vertex_map.size() != pack_count)
		vertex_map.assign(pack_count, u32(-1));

	const u32 before = m_vertices.size();
	u32 appended = 0;
	for (u32 i = 0; i < pack_count; ++i)
	{
		const GameGraph::CVertex* vertex = pack.vertex(i);
		if (vertex->level_id() != pack_level_id || !pack.valid_vertex_id(i))
			continue;
		if (!has_room(1))
		{
			m_vertices.resize(before);
			clear_vertex_map(pack, pack_level_id, vertex_map);
			xr_strcpy(reason, "game graph vertex limit reached");
			return false;
		}

		SVertex copy;
		copy.data = *vertex;
		copy.data.tLevelID = level_id;
		copy.data.tGlobalPoint.add(vertex->level_point(), offset);
		CGameGraph::const_spawn_iterator p_begin, p_end;
		pack.begin_spawn(i, p_begin, p_end);
		copy.points.assign(p_begin, p_end);

		vertex_map[i] = append_vertex(copy);
		++appended;
	}
	if (!appended)
	{
		xr_strcpy(reason, "level has no graph vertices");
		return false;
	}

	GameGraph::SLevel level = source;
	level.m_id = level_id;
	level.m_offset = offset;
	m_header.m_levels.insert(std::make_pair(level.id(), level));

	SCrossTable entry{};
	entry.data = table;
	entry.vertex_map = &vertex_map;
	entry.file = file;
	m_level_cross_tables[level.id()] = entry;
	m_appended = true;
	m_dirty = true;
	return true;
}

bool CGameGraphBuilder::substitute_level(const CGameGraph& pack, const LEVEL_PACK_FILE& file, const GameGraph::_LEVEL_ID pack_level_id, xr_vector<u32>& vertex_map, GameGraph::_LEVEL_ID& level_id, u32& reused, u32& added, u32& placeholders, string256& reason)
{
	const GameGraph::SLevel& source = pack.header().level(pack_level_id);
	auto target = m_header.m_levels.begin();
	for (; target != m_header.m_levels.end(); ++target)
		if (!xr_strcmp(target->second.name(), source.name()))
			break;
	if (target == m_header.m_levels.end())
	{
		xr_strcpy(reason, "level is not in the graph");
		return false;
	}
	level_id = target->first;

	const void* table = validate_cross_table(pack, *file, pack_level_id, reason);
	if (!table)
		return false;

	const u32 pack_count = pack.header().vertex_count();
	if (vertex_map.size() != pack_count)
		vertex_map.assign(pack_count, u32(-1));

	xr_vector<u32> ours, theirs;
	for (u32 i = 0, n = m_vertices.size(); i < n; ++i)
		if (i != xr_wide_id_invalid && m_vertices[i].data.level_id() == level_id)
			ours.push_back(i);
	for (u32 i = 0; i < pack_count; ++i)
		if (pack.valid_vertex_id(i) && pack.vertex(i)->level_id() == pack_level_id)
			theirs.push_back(i);
	if (theirs.empty())
	{
		xr_strcpy(reason, "level has no graph vertices");
		return false;
	}
	const u32 shared = _min(ours.size(), theirs.size());
	if (!has_room(theirs.size() - shared))
	{
		xr_strcpy(reason, "game graph vertex limit reached");
		return false;
	}

	// Paired by order: the pack's k-th vertex of the level takes the level's k-th vertex id
	const Fvector& offset = target->second.offset();
	for (u32 k = 0, n = theirs.size(); k < n; ++k)
	{
		if (k < shared)
			vertex_map[theirs[k]] = ours[k];
		else
		{
			vertex_map[theirs[k]] = append_vertex(SVertex());
		}

		const GameGraph::CVertex* vertex = pack.vertex(theirs[k]);
		SVertex& slot = m_vertices[vertex_map[theirs[k]]];
		slot.data = *vertex;
		slot.data.tLevelID = level_id;
		slot.data.tGlobalPoint.add(vertex->level_point(), offset);
		CGameGraph::const_spawn_iterator p_begin, p_end;
		pack.begin_spawn(theirs[k], p_begin, p_end);
		slot.points.assign(p_begin, p_end);
	}

	// Intra-level edges come from the pack; cross-level edges stay
	u32 intra_removed = 0;
	for (const u32 our : ours)
	{
		SVertex& vertex = m_vertices[our];
		for (u32 k = 0; k < vertex.edges.size();)
		{
			if (m_vertices[vertex.edges[k].vertex_id].data.level_id() != level_id)
			{
				++k;
				continue;
			}
			vertex.edges.erase(vertex.edges.begin() + k);
			++intra_removed;
		}
	}
	m_edge_count -= intra_removed;

	for (const u32 i : theirs)
	{
		CGameGraph::const_iterator e, e_end;
		pack.begin(i, e, e_end);
		for (; e != e_end; ++e)
		{
			if (pack.vertex(e->vertex_id())->level_id() != pack_level_id)
				continue;
			add_edge(vertex_map[i], vertex_map[e->vertex_id()], e->distance());
		}
	}

	// Ids the pack has no vertex for stand in for the level's first vertex, with a one-way edge to it
	for (u32 k = shared, n = ours.size(); k < n; ++k)
	{
		SVertex& placeholder = m_vertices[ours[k]];
		placeholder.data = m_vertices[ours[0]].data;
		placeholder.points = m_vertices[ours[0]].points;
		add_edge(ours[k], ours[0], 0.f);
	}

	reweight_cross_edges(level_id);

	(*target).second.m_guid = source.guid();
	SCrossTable entry{};
	entry.data = table;
	entry.vertex_map = &vertex_map;
	entry.file = file;
	m_level_cross_tables[level_id] = entry;
	m_appended = true;
	m_dirty = true;
	reused = shared;
	added = theirs.size() - shared;
	placeholders = ours.size() - shared;
	return true;
}

u32 CGameGraphBuilder::level_node_count(const GameGraph::_LEVEL_ID level_id) const
{
	const auto table = m_level_cross_tables.find(level_id);
	if (table == m_level_cross_tables.end() || !table->second.data)
		return 0;
	const auto* table_header = CGameGraph::cross_table_header(table->second.data);
	return table_header ? table_header->level_vertex_count() : 0;
}

u32 CGameGraphBuilder::level_node_count(const CGameGraph& graph, const GameGraph::_LEVEL_ID level_id)
{
	const void* table = level_cross_table(graph, level_id);
	const auto* table_header = table ? CGameGraph::cross_table_header(table) : nullptr;
	return table_header ? table_header->level_vertex_count() : 0;
}

u32 CGameGraphBuilder::append_edges(const CGameGraph& pack, const xr_vector<u32>& vertex_map, const float tolerance, u32& no_level, u32& unresolved)
{
	u32 added = 0;
	for (u32 i = 0, n = pack.header().vertex_count(); i < n; ++i)
	{
		CGameGraph::const_iterator e, e_end;
		pack.begin(i, e, e_end);
		for (; e != e_end; ++e)
		{
			if (e->vertex_id() >= vertex_map.size())
			{
				++unresolved;
				continue;
			}
			const u32 from = vertex_map[i];
			const u32 to = vertex_map[e->vertex_id()];
			if (from == u32(-1) && to == u32(-1))
				continue;

			if (from != u32(-1) && to != u32(-1))
			{
				if (has_edge(from, to))
					continue;
				if (!add_edge(from, to, e->distance()))
				{
					++unresolved;
					continue;
				}
				++added;
				continue;
			}

			const u32 foreign = (from == u32(-1)) ? i : e->vertex_id().value();
			const GameGraph::CVertex* vertex = pack.vertex(foreign);
			auto pack_level = pack.header().levels().find(vertex->level_id());
			if (pack_level == pack.header().levels().end())
			{
				++unresolved;
				continue;
			}
			const GameGraph::SLevel* level = m_header.level(*pack_level->second.name(), true);
			if (!level)
			{
				++no_level;
				continue;
			}
			u32 resolved;
			float distance;
			if (!find_vertex(level->id(), vertex->level_point(), tolerance, resolved, distance))
			{
				++unresolved;
				continue;
			}
			const u32 a = (from == u32(-1)) ? resolved : from;
			const u32 b = (to == u32(-1)) ? resolved : to;
			if (has_edge(a, b))
				continue;
			if (!add_edge(a, b, e->distance()))
			{
				++unresolved;
				continue;
			}
			++added;
		}
	}
	return added;
}

CGameGraph* CGameGraphBuilder::build(void*& buffer) const
{
	const u32 vertex_count = m_vertices.size();
	u32 point_count = 0;
	for (u32 i = 0; i < vertex_count; ++i)
		point_count += m_vertices[i].points.size();

	const size_t vertices_size = size_t(vertex_count) * sizeof(GameGraph::CVertex);
	const size_t edges_size = size_t(m_edge_count) * sizeof(GameGraph::CEdge);
	const size_t points_size = size_t(point_count) * sizeof(GameGraph::CLevelPoint);

	buffer = xr_malloc(vertices_size + edges_size + points_size);
	auto* const vertices = static_cast<GameGraph::CVertex*>(buffer);
	auto* const edges = reinterpret_cast<GameGraph::CEdge*>(static_cast<u8*>(buffer) + vertices_size);
	auto* const points = reinterpret_cast<GameGraph::CLevelPoint*>(static_cast<u8*>(buffer) + vertices_size + edges_size);

	u32 edge_index = 0;
	u32 point_index = 0;
	for (u32 i = 0; i < vertex_count; ++i)
	{
		const SVertex& source = m_vertices[i];
		GameGraph::CVertex& vertex = vertices[i];
		vertex = source.data;
		vertex.dwEdgeIndex = edge_index;
		vertex.dwPointIndex = point_index;
		vertex.tNeighbourCount = u8(source.edges.size());
		vertex.tDeathPointCount = u8(source.points.size());

		for (u32 j = 0, n = source.edges.size(); j < n; ++j, ++edge_index)
		{
			edges[edge_index].m_vertex_id = source.edges[j].vertex_id.value();
			edges[edge_index].m_path_distance = source.edges[j].distance;
		}
		for (u32 j = 0, n = source.points.size(); j < n; ++j, ++point_index)
			points[point_index] = source.points[j];
	}

	GameGraph::CHeader header = m_header;
	header.m_vertex_count = vertex_count;
	header.m_edge_count = m_edge_count;
	header.m_death_point_count = point_count;

	auto* graph = xr_new<CGameGraph>(header, vertices, edges, points, m_appended ? nullptr : m_cross_tables);
	if (!m_appended)
		return graph;

	graph->m_level_tables.resize(m_header.m_levels.size());
	u32 index = 0;
	auto I = m_header.m_levels.begin();
	auto E = m_header.m_levels.end();
	for (; I != E; ++I, ++index)
	{
		const SCrossTable& source = m_level_cross_tables.find(I->first)->second;
		CGameGraph::SLevelTable& table = graph->m_level_tables[index];
		table.data = source.data;
		if (source.vertex_map)
			table.vertex_map = *source.vertex_map;
		table.file = source.file;
	}
	return graph;
}

const void* CGameGraphBuilder::remap_cross_table(const void* data, const xr_vector<u32>& vertex_map, const xrGUID& game_guid, void*& buffer)
{
	const CGameLevelCrossTable::CHeader& source_header = *CGameGraph::cross_table_header(data);
	const CGameLevelCrossTable source_cells(&source_header);
	const u32 count = source_header.level_vertex_count();
	const u64 size = sizeof(u32) + sizeof(CGameLevelCrossTable::CHeader) + u64(count) * sizeof(CGameLevelCrossTable::CCell);
	R_ASSERT2(size <= u32(-1), "The cross table of a level has 4 GB or more");

	// not cleared: every byte is written below
	u8* const table = xr_alloc_raw<u8>(u32(size));
	R_ASSERT2(table, "Not enough memory for the cross table of the level");
	*reinterpret_cast<u32*>(table) = u32(size);
	auto* table_header = reinterpret_cast<CGameLevelCrossTable::CHeader*>(table + sizeof(u32));
	*table_header = source_header;
	table_header->dwVersion = XRAI_WIDE_VERSION;
	table_header->m_game_guid = game_guid;
	auto* const cells = reinterpret_cast<CGameLevelCrossTable::CCell*>(table_header + 1);
	xr_for_blocks(count, CELL_BLOCK, [&](const u32 begin, const u32 end)
	{
		for (u32 i = begin; i < end; ++i)
		{
			const CGameLevelCrossTable::CCell cell = source_cells.vertex(i);
			cells[i] = CGameLevelCrossTable::CCell(vertex_map[cell.game_vertex_id()], cell.distance());
		}
	});
	buffer = table;
	return table;
}

const void* CGameGraph::joined_level_table(const u32 index, void*& buffer) const
{
	const SLevelTable& table = m_level_tables[index];
	return table.vertex_map.empty() ? table.data : CGameGraphBuilder::remap_cross_table(table.data, table.vertex_map, header().guid(), buffer);
}

CGameLevelCrossTable* CGameGraph::level_table_in_file(const u32 index) const
{
	const SLevelTable& table = m_level_tables[index];
	if (!psPackTableInFile || table.vertex_map.empty())
		return nullptr;

	// The copy read the whole file here, in the loading screen. That stays so: otherwise the first question about a node
	// would wait for the disk in the middle of a frame. The pages belong to the file, so Windows can drop them at any time
	const u8* const bytes = static_cast<const u8*>(table.data);
	const u32 size = *static_cast<const u32*>(table.data);
	xr_for_blocks((size - 1) / PAGE_BYTES + 1, PAGE_BLOCK, [&](const u32 begin, const u32 end)
	{
		for (u32 i = begin; i < end; ++i)
		{
			const u8 seen = *static_cast<const volatile u8*>(bytes + size_t(i) * PAGE_BYTES);
			(void)seen;
		}
	});

	const CGameLevelCrossTable::CHeader* const table_header = cross_table_header(table.data);
	Msg("* cross table: %u nodes read in the file of the level pack, %u MB not copied", table_header->level_vertex_count(),
	    u32(u64(table_header->level_vertex_count()) * sizeof(CGameLevelCrossTable::CCell) >> 20));
	return xr_new<CGameLevelCrossTable>(table_header, table.vertex_map.data(), u32(table.vertex_map.size()), header().guid());
}

void CGameGraph::save_joined_tables(IWriter& stream) const
{
	for (u32 i = 0, n = m_level_tables.size(); i < n; ++i)
	{
		void* buffer = nullptr;
		const void* table = joined_level_table(i, buffer);
		stream.w(table, *static_cast<const u32*>(table));
		xr_free(buffer);
	}
}
