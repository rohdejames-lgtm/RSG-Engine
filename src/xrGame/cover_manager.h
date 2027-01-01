////////////////////////////////////////////////////////////////////////////
//	Module 		: cover_manager.h
//	Created 	: 24.03.2004
//  Modified 	: 24.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Cover manager class
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "profiler.h"
#include "quadtree.h"

class CCoverPoint;

namespace LevelGraph
{
	class CVertex;
};

namespace smart_cover
{
	class cover;
	class storage;
	class object;
};

namespace luabind
{
	class object;
} // namespace luabind

// The cover points that can be found. A stock level is one page: one tree over the whole level. On a tiled level each
// loaded page has a tree of its own, and the tree of the level holds the smart covers only. Owns the trees, not the points.
// Main thread only
class CCoverPages
{
public:
	typedef CQuadTree<CCoverPoint> CPointQuadTree;
	typedef xr_vector<CCoverPoint*> PointVector;

private:
	struct SPage
	{
		u32 key;
		float min_x, min_z, max_x, max_z;
		CPointQuadTree* tree; // nullptr: the page is not loaded
		PointVector points; // stay when the page goes: NPCs and scripts keep pointers to them
	};

	CPointQuadTree* m_level;
	xr_vector<SPage> m_pages; // every page visited so far, by key

	SPage* find(u32 key);
	SPage* page_of(const CCoverPoint* point);

public:
	CCoverPages(const Fbox& box, float min_cell_size);
	~CCoverPages();
	CCoverPages(const CCoverPages&) = delete;
	CCoverPages& operator=(const CCoverPages&) = delete;

	void insert(CCoverPoint* point);
	// Out of the search, and a page does not bring it back. The point itself is left alone
	void remove(CCoverPoint* point);
	void nearest(const Fvector& position, float radius, PointVector& points, bool clear = true) const;
	void all(PointVector& points, bool clear = true) const; // those that can be found
	void every(PointVector& points) const; // and those of the pages that are not loaded
	size_t size() const;
	size_t memory() const;

	bool known(u32 key) { return (find(key) != nullptr); }
	void add_page(u32 key, const Fbox& box, const PointVector& points); // a page not known yet; not loaded so far
	void show_page(u32 key);
	void hide_page(u32 key);
};

class CCoverManager
{
public:
	typedef xr_vector<CCoverPoint*> PointVector;
	typedef smart_cover::storage Storage;
	typedef smart_cover::cover Cover;
	typedef xr_vector<Cover*> SmartCovers;

protected:
	CCoverPages* m_covers;
	xr_vector<u8> m_temp; // filled by many threads, so no vector<bool>: neighbours there share a word
	mutable PointVector m_nearest;
	mutable PointVector m_hidden; // points that smart covers took the place of: freed with the level

private:
	Storage* m_smart_covers_storage;
	mutable SmartCovers m_smart_covers;
	mutable bool m_smart_covers_actual;


protected:
	IC bool edge_vertex(u32 index) const;
	IC bool cover(LevelGraph::CVertex* v, u32 index0, u32 index1) const;
	IC bool critical_point(LevelGraph::CVertex* v, u32 index, u32 index0, u32 index1) const;
	IC bool critical_cover(u32 index) const;

private:
	template <typename _evaluator_type, typename _restrictor_type>
	IC bool inertia(Fvector const& position, float radius, _evaluator_type& evaluator,
	                const _restrictor_type& restrictor) const;

	static void clear_covers(PointVector& covers);
	void remove_nearby_covers(smart_cover::cover const& cover, smart_cover::object const& object) const;
	void actualize_smart_covers() const;
	void check_pages(const Fbox& box, float min_cell_size) const;

public:
	CCoverManager();
	virtual ~CCoverManager();
	void compute_static_cover();
	// Tiled levels, main thread. The nodes of the page are published already; ids: its cover points (world_ai::Cover, bit
	// 15). A page that comes back shows the same points again and ids are not looked at
	void load_page(u32 page, const Fbox& box, const u32* ids, u32 count);
	void drop_page(u32 page);
	IC CCoverPages& covers() const;
	IC CCoverPages* get_covers();
	IC Storage* smart_covers_storage() const;
	void clear();
	template <typename _evaluator_type, typename _restrictor_type>
	IC const CCoverPoint* best_cover(const Fvector& position, float radius, _evaluator_type& evaluator,
	                                 const _restrictor_type& restrictor) const;
	template <typename _evaluator_type>
	IC const CCoverPoint* best_cover(const Fvector& position, float radius, _evaluator_type& evaluator) const;
	IC bool operator()(const CCoverPoint*) const;
	IC float weight(const CCoverPoint*) const;
	IC void finalize(const CCoverPoint*) const;
	Cover const* add_smart_cover(LPCSTR table_name, smart_cover::object const& object, bool const& is_combat_cover,
	                             bool const& can_fire, ::luabind::object const& loopholes) const;
	Cover* smart_cover(shared_str const& cover_id) const;
};

#include "cover_manager_inline.h"
