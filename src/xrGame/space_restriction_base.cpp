////////////////////////////////////////////////////////////////////////////
//	Module 		: space_restriction_base.cpp
//	Created 	: 17.08.2004
//  Modified 	: 27.08.2004
//	Author		: Dmitriy Iassenev
//	Description : Space restriction base
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "space_restriction_base.h"
#include "ai_space.h"
#include "level_graph.h"
#include "space_restrictor.h"
#include "space_restriction.h"
#include "../xrEngine/xr_collide_form.h"

#define DEFAULT_RADIUS EPS_L

bool CSpaceRestrictionBase::inside(u32 level_vertex_id, bool partially_inside)
{
	return (inside(level_vertex_id, partially_inside,DEFAULT_RADIUS));
}

IC Fvector construct_position(u32 level_vertex_id, float x, float z)
{
	return (Fvector().set(x, ai().level_graph().vertex_plane_y(level_vertex_id, x, z), z));
}

IC bool CSpaceRestrictionBase_inside(CSpaceRestrictionBase* self, const Fvector& position, const float& radius)
{
	Fsphere sphere;
	sphere.P = position;
	sphere.R = radius;
	return (self->inside(sphere));
}

bool CSpaceRestrictionBase::inside(u32 level_vertex_id, bool partially_inside, float radius)
{
	const Fvector& position = ai().level_graph().vertex_position(level_vertex_id);
	float offset = ai().level_graph().header().cell_size() * .5f - EPS_L;
	if (partially_inside)
		return (
			CSpaceRestrictionBase_inside(
				this, construct_position(level_vertex_id, position.x + offset, position.z + offset), radius) ||
			CSpaceRestrictionBase_inside(
				this, construct_position(level_vertex_id, position.x + offset, position.z - offset), radius) ||
			CSpaceRestrictionBase_inside(
				this, construct_position(level_vertex_id, position.x - offset, position.z + offset), radius) ||
			CSpaceRestrictionBase_inside(
				this, construct_position(level_vertex_id, position.x - offset, position.z - offset), radius) ||
			CSpaceRestrictionBase_inside(this, Fvector().set(position.x, position.y, position.z), radius)
		);
	else
		return (
			CSpaceRestrictionBase_inside(
				this, construct_position(level_vertex_id, position.x + offset, position.z + offset), radius) &&
			CSpaceRestrictionBase_inside(
				this, construct_position(level_vertex_id, position.x + offset, position.z - offset), radius) &&
			CSpaceRestrictionBase_inside(
				this, construct_position(level_vertex_id, position.x - offset, position.z + offset), radius) &&
			CSpaceRestrictionBase_inside(
				this, construct_position(level_vertex_id, position.x - offset, position.z - offset), radius) &&
			CSpaceRestrictionBase_inside(this, Fvector().set(position.x, position.y, position.z), radius)
		);
}

struct SortByXZ_predicate
{
	IC bool operator()(u32 v0, u32 v1) const
	{
		return (ai().level_graph().vertex(v0)->position().xz() < ai().level_graph().vertex(v1)->position().xz());
	}
};

void CSpaceRestrictionBase::process_borders()
{
	std::sort(m_border.begin(), m_border.end());
	m_border.erase(
		std::unique(
			m_border.begin(),
			m_border.end()
		),
		m_border.end()
	);
	std::sort(m_border.begin(), m_border.end(), SortByXZ_predicate());
}

namespace
{
	const u32 page_shift = 15;

	xr_vector<CSpaceRestrictionBase*> g_by_page; // main thread only
	u32 g_last_owner = 0;

	// CSpaceRestrictor::inside
	bool inside_volume(const border_pages::SVolume& volume, const Fsphere& sphere)
	{
		if (!volume.bounds.intersect(sphere))
			return (false);
		for (const Fsphere& other : volume.spheres)
			if (sphere.intersect(other))
				return (true);
		for (const auto& box : volume.boxes)
		{
			bool inside = true;
			for (const Fplane& plane : box.planes)
				if (plane.classify(sphere.P) > sphere.R)
				{
					inside = false;
					break;
				}
			if (inside)
				return (true);
		}
		return (false);
	}

	// The points CSpaceRestrictionBase::inside asks about
	struct SNodePoints
	{
		Fsphere at[5];

		explicit SNodePoints(const CLevelGraph::CVertex& vertex)
		{
			const CLevelGraph& graph = ai().level_graph();
			const Fvector position = graph.vertex_position(vertex);
			const float offset = graph.header().cell_size() * .5f - EPS_L;
			for (u32 i = 0; i < 4; ++i)
			{
				const float x = position.x + (i & 2 ? -offset : offset), z = position.z + (i & 1 ? -offset : offset);
				at[i].P.set(x, graph.vertex_plane_y(vertex, x, z), z);
				at[i].R = DEFAULT_RADIUS;
			}
			at[4].P = position;
			at[4].R = DEFAULT_RADIUS;
		}
	};

	u32 points_inside(const border_pages::SVolume& volume, const SNodePoints& points)
	{
		u32 result = 0;
		for (const Fsphere& point : points.at)
			result += inside_volume(volume, point) ? 1 : 0;
		return (result);
	}

	// How many of the points lie in any of the volumes
	u32 points_inside(const border_pages::VOLUMES& volumes, const SNodePoints& points)
	{
		u32 result = 0;
		for (const Fsphere& point : points.at)
			for (const auto& volume : volumes)
				if (inside_volume(volume, point))
				{
					++result;
					break;
				}
		return (result);
	}

	// One node: is it on the border, and which neighbours has it. node(id) answers the vertex behind a link, or nullptr
	template <typename F>
	void test_node(const border_pages::VOLUMES& volumes, const u32 id, const CLevelGraph::CVertex& vertex, const F& node,
	               border_pages::SPart& part)
	{
		if (vertex.position().xz() == u32(-1))
			return;
		const Fvector position = ai().level_graph().vertex_position(vertex);
		const float reach = 2.f * ai().level_graph().header().cell_size();
		bool close = false;
		for (const auto& volume : volumes)
			close = close || (_sqr(position.x - volume.bounds.P.x) + _sqr(position.z - volume.bounds.P.z) <= _sqr(volume.bounds.R + reach));
		if (!close)
			return;

		// on the border of one of them, and not wholly inside all of them together
		const SNodePoints points(vertex);
		bool border = false;
		for (const auto& volume : volumes)
		{
			const u32 count = points_inside(volume, points);
			border = border || (count && (count < 5));
		}
		if (!border || (points_inside(volumes, points) == 5))
			return;

		part.ids.push_back(id);
		bool inside = false, outside = false;
		for (int i = 0; i < 4; ++i)
		{
			const u32 link = vertex.link(i);
			const CLevelGraph::CVertex* const other = link == CLevelGraph::no_vertex ? nullptr : node(link);
			if (!other || (other->position().xz() == u32(-1)))
				continue;
			const u32 count = points_inside(volumes, SNodePoints(*other));
			inside = inside || (count == 5);
			outside = outside || !count;
		}
		if (inside)
			part.next_inside.push_back(id);
		if (outside)
			part.next_outside.push_back(id);
	}

	// All loaded nodes near the volumes: fn(id, vertex)
	template <typename F>
	void for_nodes_near(const border_pages::VOLUMES& volumes, const F& fn)
	{
		const CLevelGraph& graph = ai().level_graph();
		const Fbox& box = graph.header().box();
		const float cell = graph.header().cell_size();
		Fvector low, high;
		low.set(flt_max, 0.f, flt_max);
		high.set(-flt_max, 0.f, -flt_max);
		for (const auto& volume : volumes)
		{
			low.x = _min(low.x, volume.bounds.P.x - volume.bounds.R);
			low.z = _min(low.z, volume.bounds.P.z - volume.bounds.R);
			high.x = _max(high.x, volume.bounds.P.x + volume.bounds.R);
			high.z = _max(high.z, volume.bounds.P.z + volume.bounds.R);
		}
		graph.for_rect(iFloor((low.x - box.min.x) / cell) - 2, iFloor((high.x - box.min.x) / cell) + 2,
		               iFloor((low.z - box.min.z) / cell) - 2, iFloor((high.z - box.min.z) / cell) + 2,
		               [&fn](const u32 id, const CLevelGraph::CVertex& vertex)
		               {
			               fn(id, vertex);
			               return (true);
		               });
	}

	border_pages::SPart& part_of(xr_vector<border_pages::SPart>& parts, const u32 page)
	{
		auto I = std::lower_bound(parts.begin(), parts.end(), page,
		                          [](const border_pages::SPart& part, const u32 value) { return (part.page < value); });
		if ((I == parts.end()) || (I->page != page))
		{
			I = parts.insert(I, border_pages::SPart());
			I->page = page;
		}
		return (*I);
	}
}

bool border_pages::tiled()
{
	return (!ai().level_graph().flat_vertex_count());
}

bool border_pages::check_wanted()
{
	return (strstr(Core.Params, "-rsg_ai_pages") != nullptr);
}

// CSpaceRestrictor::prepare
void border_pages::add_volume(VOLUMES& volumes, const CSpaceRestrictor& restrictor)
{
	CCF_Shape* const shape = (CCF_Shape*)restrictor.collidable.model;
	VERIFY(shape);
	volumes.push_back(SVolume());
	SVolume& volume = volumes.back();
	restrictor.Center(volume.bounds.P);
	volume.bounds.R = restrictor.Radius();
	for (const CCF_Shape::shape_def& def : shape->Shapes())
	{
		if (def.type == 0)
		{
			Fsphere sphere;
			restrictor.XFORM().transform_tiny(sphere.P, def.data.sphere.P);
			sphere.R = def.data.sphere.R;
			volume.spheres.push_back(sphere);
			continue;
		}

		static const float corners[8][3] = {
			{-.5f, -.5f, -.5f}, {-.5f, -.5f, +.5f}, {-.5f, +.5f, +.5f}, {-.5f, +.5f, -.5f},
			{+.5f, +.5f, +.5f}, {+.5f, +.5f, -.5f}, {+.5f, -.5f, +.5f}, {+.5f, -.5f, -.5f}
		};
		static const u32 planes[6][3] = {{0, 3, 5}, {1, 2, 3}, {6, 5, 4}, {4, 2, 1}, {3, 2, 4}, {1, 0, 6}};
		Fmatrix transform;
		transform.mul_43(restrictor.XFORM(), def.data.box);
		Fvector B[8];
		for (u32 i = 0; i < 8; ++i)
			transform.transform_tiny(B[i], Fvector().set(corners[i][0], corners[i][1], corners[i][2]));
		SVolume::SBox box;
		for (u32 i = 0; i < 6; ++i)
			box.planes[i].build(B[planes[i][0]], B[planes[i][1]], B[planes[i][2]]);
		volume.boxes.push_back(box);
	}
}

bool border_pages::page_jobs(u32 page, const Fbox& box, JOBS& jobs)
{
	const size_t before = jobs.size();
	for (const CSpaceRestrictionBase* const restriction : g_by_page)
	{
		const u32 owner = restriction->m_page_owner;
		bool close = false;
		for (const SVolume& volume : *restriction->m_volumes)
		{
			const Fvector& p = volume.bounds.P;
			const float reach = volume.bounds.R + 2.f;
			close = close || ((p.x + reach >= box.min.x) && (p.x - reach <= box.max.x) && (p.z + reach >= box.min.z) && (p.z - reach <= box.max.z));
		}
		if (!close || std::any_of(jobs.begin(), jobs.end(), [owner](const SJob& job) { return (job.owner == owner); }))
			continue;
		SJob job;
		job.owner = owner;
		job.volumes = restriction->m_volumes;
		job.part.page = page;
		jobs.push_back(std::move(job));
	}
	return (jobs.size() == before);
}

void border_pages::compute(SJob& job, const LevelGraph::CVertex* nodes, u32 count)
{
	job.part.ids.clear();
	job.part.next_inside.clear();
	job.part.next_outside.clear();
	const u32 first = job.part.page << page_shift;
	const auto node = [nodes, count, first](const u32 id) { return (id - first < count ? nodes + (id - first) : nullptr); };
	for (u32 i = 0; i < count; ++i)
		test_node(*job.volumes, first + i, nodes[i], node, job.part);
}

void border_pages::page_loaded(JOBS& jobs)
{
	if (jobs.empty())
		return;
	const u32 page = jobs.front().part.page;
	for (SJob& job : jobs)
		for (CSpaceRestrictionBase* const restriction : g_by_page)
			if ((restriction->m_page_owner == job.owner) && !job.part.ids.empty())
			{
				part_of(restriction->m_parts, job.part.page) = std::move(job.part);
				restriction->join_parts();
				break;
			}
	jobs.clear();
	CSpaceRestriction::page_changed(page);
}

void border_pages::page_dropped(u32 page)
{
	for (CSpaceRestrictionBase* const restriction : g_by_page)
	{
		auto& parts = restriction->m_parts;
		const auto I = std::find_if(parts.begin(), parts.end(), [page](const SPart& part) { return (part.page == page); });
		if (I == parts.end())
			continue;
		parts.erase(I);
		restriction->join_parts();
	}
	CSpaceRestriction::page_changed(page);
}

void border_pages::check(const VOLUMES& volumes, const xr_vector<u32>& border, LPCSTR name)
{
	const CLevelGraph& graph = ai().level_graph();
	xr_map<u32, SPart> parts;
	for_nodes_near(volumes, [&](const u32 id, const CLevelGraph::CVertex& vertex)
	{
		const Fvector p = graph.vertex_position(vertex);
		const u32 page = u32(iFloor(p.x / 128.f) + 32768) << 16 | u32(iFloor(p.z / 128.f) + 32768);
		test_node(volumes, id, vertex, [&graph](const u32 other) { return ((const CLevelGraph::CVertex*)graph.vertex(other)); }, parts[page]);
	});

	xr_vector<u32> then(border), now;
	for (const auto& part : parts)
		now.insert(now.end(), part.second.ids.begin(), part.second.ids.end());
	if (strstr(Core.Params, "-rsg_ai_pages_fault") && !now.empty())
		now.pop_back();
	std::sort(then.begin(), then.end());
	std::sort(now.begin(), now.end());
	xr_vector<u32> lost, added;
	std::set_difference(then.begin(), then.end(), now.begin(), now.end(), std::back_inserter(lost));
	std::set_difference(now.begin(), now.end(), then.begin(), then.end(), std::back_inserter(added));
	const bool good = lost.empty() && added.empty();
	Msg("%s [AI-PAGES] %s border of '%s': %u nodes, by page %u in %u pages; lost %u, added %u", good ? "*" : "!",
	    good ? "PASS" : "FAIL", name, u32(then.size()), u32(now.size()), u32(parts.size()), u32(lost.size()), u32(added.size()));
}

CSpaceRestrictionBase::~CSpaceRestrictionBase()
{
	if (m_page_owner)
		g_by_page.erase(std::remove(g_by_page.begin(), g_by_page.end(), this), g_by_page.end());
}

void CSpaceRestrictionBase::set_volumes(const border_pages::VOLUMES& volumes)
{
	m_volumes = std::make_shared<border_pages::VOLUMES>(volumes);
}

void CSpaceRestrictionBase::join_parts()
{
	m_border.clear();
	m_next_inside.clear();
	m_next_outside.clear();
	for (const border_pages::SPart& part : m_parts)
	{
		m_border.insert(m_border.end(), part.ids.begin(), part.ids.end());
		m_next_inside.insert(m_next_inside.end(), part.next_inside.begin(), part.next_inside.end());
		m_next_outside.insert(m_next_outside.end(), part.next_outside.begin(), part.next_outside.end());
	}
}

void CSpaceRestrictionBase::hold_by_page(const border_pages::VOLUMES& volumes)
{
	if (!m_page_owner)
	{
		m_page_owner = ++g_last_owner;
		g_by_page.push_back(this);
	}
	set_volumes(volumes);
	m_parts.clear();

	// A neighbour on another page is left out here as in compute(), so a page that comes back gives the same lists.
	// for_rect goes by column: the ids of one page come in rising order
	for_nodes_near(*m_volumes, [this](const u32 id, const CLevelGraph::CVertex& vertex)
	{
		const u32 page = id >> page_shift;
		test_node(*m_volumes, id, vertex, [page](const u32 other)
		{
			return (other >> page_shift == page ? (const CLevelGraph::CVertex*)ai().level_graph().vertex(other) : nullptr);
		}, part_of(m_parts, page));
	});
	m_parts.erase(std::remove_if(m_parts.begin(), m_parts.end(), [](const border_pages::SPart& part) { return (part.ids.empty()); }), m_parts.end());
	join_parts();
}

bool CSpaceRestrictionBase::on_page_border(u32 level_vertex_id) const
{
	const u32 page = level_vertex_id >> page_shift;
	const auto I = std::lower_bound(m_parts.begin(), m_parts.end(), page,
	                                [](const border_pages::SPart& part, const u32 value) { return (part.page < value); });
	return ((I != m_parts.end()) && (I->page == page) && std::binary_search(I->ids.begin(), I->ids.end(), level_vertex_id));
}
