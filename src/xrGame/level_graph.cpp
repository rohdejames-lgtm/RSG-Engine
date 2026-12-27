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
	m_nodes_allocated = false;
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
	m_reader = FS.r_open(file_name);
	R_ASSERT2(m_reader, "Cannot open level.ai");

	// m_header & data
	m_header = (CHeader*)m_reader->pointer();
	R_ASSERT2(header().version() == XRAI_CURRENT_VERSION || header().version() == XRAI_LARGE_VERSION,
		"Unsupported level.ai version");
	m_reader->advance(sizeof(CHeader));
	const u64 node_bytes = u64(header().vertex_count()) *
		(header().version() == XRAI_LARGE_VERSION ? sizeof(CVertex) : sizeof(NodeCompressed));
	R_ASSERT2(s64(node_bytes) <= m_reader->elapsed64(), "Truncated level.ai node array");
	if (header().version() == XRAI_LARGE_VERSION)
	{
		if (header().vertex_count() >= NodeCompressed13::LINK_MASK)
		{
			Msg("! level.ai [%s] has %u nodes, version 13 can link %u", file_name, header().vertex_count(),
				NodeCompressed13::LINK_MASK - 1);
			R_ASSERT2(false, "Too many level.ai nodes");
		}
		m_nodes = (CVertex*)m_reader->pointer();
	}
	else
	{
		const NodeCompressed* old_nodes = (const NodeCompressed*)m_reader->pointer();
		m_nodes = xr_alloc<CVertex>(header().vertex_count());
		ZeroMemory(m_nodes, sizeof(CVertex) * header().vertex_count());
		m_nodes_allocated = true;
		for (u32 i = 0; i < header().vertex_count(); ++i)
		{
			for (u8 direction = 0; direction < 4; ++direction)
			{
				const u32 old_link = old_nodes[i].link(direction);
				m_nodes[i].set_link(direction,
					old_link == 0x007fffff ? NodeCompressed13::LINK_MASK : old_link);
			}
			m_nodes[i].high = old_nodes[i].high;
			m_nodes[i].low = old_nodes[i].low;
			m_nodes[i].NodeCompressed13::plane = old_nodes[i].plane;
			m_nodes[i].p.xz(old_nodes[i].p.xz());
			m_nodes[i].p.y(u16(old_nodes[i].p.y()));
		}
	}
	m_row_length = iFloor((header().box().max.z - header().box().min.z) / header().cell_size() + EPS_L + 1.5f);
	m_column_length = iFloor((header().box().max.x - header().box().min.x) / header().cell_size() + EPS_L + 1.5f);
	m_access_mask.assign(header().vertex_count(), true);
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

CLevelGraph::~CLevelGraph()
{
	if (m_nodes_allocated)
		xr_free(m_nodes);
	FS.r_close(m_reader);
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
	const u32 count = header().vertex_count();
	const float cell = header().cell_size();
	if (!count || !m_row_length || !(cell > EPS_L))
		return (false);

	const float fx = (position.x - header().box().min.x) / cell;
	const float fz = (position.z - header().box().min.z) / cell;
	if (!(_abs(fx) < 1000000.f) || !(_abs(fz) < 1000000.f)) // not a number fails here too
		return (false);

	const int cx = iFloor(fx + .5f);
	const int cz = iFloor(fz + .5f);
	const CVertex* const B = m_nodes;
	const CVertex* const E = m_nodes + count;
	const int max_x = int((E - 1)->position().xz() / m_row_length); // sorted: the last node has the largest x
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
		const u32 xz0 = u32(x) * m_row_length + u32(z0);
		const u32 xz1 = u32(x) * m_row_length + u32(z1);
		work += 24;
		for (const CVertex* I = std::lower_bound(B, E, xz0); (I != E) && (I->position().xz() <= xz1); ++I)
		{
			++work;
			const float dist = distance(position, I);
			const u32 id = u32(I - B);
			if ((dist < best) || ((dist == best) && (selected != u32(-1)) && (id < selected)))
			{
				best = dist;
				selected = id;
			}
		}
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
	for (u32 i = 0; i < header().vertex_count(); ++i)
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
	CVertex* B = m_nodes;
	CVertex* E = m_nodes + header().vertex_count();
	CVertex* I = std::lower_bound(B, E, _vertex_position.xz());
	if ((I == E) || ((*I).position().xz() != _vertex_position.xz()))
		return (u32(-1));

	u32 best_vertex_id = u32(I - B);
	float y = vertex_plane_y(best_vertex_id, position.x, position.z);
	for (++I; I != E; ++I)
	{
		if ((*I).position().xz() != _vertex_position.xz())
			break;

		u32 new_vertex_id = u32(I - B);
		float _y = vertex_plane_y(new_vertex_id, position.x, position.z);
		if (y <= position.y)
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
	}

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

	CVertex const* B = m_nodes;
	CVertex const* E = m_nodes + header().vertex_count();
	u32 start_x = (u32)_max(0, int(x) - max_guess_vertex_count);
	u32 stop_x = _min(max_x(), x + (u32)max_guess_vertex_count);
	u32 start_z = (u32)_max(0, int(z) - max_guess_vertex_count);
	u32 stop_z = _min(max_z(), z + (u32)max_guess_vertex_count);
	for (u32 i = start_x; i <= stop_x; ++i)
	{
		for (u32 j = start_z; j <= stop_z; ++j)
		{
			u32 test_xz = i * m_row_length + j;
			CVertex const* I = std::lower_bound(B, E, test_xz);
			if (I == E)
				continue;

			if ((*I).position().xz() != test_xz)
				continue;

			u32 best_vertex_id = u32(I - B);
			contour(vertex_contour, best_vertex_id);
			float best_distance = nearest(best_point, position, vertex_contour);
			for (++I; I != E; ++I)
			{
				if ((*I).position().xz() != test_xz)
					break;

				u32 vertex_id = u32(I - B);
				Fvector point;
				contour(vertex_contour, vertex_id);
				float distance = nearest(point, position, vertex_contour);
				if (distance >= best_distance)
					continue;

				best_point = point;
				best_distance = distance;
				best_vertex_id = vertex_id;
			}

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
