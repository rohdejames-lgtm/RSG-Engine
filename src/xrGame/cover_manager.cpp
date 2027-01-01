////////////////////////////////////////////////////////////////////////////
//	Module 		: cover_manager.cpp
//	Created 	: 24.03.2004
//  Modified 	: 24.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Cover manager class
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "level_graph.h"
#include "cover_manager.h"
#include "ai_space.h"
#include "cover_point.h"
#include "object_broker.h"
#include "smart_cover.h"
#include "smart_cover_loophole.h"
#include "smart_cover_storage.h"
#include "smart_cover_object.h"

#define MIN_COVER_VALUE 16

CCoverManager::CCoverManager()
{
	m_covers = 0;
	m_smart_covers_storage = 0;
	m_smart_covers_actual = false;
}

CCoverManager::~CCoverManager()
{
	clear();
	xr_delete(m_covers);
	xr_delete(m_smart_covers_storage);
}

// What counts is whether a node has a link, not whether the node behind it is loaded
IC bool CCoverManager::edge_vertex(u32 index) const
{
	CLevelGraph::CVertex* v = ai().level_graph().vertex(index);
	return (
		((v->link(0) == CLevelGraph::no_vertex) && (v->high_cover(0) < MIN_COVER_VALUE)) ||
		((v->link(1) == CLevelGraph::no_vertex) && (v->high_cover(1) < MIN_COVER_VALUE)) ||
		((v->link(2) == CLevelGraph::no_vertex) && (v->high_cover(2) < MIN_COVER_VALUE)) ||
		((v->link(3) == CLevelGraph::no_vertex) && (v->high_cover(3) < MIN_COVER_VALUE)) ||
		((v->link(0) == CLevelGraph::no_vertex) && (v->low_cover(0) < MIN_COVER_VALUE)) ||
		((v->link(1) == CLevelGraph::no_vertex) && (v->low_cover(1) < MIN_COVER_VALUE)) ||
		((v->link(2) == CLevelGraph::no_vertex) && (v->low_cover(2) < MIN_COVER_VALUE)) ||
		((v->link(3) == CLevelGraph::no_vertex) && (v->low_cover(3) < MIN_COVER_VALUE))
	);
}

IC bool CCoverManager::cover(CLevelGraph::CVertex* v, u32 index0, u32 index1) const
{
	return (
		(v->link(index0) != CLevelGraph::no_vertex) &&
		(ai().level_graph().vertex(v->link(index0))->link(index1) != CLevelGraph::no_vertex) &&
		m_temp[ai().level_graph().vertex(v->link(index0))->link(index1)]
	);
}

IC bool CCoverManager::critical_point(CLevelGraph::CVertex* v, u32 index, u32 index0, u32 index1) const
{
	return (
		(v->link(index) == CLevelGraph::no_vertex) &&
		(
			(v->link(index0) == CLevelGraph::no_vertex) ||
			(v->link(index1) == CLevelGraph::no_vertex) ||
			cover(v, index0, index) ||
			cover(v, index1, index)
		)
	);
}

IC bool CCoverManager::critical_cover(u32 index) const
{
	CLevelGraph::CVertex* v = ai().level_graph().vertex(index);
	return (
		critical_point(v, 0, 1, 3) ||
		critical_point(v, 2, 1, 3) ||
		critical_point(v, 1, 0, 2) ||
		critical_point(v, 3, 0, 2)
	);
}

// The tree of the cover points takes its nodes (32 bytes) and list items (16 bytes) in blocks of this many and touches all
// of a new block. A level of the game has 24,000 to 28,000 points; larger ones get more blocks while the level loads
static const u32 TREE_NODES = 65536;
static const u32 TREE_ITEMS = 32768;
// The same for the tree of one page of a tiled level
static const u32 PAGE_TREE_NODES = 1024;
static const u32 PAGE_TREE_ITEMS = 256;

CCoverPages::CCoverPages(const Fbox& box, float min_cell_size)
{
	m_level = xr_new<CPointQuadTree>(box, min_cell_size, TREE_NODES, TREE_ITEMS);
}

CCoverPages::~CCoverPages()
{
	for (SPage& page : m_pages)
		xr_delete(page.tree);
	xr_delete(m_level);
}

CCoverPages::SPage* CCoverPages::find(u32 key)
{
	const auto I = std::lower_bound(m_pages.begin(), m_pages.end(), key, [](const SPage& page, u32 value) { return (page.key < value); });
	return ((I != m_pages.end()) && (I->key == key) ? &*I : nullptr);
}

CCoverPages::SPage* CCoverPages::page_of(const CCoverPoint* point)
{
	if (point->m_is_smart_cover)
		return (nullptr);
	const Fvector& p = point->position();
	for (SPage& page : m_pages)
		if (page.tree && (p.x >= page.min_x) && (p.x < page.max_x) && (p.z >= page.min_z) && (p.z < page.max_z))
			return (&page);
	return (nullptr);
}

void CCoverPages::insert(CCoverPoint* point)
{
	SPage* const page = page_of(point);
	if (page)
		page->points.push_back(point);
	(page ? page->tree : m_level)->insert(point);
}

void CCoverPages::remove(CCoverPoint* point)
{
	SPage* const page = page_of(point);
	if (page)
		page->points.erase(std::remove(page->points.begin(), page->points.end(), point), page->points.end());
	(page ? page->tree : m_level)->remove(point);
}

void CCoverPages::nearest(const Fvector& position, float radius, PointVector& points, bool clear) const
{
	m_level->nearest(position, radius, points, clear);
	for (const SPage& page : m_pages)
		if (page.tree && (position.x + radius >= page.min_x) && (position.x - radius <= page.max_x) &&
			(position.z + radius >= page.min_z) && (position.z - radius <= page.max_z))
			page.tree->nearest(position, radius, points, false);
}

void CCoverPages::all(PointVector& points, bool clear) const
{
	m_level->all(points, clear);
	for (const SPage& page : m_pages)
		if (page.tree)
			page.tree->all(points, false);
}

void CCoverPages::every(PointVector& points) const
{
	m_level->all(points);
	for (const SPage& page : m_pages)
		points.insert(points.end(), page.points.begin(), page.points.end());
}

size_t CCoverPages::size() const
{
	size_t result = m_level->size();
	for (const SPage& page : m_pages)
		if (page.tree)
			result += page.tree->size();
	return (result);
}

size_t CCoverPages::memory() const
{
	size_t result = m_level->memory();
	for (const SPage& page : m_pages)
		if (page.tree)
			result += page.tree->memory();
	return (result);
}

void CCoverPages::add_page(u32 key, const Fbox& box, const PointVector& points)
{
	VERIFY(!find(key));
	SPage page;
	page.key = key;
	page.min_x = box.min.x;
	page.min_z = box.min.z;
	page.max_x = box.max.x;
	page.max_z = box.max.z;
	page.tree = nullptr;
	page.points = points;
	const auto I = std::lower_bound(m_pages.begin(), m_pages.end(), key, [](const SPage& other, u32 value) { return (other.key < value); });
	m_pages.insert(I, page);
}

void CCoverPages::show_page(u32 key)
{
	SPage* const page = find(key);
	if (!page || page->tree)
		return;
	Fbox box;
	box.min.set(page->min_x, 0.f, page->min_z);
	box.max.set(page->max_x, 0.f, page->max_z);
	page->tree = xr_new<CPointQuadTree>(box, ai().level_graph().header().cell_size() * .5f, PAGE_TREE_NODES, PAGE_TREE_ITEMS);
	for (CCoverPoint* point : page->points)
		page->tree->insert(point);
}

void CCoverPages::hide_page(u32 key)
{
	if (SPage* const page = find(key))
		xr_delete(page->tree);
}

void CCoverManager::load_page(u32 page, const Fbox& box, const u32* ids, u32 count)
{
	if (!m_covers->known(page))
	{
		PointVector points;
		points.reserve(count);
		for (u32 i = 0; i < count; ++i)
			points.push_back(xr_new<CCoverPoint>(ai().level_graph().vertex_position(ids[i]), ids[i]));
		m_covers->add_page(page, box, points);
	}
	m_covers->show_page(page);

	// smart covers that came while the page was away
	for (Cover* const cover : m_smart_covers)
	{
		const Fvector& p = cover->object().Position();
		const float reach = 2.f * cover->object().Radius() + 1.f;
		if ((p.x + reach >= box.min.x) && (p.x - reach <= box.max.x) && (p.z + reach >= box.min.z) && (p.z - reach <= box.max.z))
			remove_nearby_covers(*cover, cover->object());
	}
}

void CCoverManager::drop_page(u32 page)
{
	if (m_covers)
		m_covers->hide_page(page);
}

// -rsg_ai_pages: the points of this level once more in one plain tree, as before, and cut in pages of 128 m. 10,000
// searches: the manager has to answer the list of the plain tree in its order, so each evaluator chooses the same cover;
// the pages the same points, also after half of them went and came back. -rsg_ai_pages_fault leaves one point out
void CCoverManager::check_pages(const Fbox& box, float min_cell_size) const
{
	PointVector points, a, b;
	m_covers->all(points);
	if (points.empty())
	{
		Msg("! [AI-PAGES] FAIL covers: the level has none");
		return;
	}
	std::sort(points.begin(), points.end(), [](const CCoverPoint* l, const CCoverPoint* r) { return (l->level_vertex_id() < r->level_vertex_id()); });

	CCoverPages::CPointQuadTree plain(box, min_cell_size, TREE_NODES, TREE_ITEMS);
	xr_map<u32, PointVector> cut;
	const auto page_key = [](const Fvector& p) { return (u32(iFloor(p.x / 128.f) + 32768) << 16 | u32(iFloor(p.z / 128.f) + 32768)); };
	for (CCoverPoint* point : points)
	{
		plain.insert(point);
		cut[page_key(point->position())].push_back(point);
	}
	if (strstr(Core.Params, "-rsg_ai_pages_fault"))
		cut.begin()->second.pop_back();

	CCoverPages pages(box, min_cell_size);
	for (const auto& page : cut)
	{
		Fbox rect;
		rect.min.set((int(page.first >> 16) - 32768) * 128.f, 0.f, (int(page.first & 65535) - 32768) * 128.f);
		rect.max.set(rect.min.x + 128.f, 0.f, rect.min.z + 128.f);
		pages.add_page(page.first, rect, page.second);
		pages.show_page(page.first);
	}

	u32 wrong_lists = 0, wrong_pages = 0, found = 0, seed = 1;
	const auto random = [&seed]() { seed = seed * 1664525u + 1013904223u; return (float(seed >> 8) / 16777216.f); };
	for (u32 i = 0; i < 10000; ++i)
	{
		if (i == 5000)
		{
			u32 n = 0;
			for (const auto& page : cut)
				if (++n & 1)
					pages.hide_page(page.first);
			for (const auto& page : cut)
				pages.show_page(page.first);
		}
		Fvector p = points[_min(u32(random() * points.size()), u32(points.size() - 1))]->position();
		p.x += random() * 40.f - 20.f;
		p.z += random() * 40.f - 20.f;
		const float radius = 1.f + random() * 49.f;
		plain.nearest(p, radius, a);
		m_covers->nearest(p, radius, b);
		found += u32(a.size());
		wrong_lists += a != b;
		pages.nearest(p, radius, b);
		std::sort(a.begin(), a.end());
		std::sort(b.begin(), b.end());
		wrong_pages += a != b;
	}
	const bool good = !wrong_lists && !wrong_pages && (pages.size() == points.size()) && (m_covers->size() == points.size());
	Msg("%s [AI-PAGES] %s covers: %u points, %u in %u pages; 10000 searches, %u found; other lists: %u, pages %u",
	    good ? "*" : "!", good ? "PASS" : "FAIL", u32(points.size()), u32(pages.size()), u32(cut.size()), found, wrong_lists, wrong_pages);
}

void CCoverManager::compute_static_cover()
{
	PROF_EVENT(PROF_CAT(Navigation));
	clear();
	xr_delete(m_covers);
	m_covers = xr_new<CCoverPages>(ai().level_graph().header().box(), ai().level_graph().header().cell_size() * .5f);
	m_temp.resize(ai().level_graph().flat_vertex_count());

	const CLevelGraph& Graph = ai().level_graph();
	const u32 LevelVertexCount = ai().level_graph().flat_vertex_count();
	CTimer timer;
	timer.Start();

	xr_parallel_for(0u, LevelVertexCount, [&](u32 range)
	{
		const CLevelGraph::CVertex& vertex = *Graph.vertex(range);
		if (vertex.high_cover(0) + vertex.high_cover(1) + vertex.high_cover(2) + vertex.high_cover(3))
		{
			m_temp[range] = edge_vertex(range);
			return;
		}

		if (vertex.low_cover(0) + vertex.low_cover(1) + vertex.low_cover(2) + vertex.low_cover(3))
		{
			m_temp[range] = edge_vertex(range);
			return;
		}

		m_temp[range] = false;
	});

	const float edges_ms = timer.GetElapsed_ms_f();

	// m_temp is only read from here on, so the nodes can be asked on all threads. Each block keeps its points in the
	// order of the nodes, and the blocks are inserted one after the other: the tree and its lists are the same as
	// those of one loop over all nodes
	const u32 block_size = 16384;
	const u32 block_count = LevelVertexCount / block_size + (LevelVertexCount % block_size ? 1 : 0);
	xr_vector<PointVector> blocks(block_count);
	xr_parallel_for(0u, block_count, [&](u32 block)
	{
		const u32 begin = block * block_size;
		const u32 end = begin + _min(block_size, LevelVertexCount - begin);
		for (u32 i = begin; i < end; ++i)
			if (m_temp[i] && critical_cover(i))
				blocks[block].push_back(xr_new<CCoverPoint>(Graph.vertex_position(Graph.vertex(i)), i));
	});
	const float points_ms = timer.GetElapsed_ms_f();

	for (const PointVector& points : blocks)
		for (CCoverPoint* point : points)
			m_covers->insert(point);
	m_temp.clear_and_free();
	Msg("* cover points: %u of %u nodes, tree %u KB; ms: edges %.1f, points %.1f, insert %.1f", u32(m_covers->size()),
	    LevelVertexCount, u32(m_covers->memory() / 1024), edges_ms, points_ms - edges_ms, timer.GetElapsed_ms_f() - points_ms);
	if (LevelVertexCount && strstr(Core.Params, "-rsg_ai_pages"))
		check_pages(ai().level_graph().header().box(), ai().level_graph().header().cell_size() * .5f);

	VERIFY					(!m_smart_covers_storage);
	m_smart_covers_storage	= xr_new<smart_cover::storage>();
}

void CCoverManager::clear_covers(PointVector& covers)
{
	PointVector::iterator I = covers.begin();
	PointVector::iterator E = covers.end();
	for (; I != E; ++I)
	{
		if (!(*I)->m_is_smart_cover)
		{
			xr_delete(*I);
			continue;
		}

		smart_cover::cover* cover = (smart_cover::cover*)*I;
		xr_delete(cover);
	}

	covers.clear();
}

void CCoverManager::clear()
{
	if (!get_covers())
		return;

	covers().every(m_nearest);
	clear_covers(m_nearest);
	clear_covers(m_hidden);
	xr_delete(m_covers);
	xr_delete(m_smart_covers_storage);
	m_smart_covers.clear();
}

namespace smart_cover
{
	struct predicate
	{
		object const* m_object;

		IC predicate(object const& object) :
			m_object(&object)
		{
		}

		IC bool operator()(CCoverPoint* const & cover) const
		{
			if (cover->m_is_smart_cover)
				return (true);

			return (!m_object->inside(cover->position()));
		}
	};
} // namespace smart_cover

void CCoverManager::remove_nearby_covers(smart_cover::cover const& cover, smart_cover::object const& object) const
{
	m_nearest.clear();
	typedef smart_cover::description::Loopholes::const_iterator const_iterator;
	const_iterator I = cover.loopholes().begin();
	const_iterator E = cover.loopholes().end();
	for (; I != E; ++I)
	{
		Fvector position = cover.fov_position(**I);
		m_covers->nearest(position, object.Radius() + 1.f, m_nearest);

		m_nearest.erase(
			std::remove_if(
				m_nearest.begin(),
				m_nearest.end(),
				smart_cover::predicate(object)
			),
			m_nearest.end()
		);

		typedef PointVector::const_iterator const_iterator;
		const_iterator i = m_nearest.begin();
		const_iterator e = m_nearest.end();
		for (; i != e; ++i)
			m_covers->remove(*i);

		// NPCs and scripts may hold pointers to them
		m_hidden.insert(m_hidden.end(), m_nearest.begin(), m_nearest.end());
		m_nearest.clear();
	}
}

CCoverManager::Cover const* CCoverManager::add_smart_cover(LPCSTR table_name, smart_cover::object const& object,
                                                           bool const& is_combat_cover, bool const& can_fire,
                                                           ::luabind::object const& loopholes) const
{
	Cover* smart_cover =
		xr_new<Cover>(
			object,
			m_smart_covers_storage->description(table_name),
			is_combat_cover,
			can_fire,
			loopholes
		);

	remove_nearby_covers(*smart_cover, object);
	m_covers->insert(smart_cover);

	m_smart_covers.push_back(smart_cover);
	m_smart_covers_actual = false;

	return (smart_cover);
}

class id_predicate_less
{
private:
	typedef smart_cover::cover Cover;

public:
	IC bool operator ()(Cover* lhs, Cover* rhs)
	{
		VERIFY(lhs);
		VERIFY(rhs);
		return (lhs->object().cName()._get() < rhs->object().cName()._get());
	}

	IC bool operator ()(Cover* cover, shared_str const& id)
	{
		VERIFY(cover);
		return (cover->object().cName()._get() < id._get());
	}
};

void CCoverManager::actualize_smart_covers() const
{
	std::sort(
		m_smart_covers.begin(),
		m_smart_covers.end(),
		id_predicate_less()
	);

	m_smart_covers_actual = true;
}

CCoverManager::Cover* CCoverManager::smart_cover(shared_str const& cover_id) const
{
	if (!m_smart_covers_actual)
		actualize_smart_covers();

	SmartCovers::iterator found = std::lower_bound(
		m_smart_covers.begin(),
		m_smart_covers.end(),
		cover_id,
		id_predicate_less()
	);

	VERIFY2(
		((found != m_smart_covers.end()) && ((*found)->id()._get() == cover_id._get())),
		make_string (
			"smart_cover [%s] not found",
			cover_id.c_str()
		)
	);

	return (*found);
}
