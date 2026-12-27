////////////////////////////////////////////////////////////////////////////
//	Module 		: path_manager_level_inline.h
//	Created 	: 21.03.2002
//  Modified 	: 03.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Level path manager inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#define TEMPLATE_SPECIALIZATION \
	template <\
		typename _DataStorage,\
		typename _dist_type,\
		typename _index_type,\
		typename _iteration_type\
	>

#define CLevelPathManager CPathManager<\
	CLevelGraph,\
	_DataStorage,\
	SBaseParameters<\
		_dist_type,\
		_index_type,\
		_iteration_type\
	>,\
	_dist_type,\
	_index_type,\
	_iteration_type\
>

TEMPLATE_SPECIALIZATION
CLevelPathManager::~CPathManager()
{
}

TEMPLATE_SPECIALIZATION
IC void CLevelPathManager::setup(
	const _Graph* _graph,
	_DataStorage* _data_storage,
	xr_vector<_index_type>* _path,
	const _index_type& _start_node_index,
	const _index_type& _goal_node_index,
	const _Parameters& parameters
)
{
	inherited::setup(
		_graph,
		_data_storage,
		_path,
		_start_node_index,
		_goal_node_index,
		parameters
	);
	m_distance_xz = graph->header().cell_size();
	m_sqr_distance_xz = _sqr(graph->header().cell_size());
	m_goal_check_count = u32(-1);
#ifndef AI_COMPILER
	if (graph->large())
	{
		// The default limit suits levels of about a kilometre. Here a way round a wide obstacle needs more
		if (max_visited_node_count == 65500)
			max_visited_node_count = u32(_Graph::large_visited_node_count);
		m_goal_check_count = u32(_Graph::goal_check_node_count);
		// f starts at 2d (d: the straight distance in cells times the cell size), falls to the length of the
		// path on the way to the goal and rises on a way round an obstacle. The buckets cover d to 3d + 2000,
		// for a near goal d to d + 5700 (a bucket then spans one step of 0.7): it may lie behind a long wall. What lies above
		// shares the last one. With the fixed range of 2000 every search longer than a
		// kilometre sorted its whole front in the last bucket
		if (graph->valid_vertex_id(_start_node_index) && graph->valid_vertex_id(_goal_node_index))
		{
			int sx, sz, gx, gz;
			graph->unpack_xz(*graph->vertex(_start_node_index), sx, sz);
			graph->unpack_xz(*graph->vertex(_goal_node_index), gx, gz);
			const _dist_type d = m_distance_xz * _dist_type(_abs(gx - sx) + _abs(gz - sz));
			_data_storage->set_min_bucket_value(d);
			_data_storage->set_max_bucket_value(_max(3 * d + _dist_type(2000), d + _dist_type(5700)));
			// In a wide front thousands of nodes have the same f but for the rounding of their g. Kept in order, a
			// search up to the node limit walked a billion steps through them: one to three seconds
			_data_storage->set_sorted(false);
		}
	}
#endif // AI_COMPILER
	//		square_size_y			= _sqr((float)(graph->header().factor_y()/32767.0));
	//		size_y					= (float)(graph->header().factor_y()/32767.0);
}

TEMPLATE_SPECIALIZATION
IC void CLevelPathManager::init()
{
	const _Graph::CVertex& tNode1 = *graph->vertex(start_node_index);
	graph->unpack_xz(tNode1, x2, z2);
	//		y2						= (float)(tNode1.position().y());

	const _Graph::CVertex& tNode2 = *graph->vertex(goal_node_index);
	graph->unpack_xz(tNode2, x3, z3);
	//		y3						= (float)(tNode2.position().y());
	x1 = x2;
	//		y1						= y2;
	z1 = z2;
}

TEMPLATE_SPECIALIZATION
IC _dist_type CLevelPathManager::evaluate(const _index_type& node_index1, const _index_type& node_index2,
                                          const _Graph::const_iterator&/**i/**/)
{
	VERIFY(graph);

	//		const _Graph::CVertex	&tNode1 = *graph->vertex(node_index2);

	//		y2						= (float)(tNode1.position().y());

	//		return					(_sqrt(square_size_y*(float)_sqr(y2 - y1) + m_sqr_distance_xz));
	return (m_distance_xz); // + (y2 - y1)*size_y);
}

TEMPLATE_SPECIALIZATION
IC _dist_type CLevelPathManager::estimate(const _index_type& node_index) const
{
	VERIFY(graph);
	//		return					(_sqrt((float)(m_sqr_distance_xz*float(_sqr(x3 - x1) + _sqr(z3 - z1)) + square_size_y*(float)_sqr(y3 - y1))));
	return (2 * m_distance_xz * _dist_type(_abs(x3 - x1) + _abs(z3 - z1))); // + _abs(y3 - y1)*size_y);
	//		int						x = _abs(x3 - x1);
	//		int						z = _abs(z3 - z1);
	//		return					(m_distance_xz*_dist_type(_min(x,z)*3 + 2*_abs(x - z)));
}

TEMPLATE_SPECIALIZATION
IC bool CLevelPathManager::is_goal_reached(const _index_type& node_index)
{
	if (node_index == goal_node_index)
		return (true);

	best_node = graph->vertex(node_index);
	graph->unpack_xz(best_node, x1, z1);
	//		y1						= (float)(best_node->position().y());

	return (false);
}

TEMPLATE_SPECIALIZATION
IC bool CLevelPathManager::is_limit_reached(const _iteration_type iteration_count) const
{
	VERIFY(data_storage);
	if (data_storage->get_visited_node_count() >= m_goal_check_count)
	{
		m_goal_check_count = u32(-1);
		if (goal_closed_in())
			return (true);
	}
	return (inherited::is_limit_reached(iteration_count));
}

// True if no way leads to the goal: all nodes are found from which it can be reached, and the start is not one of them.
// Such a goal (inside a closed border, or a node nobody links to) would cost the whole node limit. The links are
// followed backwards, because some lead one way only. A node that links to a found one is either sorted by cell, then
// it lies in the four cells around it, side by side with the others of its cell; or it is one of the few unsorted nodes
// at the front of the level (CLevelGraph::sorted_begin), and those are all looked at before the answer is true.
// False if there are more than goal_check_node_count of them
TEMPLATE_SPECIALIZATION
IC bool CLevelPathManager::goal_closed_in() const
{
	const u32 count = graph->header().vertex_count(), row = graph->row_length(), sorted = graph->sorted_begin();
	const u32 limit = u32(_Graph::goal_check_node_count), table_mask = 4 * limit - 1;

	if (!graph->is_accessible(goal_node_index))
		return (true);
	if (sorted > limit)
		return (false); // a level in no order

	xr_vector<u32> nodes, table; // the nodes found, and the same ones in a hash table
	nodes.reserve(limit);
	table.assign(table_mask + 1, u32(-1));

	// The place of a node in the table, or the free one where it belongs
	const auto place = [&](const u32 n)
	{
		u32 i = (n * 2654435761u) & table_mask;
		while (table[i] != u32(-1) && table[i] != n)
			i = (i + 1) & table_mask;
		return (i);
	};
	// A node that links to a found one. False if the goal is not closed in, or not provably so
	const auto add = [&](const u32 n)
	{
		if (n == start_node_index)
			return (false);
		if (!graph->is_accessible(n))
			return (true);
		const u32 i = place(n);
		if (table[i] == n)
			return (true);
		if (nodes.size() >= limit)
			return (false);
		table[i] = n;
		nodes.push_back(n);
		return (true);
	};

	nodes.push_back(goal_node_index);
	table[place(goal_node_index)] = goal_node_index;

	for (u32 i = 0;;)
	{
		for (; i < nodes.size(); ++i)
		{
			const u32 id = nodes[i];
			const _Graph::CVertex* node = graph->vertex(id);
			const u32 xz = node->position().xz();
			const u32 cells[4] = {xz - row, xz + 1, xz + row, xz - 1}; // in the order of the links
			for (int k = 0; k < 4; ++k)
			{
				// The first sorted node of the cell: near the one this node links to, else by a binary search
				u32 n = node->link(k);
				if (n >= sorted && n < count && graph->vertex(n)->position().xz() == cells[k])
					while (n > sorted && graph->vertex(n - 1)->position().xz() == cells[k])
						--n;
				else
				{
					u32 end = count;
					for (n = sorted; n < end;)
					{
						const u32 middle = n + (end - n) / 2;
						if (graph->vertex(middle)->position().xz() < cells[k])
							n = middle + 1;
						else
							end = middle;
					}
				}

				for (; n < count && graph->vertex(n)->position().xz() == cells[k]; ++n)
				{
					const _Graph::CVertex* other = graph->vertex(n);
					if (other->link(0) != id && other->link(1) != id && other->link(2) != id && other->link(3) != id)
						continue;
					if (!add(n))
						return (false);
				}
			}
		}

		// Nothing more among the sorted nodes. If an unsorted one links to what was found, it goes on from there
		for (u32 n = 0; n < sorted; ++n)
			for (int k = 0; k < 4; ++k)
			{
				const u32 to = graph->vertex(n)->link(k);
				if (to < count && table[place(to)] == to && !add(n))
					return (false);
			}
		if (i == nodes.size())
			return (true);
	}
}

TEMPLATE_SPECIALIZATION
IC bool CLevelPathManager::is_accessible(const _index_type& vertex_id) const
{
	VERIFY(graph);
	//	return					(graph->valid_vertex_id(vertex_id));
	return (graph->is_accessible(vertex_id));
}

TEMPLATE_SPECIALIZATION
IC void CLevelPathManager::begin(const _index_type& vertex_id, _Graph::const_iterator& begin, _Graph::const_iterator& end)
{
	graph->begin(best_node, begin, end);
}

TEMPLATE_SPECIALIZATION
IC const _index_type CLevelPathManager::get_value(_Graph::const_iterator& i) const
{
	return (graph->value(best_node, i));
}

#undef TEMPLATE_SPECIALIZATION
#undef CLevelPathManager
