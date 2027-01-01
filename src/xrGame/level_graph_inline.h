////////////////////////////////////////////////////////////////////////////
//	Module 		: level_graph_inline.h
//	Created 	: 02.10.2001
//  Modified 	: 11.11.2003
//	Author		: Oles Shihkovtsov, Dmitriy Iassenev
//	Description : Level graph inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

IC const CLevelGraph::CHeader& CLevelGraph::header() const
{
	return (*m_header);
}

ICF bool CLevelGraph::valid_vertex_id(u32 id) const
{
	// The first half answers for each node of a stock level without reading memory: this stands in the innermost loop
	// of the path search
	return ((id < m_count) || (any_vertex(id)->position().xz() != u32(-1)));
}

ICF CLevelGraph::CVertex* CLevelGraph::vertex(const u32 vertex_id) const
{
	const size_t slot = m_slot[vertex_id >> slot_shift];
	if (!slot && m_world) // never on a stock level: its nodes lie in the slots from 1 on
		empty_read(vertex_id);
	return (m_slots + ((slot << slot_shift) | (vertex_id & (slot_size - 1))));
}

ICF u32 CLevelGraph::vertex(const CVertex* vertex_p) const
{
	const size_t place = size_t(vertex_p - m_slots);
	VERIFY((vertex_p >= m_slots) && ((place >> slot_shift) < m_slot_page.size()));
	return ((m_slot_page[place >> slot_shift] << slot_shift) | u32(place & (slot_size - 1)));
}

ICF u32 CLevelGraph::vertex(const CVertex& vertex_r) const
{
	return (vertex(&vertex_r));
}

IC void CLevelGraph::unpack_xz(const CLevelGraph::CPosition& vertex_position, u32& x, u32& z) const
{
	VERIFY(vertex_position.xz() < u32(-1));
	x = vertex_position.xz() / m_row_length;
	z = vertex_position.xz() % m_row_length;
}

IC void CLevelGraph::unpack_xz(const CLevelGraph::CPosition& vertex_position, int& x, int& z) const
{
	u32 _x, _z;
	unpack_xz(vertex_position, _x, _z);
	x = (int)_x;
	z = (int)_z;
}

IC void CLevelGraph::unpack_xz(const CLevelGraph::CPosition& vertex_position, float& x, float& z) const
{
	u32 _x, _z;
	unpack_xz(vertex_position, _x, _z);
	x = float(_x) * header().cell_size() + header().box().min.x;
	z = float(_z) * header().cell_size() + header().box().min.z;
}

template <typename T>
IC void CLevelGraph::unpack_xz(const CLevelGraph::CVertex& vertex, T& x, T& z) const
{
	unpack_xz(vertex.position(), x, z);
}

template <typename T>
IC void CLevelGraph::unpack_xz(const CLevelGraph::CVertex* vertex, T& x, T& z) const
{
	unpack_xz(*vertex, x, z);
}

ICF const Fvector CLevelGraph::vertex_position(const CLevelGraph::CPosition& source_position) const
{
	Fvector dest_position;
	unpack_xz(source_position, dest_position.x, dest_position.z);
	dest_position.y = (float(source_position.y()) / 65535) * header().factor_y() + header().box().min.y;
	return (dest_position);
}

ICF const Fvector& CLevelGraph::vertex_position(Fvector& dest_position,
                                                const CLevelGraph::CPosition& source_position) const
{
	return (dest_position = vertex_position(source_position));
}

IC const CLevelGraph::CPosition& CLevelGraph::vertex_position(CLevelGraph::CPosition& dest_position,
                                                              const Fvector& source_position) const
{
	VERIFY(iFloor((source_position.z - header().box().min.z)/header().cell_size() + .5f) < (int)m_row_length);
	int pxz = iFloor((source_position.x - header().box().min.x) / header().cell_size() + .5f) * m_row_length + iFloor(
		(source_position.z - header().box().min.z) / header().cell_size() + .5f);
	int py = iFloor(65535.f * (source_position.y - header().box().min.y) / header().factor_y() + EPS_S);
	VERIFY(pxz >= 0);
	dest_position.xz(u32(pxz));
	clamp(py, 0, 65535);
	dest_position.y(u16(py));
	return (dest_position);
}

IC const Fvector CLevelGraph::vertex_position(u32 vertex_id) const
{
	const CVertex* const node = any_vertex(vertex_id);
	if ((node->position().xz() == u32(-1)) && m_world)
		return (far_position(vertex_id));
	Fvector t = vertex_position(node);
	return (t);
}

IC const Fvector CLevelGraph::vertex_position(const CLevelGraph::CVertex& vertex) const
{
	Fvector position;
	vertex_position(position, vertex.position());
	return (position);
}

IC const Fvector CLevelGraph::vertex_position(const CLevelGraph::CVertex* vertex) const
{
	return (vertex_position(*vertex));
}

IC const CLevelGraph::CPosition CLevelGraph::vertex_position(const Fvector& position) const
{
	CLevelGraph::CPosition _vertex_position;
	return (vertex_position(_vertex_position, position));
}

IC bool CLevelGraph::inside(const CLevelGraph::CVertex& vertex, const CLevelGraph::CPosition& vertex_position) const
{
	return (vertex_position.xz() == vertex.position().xz());
}

IC bool CLevelGraph::inside(const CLevelGraph::CVertex& vertex, const Fvector& position) const
{
	if (!valid_vertex_position(position))
		return (false);
	return (inside(vertex, vertex_position(position)));
}

IC bool CLevelGraph::inside(const CVertex* vertex, const CLevelGraph::CPosition& vertex_position) const
{
	return (inside(*vertex, vertex_position));
}

IC bool CLevelGraph::inside(const CVertex* vertex, const Fvector& position) const
{
	return (inside(*vertex, position));
}

IC bool CLevelGraph::inside(const u32 vertex_id, const CLevelGraph::CPosition& vertex_position) const
{
	return (inside(vertex(vertex_id), vertex_position));
}

IC bool CLevelGraph::inside(const u32 vertex_id, const Fvector& position) const
{
	bool b = inside(vertex(vertex_id), position);
	return (b);
}

IC bool CLevelGraph::inside(const CLevelGraph::CVertex& vertex, const CLevelGraph::CPosition& _vertex_position,
                            const float epsilon) const
{
	return (inside(vertex, _vertex_position) && (_abs(vertex_position(vertex).y - vertex_position(_vertex_position).y)
		<= epsilon));
}

IC bool CLevelGraph::inside(const CLevelGraph::CVertex& vertex, const Fvector& position, const float epsilon) const
{
	if (!valid_vertex_position(position))
		return (false);
	return (inside(vertex, vertex_position(position), epsilon));
}

IC bool CLevelGraph::inside(const CVertex* vertex, const CLevelGraph::CPosition& vertex_position,
                            const float epsilon) const
{
	return (inside(*vertex, vertex_position, epsilon));
}

IC bool CLevelGraph::inside(const CVertex* vertex, const Fvector& position, const float epsilon) const
{
	return (inside(*vertex, position, epsilon));
}

IC bool CLevelGraph::inside(const u32 vertex_id, const CLevelGraph::CPosition& vertex_position,
                            const float epsilon) const
{
	return (inside(vertex(vertex_id), vertex_position, epsilon));
}

IC bool CLevelGraph::inside(const u32 vertex_id, const Fvector& position, const float epsilon) const
{
	return (inside(vertex(vertex_id), position, epsilon));
}

IC bool CLevelGraph::inside(const u32 vertex_id, const Fvector2& position) const
{
	int pxz = iFloor((position.x - header().box().min.x) / header().cell_size() + .5f) * m_row_length + iFloor(
		(position.y - header().box().min.z) / header().cell_size() + .5f);
	if (pxz < 0 || pxz >= int(m_row_length * m_column_length))
		return false;
	bool b = vertex(vertex_id)->position().xz() == u32(pxz);
	return (b);
}

IC float CLevelGraph::vertex_plane_y(const CLevelGraph::CVertex& vertex, const float X, const float Z) const
{
	Fvector DUP, normal, v, v1, P;
	Fplane PL;

	DUP.set(0, 1, 0);
	pvDecompress(normal, vertex.plane());
	vertex_position(P, vertex.position());
	PL.build(P, normal);
	v.set(X, P.y, Z);
	PL.intersectRayPoint(v, DUP, v1);
	return (v1.y);
}

IC float CLevelGraph::vertex_plane_y(const CLevelGraph::CVertex& vertex) const
{
	float x, z;
	unpack_xz(vertex, x, z);
	return (vertex_plane_y(vertex, x, z));
}

IC float CLevelGraph::vertex_plane_y(const CLevelGraph::CVertex* vertex, const float X, const float Z) const
{
	return (vertex_plane_y(*vertex, X, Z));
}

IC float CLevelGraph::vertex_plane_y(const CLevelGraph::CVertex* vertex) const
{
	return (vertex_plane_y(*vertex));
}

IC float CLevelGraph::vertex_plane_y(const u32 vertex_id, const float X, const float Z) const
{
	const CVertex* const node = any_vertex(vertex_id);
	if ((node->position().xz() == u32(-1)) && m_world)
		return (far_position(vertex_id).y);
	return (vertex_plane_y(node, X, Z));
}

IC float CLevelGraph::vertex_plane_y(const u32 vertex_id) const
{
	const CVertex* const node = any_vertex(vertex_id);
	if ((node->position().xz() == u32(-1)) && m_world)
		return (far_position(vertex_id).y);
	return (vertex_plane_y(node));
}

ICF u32 CLevelGraph::CHeader::version() const
{
	return (hdrNODES::version);
}

ICF u32 CLevelGraph::CHeader::vertex_count() const
{
	return (count);
}

ICF float CLevelGraph::CHeader::cell_size() const
{
	return (size);
}

ICF float CLevelGraph::CHeader::factor_y() const
{
	return (size_y);
}

ICF const Fbox& CLevelGraph::CHeader::box() const
{
	return (aabb);
}

ICF const xrGUID& CLevelGraph::CHeader::guid() const
{
	return (hdrNODES::guid);
}

ICF u32 CLevelGraph::CVertex::link(int index) const
{
	return (m_link[index]);
}

ICF u16 CLevelGraph::CVertex::high_cover(u8 index) const
{
	return (m_high.cover(index));
}

ICF u16 CLevelGraph::CVertex::low_cover(u8 index) const
{
	return (m_low.cover(index));
}

ICF u16 CLevelGraph::CVertex::plane() const
{
	return (m_plane);
}

ICF const CLevelGraph::CPosition& CLevelGraph::CVertex::position() const
{
	return (m_position);
}

ICF bool CLevelGraph::CVertex::operator<(const CLevelGraph::CVertex& vertex) const
{
	return (position().xz() < vertex.position().xz());
}

ICF bool CLevelGraph::CVertex::operator>(const CLevelGraph::CVertex& vertex) const
{
	return (position().xz() > vertex.position().xz());
}

ICF bool CLevelGraph::CVertex::operator==(const CLevelGraph::CVertex& vertex) const
{
	return (position().xz() == vertex.position().xz());
}

IC const GameGraph::_LEVEL_ID& CLevelGraph::level_id() const
{
	return (m_level_id);
}

IC void CLevelGraph::level_id(const GameGraph::_LEVEL_ID& level_id)
{
	m_level_id = level_id;
}

IC void CLevelGraph::begin(const CVertex& vertex, const_iterator& begin, const_iterator& end) const
{
	begin = 0;
	end = 4;
}

IC void CLevelGraph::begin(const CVertex* _vertex, const_iterator& _begin, const_iterator& end) const
{
	begin(*_vertex, _begin, end);
}

IC void CLevelGraph::begin(const u32 vertex_id, const_iterator& _begin, const_iterator& end) const
{
	begin(vertex(vertex_id), _begin, end);
}

IC u32 CLevelGraph::value(const CVertex& vertex, const_iterator& i) const
{
	return (vertex.link(i));
}

IC u32 CLevelGraph::value(const CVertex* vertex, const_iterator& i) const
{
	return (value(*vertex, i));
}

IC u32 CLevelGraph::value(const u32 vertex_id, const_iterator& i) const
{
	return (value(vertex(vertex_id), i));
}

IC bool CLevelGraph::is_accessible(const u32 vertex_id) const
{
	return (valid_vertex_id(vertex_id) && m_access_mask[mask_place(vertex_id)] && !(g_path_context && g_path_context->masked(vertex_id)));
}

IC void CLevelGraph::set_invalid_vertex(u32& vertex_id, CVertex** vertex) const
{
	vertex_id = u32(-1);
	VERIFY(!valid_vertex_id(vertex_id));
	if (vertex)
		*vertex = NULL;
}

IC const u32 CLevelGraph::vertex_id(const CLevelGraph::CVertex* vertex) const
{
	return (this->vertex(vertex));
}

IC Fvector CLevelGraph::v3d(const Fvector2& vector2d) const
{
	return (Fvector().set(vector2d.x, 0.f, vector2d.y));
}

IC Fvector2 CLevelGraph::v2d(const Fvector& vector3d) const
{
	return (Fvector2().set(vector3d.x, vector3d.z));
}

template <bool bAssignY, typename T>
IC bool CLevelGraph::create_straight_path(u32 start_vertex_id, const Fvector2& start_point,
                                          const Fvector2& finish_point, xr_vector<T>& tpaOutputPoints, const T& example,
                                          bool bAddFirstPoint, bool bClearPath) const
{
	if (!valid_vertex_position(v3d(finish_point)))
		return (false);

	u32 cur_vertex_id = start_vertex_id, prev_vertex_id = start_vertex_id;
	Fbox2 box;
	Fvector2 identity, start, dest, dir;
	T path_node = example;

	identity.x = identity.y = header().cell_size() / 2.f;
	start = start_point;
	dest = finish_point;
	dir.sub(dest, start);
	u32 dest_xz = vertex_position(v3d(dest)).xz();
	Fvector2 temp;
	Fvector pos3d;
	unpack_xz(vertex(start_vertex_id), temp.x, temp.y);

	if (bClearPath)
		tpaOutputPoints.clear();

	if (bAddFirstPoint)
	{
		pos3d = v3d(start_point);
		if (bAssignY)
			pos3d.y = vertex_plane_y(start_vertex_id, start_point.x, start_point.y);
		path_node.set_position(pos3d);
		path_node.set_vertex_id(start_vertex_id);
		tpaOutputPoints.push_back(path_node);
	}

	if (vertex(start_vertex_id)->position().xz() == dest_xz)
	{
		Fvector tIntersectPoint = v3d(dest);
		if (bAssignY)
			tIntersectPoint.y = vertex_plane_y(vertex(cur_vertex_id), tIntersectPoint.x, tIntersectPoint.z);
		path_node.set_position(tIntersectPoint);
		path_node.set_vertex_id(start_vertex_id);
		tpaOutputPoints.push_back(path_node);
		return (true);
	}


	float cur_sqr = _sqr(temp.x - dest.x) + _sqr(temp.y - dest.y);
	for (;;)
	{
		const_iterator I, E;
		begin(cur_vertex_id, I, E);
		bool found = false;
		for (; I != E; ++I)
		{
			u32 next_vertex_id = value(cur_vertex_id, I);
			if ((next_vertex_id == prev_vertex_id) || !valid_vertex_id(next_vertex_id))
				continue;
			CVertex* v = vertex(next_vertex_id);
			unpack_xz(v, temp.x, temp.y);
			box.min = box.max = temp;
			box.grow(identity);
			if (box.pick_exact(start, dir))
			{
				Fvector2 temp;
				temp.add(box.min, box.max);
				temp.mul(.5f);
				float dist = _sqr(temp.x - dest.x) + _sqr(temp.y - dest.y);
				if ((dist > cur_sqr) && (dest_xz != v->position().xz()))
					continue;

				if (!is_accessible(next_vertex_id))
					return (false);

				cur_sqr = dist;

				Fvector2 next1, next2;
#ifdef DEBUG
				next1			= next2 = Fvector2().set(0.f,0.f);
#endif
				Fvector tIntersectPoint;

				switch (I)
				{
				case 0:
					{
						next1 = box.max;
						next2.set(box.max.x, box.min.y);
						break;
					}
				case 1:
					{
						next1 = box.min;
						next2.set(box.max.x, box.min.y);
						break;
					}
				case 2:
					{
						next1 = box.min;
						next2.set(box.min.x, box.max.y);
						break;
					}
				case 3:
					{
						next1 = box.max;
						next2.set(box.min.x, box.max.y);
						break;
					}
				default: NODEFAULT;
				}
#ifdef DEBUG
				VERIFY			(_valid(next1));
				VERIFY			(_valid(next2));
				u32				dwIntersect = 
#endif
				intersect_no_check(start_point.x, start_point.y, finish_point.x, finish_point.y, next1.x, next1.y,
				                   next2.x, next2.y, &tIntersectPoint.x, &tIntersectPoint.z);
#ifdef DEBUG
				VERIFY			(dwIntersect);
				VERIFY			(_valid(tIntersectPoint.x));
				VERIFY			(_valid(tIntersectPoint.z));
#endif

				clamp(tIntersectPoint.x, _min(next1.x, next2.x), _max(next1.x, next2.x));
				clamp(tIntersectPoint.z, _min(next1.y, next2.y), _max(next1.y, next2.y));
				if (bAssignY)
					tIntersectPoint.y = vertex_plane_y(vertex(cur_vertex_id), tIntersectPoint.x, tIntersectPoint.z);
				path_node.set_position(tIntersectPoint);
				path_node.set_vertex_id(next_vertex_id);
				tpaOutputPoints.push_back(path_node);

				if (dest_xz == v->position().xz()/**box.contains(dest)/**/)
				{
					tIntersectPoint = v3d(dest);
					if (bAssignY)
						tIntersectPoint.y = vertex_plane_y(vertex(cur_vertex_id), tIntersectPoint.x, tIntersectPoint.z);
					path_node.set_position(tIntersectPoint);
					path_node.set_vertex_id(next_vertex_id);
					tpaOutputPoints.push_back(path_node);
					return (true);
				}
				found = true;
				prev_vertex_id = cur_vertex_id;
				cur_vertex_id = next_vertex_id;
#ifdef DEBUG
				if (tpaOutputPoints.size() > 100000) {
					Msg			(
						"CLevelGraph::create_straight_path : Loop became infinite (%d,[%f][%f][%f],[%f][%f][%f])",
						start_vertex_id,
						VPUSH(v3d(start_point)),
						VPUSH(v3d(finish_point))
					);
					xrLogger::FlushLog	();
					R_ASSERT2	(false,"Loop became infinite :-( call Dima and SAVE YOUR LOG!");
				}
#endif
				break;
			}
		}
		if (!found)
			return (false);
	}
}

template <typename T>
IC void CLevelGraph::assign_y_values(xr_vector<T>& path)
{
	Fvector DUP = {0, 1, 0}, normal, v1, P = {0, 0, 0};
	Fplane PL;
	const CVertex* _vertex;
	u32 prev_id = u32(-1);

	xr_vector<T>::iterator I = path.begin();
	xr_vector<T>::iterator E = path.end();
	for (; I != E; ++I)
	{
		if (prev_id != (*I).get_vertex_id())
		{
			_vertex = vertex((*I).get_vertex_id());
			pvDecompress(normal, _vertex->plane());
			vertex_position(P, _vertex->position());
			PL.build(P, normal);
			prev_id = (*I).get_vertex_id();
		}
		(*I).get_position().y = P.y;
		PL.intersectRayPoint((*I).get_position(), DUP, v1);
		(*I).get_position().y = v1.y;
	}
}

IC u32 CLevelGraph::row_length() const
{
	return (m_row_length);
}

IC bool CLevelGraph::valid_vertex_position(const Fvector& position) const
{
	const Fbox* box = &header().box();
	if ((position.x < box->min.x - header().cell_size() * .5f) || (position.x > box->max.x + header().cell_size() * .5f)
		|| (position.z < box->min.z - header().cell_size() * .5f) || (position.z > box->max.z + header().cell_size() *
			.5f))
		return (false);

	if (!(iFloor((position.z - box->min.z) / header().cell_size() + .5f) < (int)m_row_length))
		return (false);

	if (!(iFloor((position.x - box->min.x) / header().cell_size() + .5f) < (int)m_column_length))
		return (false);

	return (vertex_position(position).xz() < u32(-1));
}


IC void CLevelGraph::set_mask(const xr_vector<u32>& mask)
{
	xr_vector<u32>::const_iterator I = mask.begin();
	xr_vector<u32>::const_iterator E = mask.end();
	for (; I != E; ++I)
		set_mask(*I);
}

IC void CLevelGraph::set_mask_no_check(const xr_vector<u32>& mask)
{
	xr_vector<u32>::const_iterator I = mask.begin();
	xr_vector<u32>::const_iterator E = mask.end();
	for (; I != E; ++I)
		set_mask_no_check(*I);
}

IC void CLevelGraph::clear_mask(const xr_vector<u32>& mask)
{
	xr_vector<u32>::const_iterator I = mask.begin();
	xr_vector<u32>::const_iterator E = mask.end();
	for (; I != E; ++I)
		clear_mask(*I);
}

IC void CLevelGraph::clear_mask_no_check(const xr_vector<u32>& mask)
{
	xr_vector<u32>::const_iterator I = mask.begin();
	xr_vector<u32>::const_iterator E = mask.end();
	for (; I != E; ++I)
		clear_mask_no_check(*I);
}

IC void CLevelGraph::set_mask(u32 vertex_id)
{
	VERIFY(g_path_context || m_access_mask[mask_place(vertex_id)]);
	set_mask_no_check(vertex_id);
}

IC void CLevelGraph::set_mask_no_check(u32 vertex_id)
{
	if (g_path_context)
		g_path_context->mask(vertex_id);
	else
		m_access_mask[mask_place(vertex_id)] = false;
}

IC void CLevelGraph::clear_mask(u32 vertex_id)
{
	VERIFY(g_path_context || !m_access_mask[mask_place(vertex_id)]);
	clear_mask_no_check(vertex_id);
}

IC void CLevelGraph::clear_mask_no_check(u32 vertex_id)
{
	if (g_path_context)
		g_path_context->unmask(vertex_id);
	else
		m_access_mask[mask_place(vertex_id)] = true;
}

// The nodes of a stock level are sorted by their packed cell number (x * row length + z)
template <typename F>
IC bool CLevelGraph::for_xz(const u32 xz, const F& fn) const
{
	if (m_world)
	{
		const u32 x = xz / m_row_length, z = xz % m_row_length;
		if (x > m_last_column)
			return (true);
		const u32 id = page_entry(x, z) << slot_shift | page_local(x, z);
		const CVertex& node = *any_vertex(id);
		return ((node.position().xz() != xz) || fn(id, node));
	}
	const CVertex* const E = m_nodes + m_count;
	const CVertex* I = std::lower_bound((const CVertex*)m_nodes, E, xz,
	                                    [](const CVertex& node, const u32 value) { return (node.position().xz() < value); });
	for (; (I != E) && (I->position().xz() == xz); ++I)
		if (!fn(u32(I - m_nodes), *I))
			return (false);
	return (true);
}

template <typename F>
IC bool CLevelGraph::for_cell(const u32 x, const u32 z, const F& fn) const
{
	if ((x > m_last_column) || (z >= m_row_length))
		return (true);
	return (for_xz(x * m_row_length + z, fn));
}

template <typename F>
IC bool CLevelGraph::for_rect(int x0, int x1, int z0, int z1, const F& fn) const
{
	x0 = _max(x0, 0);
	z0 = _max(z0, 0);
	x1 = _min(x1, int(m_last_column));
	z1 = _min(z1, int(m_row_length) - 1);
	if (z0 > z1)
		return (true);

	if (m_world)
	{
		for (int x = x0; x <= x1; ++x)
			for (int z = z0; z <= z1;)
			{
				// what the rectangle has of this column in one page
				const int end = _min(z1, int((u32(z) / page_cells + 1) * page_cells) - 1);
				const u32 entry = page_entry(u32(x), u32(z));
				if (m_slot[entry])
				{
					u32 id = entry << slot_shift | page_local(u32(x), u32(z));
					const CVertex* node = any_vertex(id);
					for (; z <= end; ++z, ++id, ++node)
						if ((node->position().xz() != u32(-1)) && !fn(id, *node))
							return (false);
				}
				z = end + 1;
			}
		return (true);
	}

	const CVertex* const E = m_nodes + m_count;
	for (int x = x0; x <= x1; ++x)
	{
		const u32 xz0 = u32(x) * m_row_length + u32(z0);
		const u32 xz1 = u32(x) * m_row_length + u32(z1);
		const CVertex* I = std::lower_bound((const CVertex*)m_nodes, E, xz0,
		                                    [](const CVertex& node, const u32 value) { return (node.position().xz() < value); });
		for (; (I != E) && (I->position().xz() <= xz1); ++I)
			if (!fn(u32(I - m_nodes), *I))
				return (false);
	}
	return (true);
}

template <typename F>
IC bool CLevelGraph::for_sorted_cell(const u32 xz, const u32 near_id, const F& fn) const
{
	if (m_world)
		return (for_xz(xz, fn));
	u32 n = near_id;
	if ((n >= m_sorted_begin) && (n < m_count) && (m_nodes[n].position().xz() == xz))
	{
		while ((n > m_sorted_begin) && (m_nodes[n - 1].position().xz() == xz))
			--n;
	}
	else
	{
		u32 end = m_count;
		for (n = m_sorted_begin; n < end;)
		{
			const u32 middle = n + (end - n) / 2;
			if (m_nodes[middle].position().xz() < xz)
				n = middle + 1;
			else
				end = middle;
		}
	}

	for (; (n < m_count) && (m_nodes[n].position().xz() == xz); ++n)
		if (!fn(n, m_nodes[n]))
			return (false);
	return (true);
}

IC void CLevelGraph::flat_range(const Fvector& min_position, const Fvector& max_position, const_vertex_iterator& I,
                                const_vertex_iterator& E) const
{
	const const_vertex_iterator first = m_nodes, last = m_nodes + m_count;

	if (valid_vertex_position(min_position))
		I = std::lower_bound(first, last, vertex_position(min_position).xz(), &vertex::predicate2);
	else
		I = first;

	if (valid_vertex_position(max_position))
	{
		E = std::upper_bound(first, last, vertex_position(max_position).xz(), &vertex::predicate);
		if (E != last)
			++E;
	}
	else
		E = last;
}

template <typename P>
IC void CLevelGraph::iterate_vertices(const Fvector& min_position, const Fvector& max_position,
                                      const P& predicate) const
{
	if (m_world)
	{
		iterate_vertices(min_position, max_position, min_position.z, max_position.z, predicate);
		return;
	}
	const_vertex_iterator I, E;
	flat_range(min_position, max_position, I, E);
	for (; I != E; ++I)
		predicate(*I);
}

template <typename P>
IC void CLevelGraph::iterate_vertices(const Fvector& min_position, const Fvector& max_position, float z_min,
                                      float z_max, const P& predicate) const
{
	if (m_world)
	{
		const auto cell_of = [this](const float value, const float low)
		{
			return (iFloor(clampr((value - low) / header().cell_size() + .5f, -1.f, float(m_row_length))));
		};
		const Fvector& low = header().box().min;
		for_rect(cell_of(min_position.x, low.x), cell_of(max_position.x, low.x), cell_of(z_min, low.z) - 1, cell_of(z_max, low.z) + 1,
		         [&predicate](u32, const CVertex& node)
		         {
			         predicate(node);
			         return (true);
		         });
		return;
	}
	const_vertex_iterator I, E;
	flat_range(min_position, max_position, I, E);

	// The vertices are sorted by column (x) and then by z. The range above holds whole columns, so its
	// length grows with the width of the level; inside a column the wanted part is found by search
	const float cell = header().cell_size();
	const float row_max = float(m_row_length - 1);
	float f0 = (z_min - header().box().min.z) / cell - 1.f;
	float f1 = (z_max - header().box().min.z) / cell + 2.f;
	if ((f1 < 0.f) || (f0 > row_max) || !(f0 <= f1))
		return;
	const u32 z0 = (f0 > 0.f) ? u32(iFloor(f0)) : 0;
	const u32 z1 = (f1 < row_max) ? u32(iFloor(f1)) : (m_row_length - 1);

	while (I != E)
	{
		const u32 xz = I->position().xz();
		const u32 column = xz / m_row_length;
		const u32 z = xz - column * m_row_length;
		if (z < z0)
		{
			I = std::lower_bound(I, E, column * m_row_length + z0, &vertex::predicate2);
			continue;
		}
		if (z > z1)
		{
			const u64 next = u64(column + 1) * m_row_length + z0;
			if (next > u64(u32(-1)))
				return;
			I = std::lower_bound(I, E, u32(next), &vertex::predicate2);
			continue;
		}
		predicate(*I);
		++I;
	}
}

IC u32 CLevelGraph::max_x() const
{
	return (m_max_x);
}

IC u32 CLevelGraph::max_z() const
{
	return (m_max_z);
}

IC bool operator<(const CLevelGraph::CVertex& vertex, const u32& vertex_xz)
{
	return (vertex.position().xz() < vertex_xz);
}

IC bool operator>(const CLevelGraph::CVertex& vertex, const u32& vertex_xz)
{
	return (vertex.position().xz() > vertex_xz);
}

IC bool operator==(const CLevelGraph::CVertex& vertex, const u32& vertex_xz)
{
	return (vertex.position().xz() == vertex_xz);
}

IC bool operator<(const u32& vertex_xz, const CLevelGraph::CVertex& vertex)
{
	return (vertex_xz < vertex.position().xz());
}

IC bool operator>(const u32& vertex_xz, const CLevelGraph::CVertex& vertex)
{
	return (vertex_xz > vertex.position().xz());
}

IC bool operator==(const u32& vertex_xz, const CLevelGraph::CVertex& vertex)
{
	return (vertex_xz == vertex.position().xz());
}
