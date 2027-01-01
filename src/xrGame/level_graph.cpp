////////////////////////////////////////////////////////////////////////////
//	Module 		: level_graph.cpp
//	Created 	: 02.10.2001
//  Modified 	: 11.11.2003
//	Author		: Oles Shihkovtsov, Dmitriy Iassenev
//	Description : Level graph
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "level_graph.h"
#include "profiler.h"

LPCSTR LEVEL_GRAPH_NAME = "level.ai";

#ifdef AI_COMPILER
CLevelGraph::CLevelGraph		(LPCSTR filename)
#else
CLevelGraph::CLevelGraph()
#endif
{
#ifndef AI_COMPILER
#ifdef DEBUG
	sh_debug->create				("debug\\ai_nodes","$null");
#endif
	string_path file_name;
	FS.update_path(file_name, "$level$", LEVEL_GRAPH_NAME);
#else
	string256					file_name;
	strconcat					(sizeof(file_name), file_name, filename, LEVEL_GRAPH_NAME);
#endif
	IReader* file = FS.r_open(file_name);
	R_ASSERT2(file, "Cannot open level.ai");
	load_nodes(*file, file_name);
	FS.r_close(file);

	m_row_length = iFloor((header().box().max.z - header().box().min.z) / header().cell_size() + EPS_L + 1.5f);
	m_column_length = iFloor((header().box().max.x - header().box().min.x) / header().cell_size() + EPS_L + 1.5f);
	m_last_column = m_count ? m_nodes[m_count - 1].position().xz() / m_row_length : 0;
	m_access_mask.assign(m_count, true);
	unpack_xz(vertex_position(header().box().max), m_max_x, m_max_z);
	m_sorted_begin = find_sorted_begin();

#ifdef DEBUG
#	ifndef AI_COMPILER
		m_current_level_id		= -1;
		m_current_actual		= false;
		m_current_center		= Fvector().set(flt_max,flt_max,flt_max);
		m_current_radius		= Fvector().set(flt_max,flt_max,flt_max);
#	endif
#endif
}

// Both file versions are expanded to the nodes in memory. Their "no link" becomes all ones, and so does a link to a
// number that no node has: nobody could follow it
void CLevelGraph::load_nodes(IReader& file, LPCSTR file_name)
{
	m_header = xr_alloc<CHeader>(1);
	CopyMemory(m_header, file.pointer(), sizeof(CHeader));
	const bool large_version = header().version() == XRAI_LARGE_VERSION;
	R_ASSERT2(header().version() == XRAI_CURRENT_VERSION || large_version, "Unsupported level.ai version");
	file.advance(sizeof(CHeader));
	m_count = header().vertex_count();
	const u64 node_bytes = u64(m_count) * (large_version ? sizeof(NodeCompressed13) : sizeof(NodeCompressed));
	R_ASSERT2(s64(node_bytes) <= file.elapsed64(), "Truncated level.ai node array");
	if (large_version && m_count >= NodeCompressed13::LINK_MASK)
	{
		Msg("! level.ai [%s] has %u nodes, version 13 can link %u", file_name, m_count, NodeCompressed13::LINK_MASK - 1);
		R_ASSERT2(false, "Too many level.ai nodes");
	}

	const u32 slots = 1 + u32((u64(m_count) + slot_size - 1) >> slot_shift);
	const size_t bytes = size_t(slots) * slot_size * sizeof(CVertex);
	m_slots = (CVertex*)VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	if (!m_slots)
	{
		Msg("! level.ai [%s]: no %u MB of memory for %u nodes", file_name, u32(bytes >> 20), m_count);
		R_ASSERT2(false, "Not enough memory for the AI nodes");
	}
	m_nodes = m_slots + slot_size;

	ZeroMemory(m_slot, sizeof(m_slot));
	m_slot_page.assign(slots, u32(slot_entries - 1)); // the empty slot answers with an entry that never has nodes
	for (u32 i = 1; i < slots; ++i)
	{
		m_slot[i - 1] = u16(i);
		m_slot_page[i] = i - 1;
	}

	CVertex empty;
	ZeroMemory(&empty, sizeof(empty));
	for (u32& link : empty.m_link)
		link = no_vertex;
	empty.m_position.xz(u32(-1));
	empty.m_plane = pvCompress(Fvector().set(0.f, 1.f, 0.f));

	const u32 count = m_count;
	const auto expand = [count](CVertex& to, const auto& from)
	{
		for (u8 direction = 0; direction < 4; ++direction)
		{
			const u32 link = from.link(direction);
			to.m_link[direction] = link < count ? link : no_vertex;
		}
		to.m_high = from.high;
		to.m_low = from.low;
		to.m_plane = from.plane;
		to.m_position.xz(from.p.xz());
		to.m_position.y(u16(from.p.y()));
	};
	const void* const source = file.pointer();
	xr_parallel_for(0u, slots, [&](u32 slot)
	{
		CVertex* const to = m_slots + size_t(slot) * slot_size;
		const u32 first = (slot - 1) * slot_size;
		const u32 used = slot ? _min(u32(slot_size), count - first) : 0;
		if (large_version)
			for (u32 i = 0; i < used; ++i)
				expand(to[i], ((const NodeCompressed13*)source)[first + i]);
		else
			for (u32 i = 0; i < used; ++i)
				expand(to[i], ((const NodeCompressed*)source)[first + i]);
		for (u32 i = used; i < slot_size; ++i)
			to[i] = empty;
	});
}

CLevelGraph::~CLevelGraph()
{
	VirtualFree(m_slots, 0, MEM_RELEASE);
	xr_free(m_header);
}

// The nearest node of a position that lies on no node. 1: rings of cells around the position (below),
// 0: the loop over all nodes, 2: both, a difference is written to the log and the answer of the loop is used.
// The loop takes time with the size of the level: 50 million nodes are 50 times the largest stock level.
int g_ai_vertex_search = 1;

u32 CLevelGraph::vertex(const Fvector& position) const
{
	if (!g_ai_vertex_search)
		return (vertex_by_loop(position));

	u32 by_rings = u32(-1);
	const bool found = vertex_by_rings(position, by_rings);
	if (g_ai_vertex_search == 2)
	{
		const u32 by_loop = vertex_by_loop(position);
		if (found && (by_rings != by_loop))
			Msg("! ai_vertex_search: position [%f][%f][%f]: rings %u, loop %u", VPUSH(position), by_rings, by_loop);
		return (by_loop);
	}

	return (found ? by_rings : vertex_by_loop(position));
}

// The nodes are sorted by their packed cell number (x * row length + z), which is what vertex_id() relies on
// too. So the nodes of a stretch of cells in one column are found by a binary search. Ring k holds the cells
// k steps from the cell of the position. The square of a node in a ring beyond k begins at least k cells away
// from the position, so once the best distance is below that, no node not looked at can be nearer or as near.
// Among equal distances the lowest node number wins, as in the loop, which keeps the first it meets.
// Gives up (false) when it has done about an eighth of the work of the loop, or on a position without sense.
bool CLevelGraph::vertex_by_rings(const Fvector& position, u32& result) const
{
	const u32 count = m_count;
	const float cell = header().cell_size();
	if (!count || !m_row_length || !(cell > EPS_L))
		return (false);

	const float fx = (position.x - header().box().min.x) / cell;
	const float fz = (position.z - header().box().min.z) / cell;
	if (!(_abs(fx) < 1000000.f) || !(_abs(fz) < 1000000.f)) // not a number fails here too
		return (false);

	const int cx = iFloor(fx + .5f);
	const int cz = iFloor(fz + .5f);
	const int max_x = int(m_last_column);
	const int max_z = int(m_row_length) - 1;

	// the first ring that reaches the cells of the level, and the one that covers them all
	int first = 0;
	if (cx < 0) first = -cx;
	else if (cx > max_x) first = cx - max_x;
	if (cz < 0) first = _max(first, -cz);
	else if (cz > max_z) first = _max(first, cz - max_z);
	const int last = _max(_max(cx, max_x - cx), _max(cz, max_z - cz));

	const u32 work_limit = count / 8 + 4096;
	u32 work = 0;
	float best = flt_max;
	u32 selected = u32(-1);

	// all nodes of column x with z from z0 to z1
	auto scan = [&](int x, int z0, int z1)
	{
		if ((x < 0) || (x > max_x))
			return;
		if (z0 < 0) z0 = 0;
		if (z1 > max_z) z1 = max_z;
		if (z0 > z1)
			return;
		work += 24;
		for_rect(x, x, z0, z1, [&](const u32 id, const CVertex& node)
		{
			++work;
			const float dist = distance(position, &node);
			if ((dist < best) || ((dist == best) && (selected != u32(-1)) && (id < selected)))
			{
				best = dist;
				selected = id;
			}
			return (true);
		});
	};

	for (int k = first; k <= last; ++k)
	{
		if (!k)
			scan(cx, cz, cz);
		else
		{
			scan(cx - k, cz - k, cz + k);
			scan(cx + k, cz - k, cz + k);
			const int x1 = _min(cx + k - 1, max_x);
			for (int x = _max(cx - k + 1, 0); x <= x1; ++x)
			{
				scan(x, cz - k, cz - k);
				scan(x, cz + k, cz + k);
			}
		}

		if (work > work_limit)
			return (false);

		if (selected != u32(-1))
		{
			// distance() gives squared metres. 2 cm are kept back for the rounding of node positions.
			const float safe = float(k) * cell - .02f;
			if ((safe > 0.f) && (best < safe * safe))
			{
				result = selected;
				return (true);
			}
		}
	}

	if (selected == u32(-1))
		return (false);

	// every cell of the level was looked at
	result = selected;
	return (true);
}

u32 CLevelGraph::vertex_by_loop(const Fvector& position) const
{
	CLevelGraph::CPosition _node_position;
	vertex_position(_node_position, position);
	float min_dist = flt_max;
	u32 selected;
	set_invalid_vertex(selected);
	for (u32 i = 0; i < m_count; ++i)
	{
		float dist = distance(i, position);
		if (dist < min_dist)
		{
			min_dist = dist;
			selected = i;
		}
	}

	VERIFY(valid_vertex_id(selected));
	return (selected);
}

u32 CLevelGraph::vertex(u32 current_node_id, const Fvector& position) const
{
	START_PROFILE("Level_Graph::find vertex", PROF_CAT(Navigation))
#ifndef AI_COMPILER
		Device.Statistic->AI_Node.Begin();
#endif

		u32 id;

		if (valid_vertex_position(position))
		{
			// so, our position is inside the level graph bounding box
			if (valid_vertex_id(current_node_id) && inside(vertex(current_node_id), position))
			{
				// so, our node corresponds to the position
#ifndef AI_COMPILER
				Device.Statistic->AI_Node.End();
#endif
				return (current_node_id);
			}

			// so, our node doesn't correspond to the position
			// try to search it with O(logN) time algorithm
			u32 _vertex_id = vertex_id(position);
			if (valid_vertex_id(_vertex_id))
			{
				// so, there is a node which corresponds with x and z to the position
				bool ok = true;
				if (valid_vertex_id(current_node_id))
				{
					{
						CVertex const& vertex = *this->vertex(current_node_id);
						for (u32 i = 0; i < 4; ++i)
						{
							if (vertex.link(i) == _vertex_id)
							{
#ifndef AI_COMPILER
								Device.Statistic->AI_Node.End();
#endif // AI_COMPILER
								return (_vertex_id);
							}
						}
					}
					{
						CVertex const& vertex = *this->vertex(_vertex_id);
						for (u32 i = 0; i < 4; ++i)
						{
							if (vertex.link(i) == current_node_id)
							{
#ifndef AI_COMPILER
								Device.Statistic->AI_Node.End();
#endif // AI_COMPILER
								return (_vertex_id);
							}
						}
					}

					float y0 = vertex_plane_y(current_node_id, position.x, position.z);
					float y1 = vertex_plane_y(_vertex_id, position.x, position.z);
					bool over0 = position.y > y0;
					bool over1 = position.y > y1;
					float y_dist0 = position.y - y0;
					float y_dist1 = position.y - y1;
					if (over0)
					{
						if (over1)
						{
							if (y_dist1 - y_dist0 > 1.f)
								ok = false;
							else
								ok = true;
						}
						else
						{
							if (y_dist0 - y_dist1 > 1.f)
								ok = false;
							else
								ok = true;
						}
					}
					else
					{
						ok = true;
					}
				}
				if (ok)
				{
#ifndef AI_COMPILER
					Device.Statistic->AI_Node.End();
#endif
					return (_vertex_id);
				}
			}
		}

		if (!valid_vertex_id(current_node_id))
		{
			// so, we do not have a correct current node
			// performing very slow full search
			id = vertex(position);
			VERIFY(valid_vertex_id(id));
#ifndef AI_COMPILER
			Device.Statistic->AI_Node.End();
#endif
			return (id);
		}

		u32 new_vertex_id = guess_vertex_id(current_node_id, position);
		if (new_vertex_id != current_node_id)
			return (new_vertex_id);

		// so, our position is outside the level graph bounding box
		// or
		// there is no node for the current position
		// try to search the nearest one iteratively
		SContour _contour;
		Fvector point;
		u32 best_vertex_id = current_node_id;
		contour(_contour, current_node_id);
		nearest(point, position, _contour);
		float best_distance_sqr = position.distance_to_sqr(point);
		const_iterator i, e;
		begin(current_node_id, i, e);
		for (; i != e; ++i)
		{
			u32 level_vertex_id = value(current_node_id, i);
			if (!valid_vertex_id(level_vertex_id))
				continue;

			contour(_contour, level_vertex_id);
			nearest(point, position, _contour);
			float distance_sqr = position.distance_to_sqr(point);
			if (best_distance_sqr > distance_sqr)
			{
				best_distance_sqr = distance_sqr;
				best_vertex_id = level_vertex_id;
			}
		}

#ifndef AI_COMPILER
		Device.Statistic->AI_Node.End();
#endif
		return (best_vertex_id);

	STOP_PROFILE
}

u32 CLevelGraph::vertex_id(const Fvector& position) const
{
	VERIFY2(
		valid_vertex_position(position),
		make_string(
			"invalid position for CLevelGraph::vertex_id specified: [%f][%f][%f]",
			VPUSH(position)
		)
	);

	if (!valid_vertex_position(position))
	{
		Msg("{@} --- Invalid position for CLevelGraph::vertex_id specified: [%f][%f][%f]", VPUSH(position));
		return (u32(-1));
	}

	CPosition _vertex_position = vertex_position(position);
	u32 best_vertex_id = u32(-1);
	float y = 0.f;
	for_xz(_vertex_position.xz(), [&](const u32 new_vertex_id, const CVertex& node)
	{
		const float _y = vertex_plane_y(node, position.x, position.z);
		if (best_vertex_id == u32(-1))
		{
			y = _y;
			best_vertex_id = new_vertex_id;
		}
		else if (y <= position.y)
		{
			// so, current node is under the specified position
			if (_y <= position.y)
			{
				// so, new node is under the specified position
				if (position.y - _y < position.y - y)
				{
					// so, new node is closer to the specified position
					y = _y;
					best_vertex_id = new_vertex_id;
				}
			}
		}
		else
			// so, current node is over the specified position
			if (_y <= position.y)
			{
				// so, new node is under the specified position
				y = _y;
				best_vertex_id = new_vertex_id;
			}
			else
				// so, new node is over the specified position
				if (_y - position.y < y - position.y)
				{
					// so, new node is closer to the specified position
					y = _y;
					best_vertex_id = new_vertex_id;
				}
		return (true);
	});

	return (best_vertex_id);
}

static const int max_guess_vertex_count = 4;

u32 CLevelGraph::guess_vertex_id(u32 const& current_vertex_id, Fvector const& position) const
{
	VERIFY(valid_vertex_id(current_vertex_id));

	CPosition vertex_position;
	if (valid_vertex_position(position))
		vertex_position = this->vertex_position(position);
	else
		vertex_position = vertex(current_vertex_id)->position();

	u32 x, z;
	unpack_xz(vertex_position, x, z);

	SContour vertex_contour;
	contour(vertex_contour, current_vertex_id);
	Fvector best_point;
	float result_distance = nearest(best_point, position, vertex_contour);
	u32 result_vertex_id = current_vertex_id;

	u32 start_x = (u32)_max(0, int(x) - max_guess_vertex_count);
	u32 stop_x = _min(max_x(), x + (u32)max_guess_vertex_count);
	u32 start_z = (u32)_max(0, int(z) - max_guess_vertex_count);
	u32 stop_z = _min(max_z(), z + (u32)max_guess_vertex_count);
	for (u32 i = start_x; i <= stop_x; ++i)
	{
		for (u32 j = start_z; j <= stop_z; ++j)
		{
			u32 best_vertex_id = u32(-1);
			float best_distance = flt_max;
			for_cell(i, j, [&](const u32 vertex_id, const CVertex& node)
			{
				Fvector point;
				contour(vertex_contour, &node);
				const float distance = nearest(point, position, vertex_contour);
				if ((best_vertex_id == u32(-1)) || (distance < best_distance))
				{
					best_point = point;
					best_distance = distance;
					best_vertex_id = vertex_id;
				}
				return (true);
			});
			if (best_vertex_id == u32(-1))
				continue;

			if (_abs(best_point.y - position.y) >= 3.f)
				continue;

			if (result_distance <= best_distance)
				continue;

			result_distance = best_distance;
			result_vertex_id = best_vertex_id;
		}
	}

	return (result_vertex_id);
}
