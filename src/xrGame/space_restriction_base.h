////////////////////////////////////////////////////////////////////////////
//	Module 		: space_restriction_base.h
//	Created 	: 17.08.2004
//  Modified 	: 27.08.2004
//	Author		: Dmitriy Iassenev
//	Description : Space restriction base
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "space_restriction_abstract.h"
#include <memory>

class CSpaceRestrictionBase;
class CSpaceRestrictor;

namespace LevelGraph
{
	class CVertex;
}

// Borders on a tiled level: each restrictor holds its border by page. The border test of a page runs in the job that loads
// the page, on a copy of the shapes; nothing of it runs on the main thread. A stock level is one page, built as ever
namespace border_pages
{
	// A restrictor as CSpaceRestrictor::inside sees it
	struct SVolume
	{
		struct SBox
		{
			Fplane planes[6];
		};

		Fsphere bounds;
		xr_vector<Fsphere> spheres;
		xr_vector<SBox> boxes;
	};
	typedef xr_vector<SVolume> VOLUMES;

	struct SPart
	{
		u32 page; // the id of a node >> 15
		xr_vector<u32> ids; // rising
		// those of ids with a neighbour wholly inside, and wholly outside. A neighbour on another page does not count
		xr_vector<u32> next_inside, next_outside;
	};

	struct SJob
	{
		u32 owner;
		std::shared_ptr<const VOLUMES> volumes;
		SPart part;
	};
	typedef xr_vector<SJob> JOBS;

	bool tiled();
	bool check_wanted(); // -rsg_ai_pages
	void add_volume(VOLUMES& volumes, const CSpaceRestrictor& restrictor); // main thread

	// Main thread: adds a job for each restrictor at the page that has none in the list yet. False: some were added. Call
	// it when the load starts, and again right before the page is published: a restrictor may have come since, and then
	// its job has to run first
	bool page_jobs(u32 page, const Fbox& box, JOBS& jobs);
	// Any thread. nodes: those of the page, count of them, not published yet. The level graph has to stay until it is done
	void compute(SJob& job, const LevelGraph::CVertex* nodes, u32 count);
	// Main thread, while no search runs. page_loaded comes after the nodes are published: the borders that NPCs have from
	// out- and in-restrictors together are merged again for that page (CSpaceRestriction::page_changed)
	void page_loaded(JOBS& jobs);
	void page_dropped(u32 page);
	// With -rsg_ai_pages, stock levels: the border by pages of 128 m against that of the level, one line a restrictor
	void check(const VOLUMES& volumes, const xr_vector<u32>& border, LPCSTR name);
}

class CSpaceRestrictionBase : public CSpaceRestrictionAbstract
{
private:
	typedef CSpaceRestrictionAbstract inherited;

public:
#ifdef DEBUG
	xr_vector<u32>		m_test_storage;
	bool				m_correct;
#endif

private:
	u32 m_page_owner = 0; // 0: the border is not held by page
	std::shared_ptr<const border_pages::VOLUMES> m_volumes;
	xr_vector<border_pages::SPart> m_parts; // by page; m_border is all of them in a row
	xr_vector<u32> m_next_inside, m_next_outside;

	void join_parts();
	friend bool border_pages::page_jobs(u32 page, const Fbox& box, border_pages::JOBS& jobs);
	friend void border_pages::page_loaded(border_pages::JOBS& jobs);
	friend void border_pages::page_dropped(u32 page);

protected:
	void process_borders();
	void set_volumes(const border_pages::VOLUMES& volumes);
	// From here on the border is held by page. The pages that are loaded now are tested at once
	void hold_by_page(const border_pages::VOLUMES& volumes);

public:
	CSpaceRestrictionBase() = default;
	CSpaceRestrictionBase(const CSpaceRestrictionBase&) = delete;
	CSpaceRestrictionBase& operator=(const CSpaceRestrictionBase&) = delete;
	virtual ~CSpaceRestrictionBase();

	bool by_page() const { return (m_page_owner != 0); }
	// Of tiled levels and for the check; nullptr otherwise
	const border_pages::VOLUMES* volumes() const { return (m_volumes.get()); }
	const xr_vector<u32>& page_border() const { return (m_border); } // may be empty: no page of it is loaded
	const xr_vector<u32>& page_neighbours(bool inside) const { return (inside ? m_next_inside : m_next_outside); }
	bool on_page_border(u32 level_vertex_id) const;

	bool inside(u32 level_vertex_id, bool partially_inside);
	bool inside(u32 level_vertex_id, bool partially_inside, float radius);
	virtual bool inside(const Fsphere& sphere) = 0;
	virtual bool shape() const = 0;
	virtual bool default_restrictor() const = 0;
	virtual Fsphere sphere() const = 0;

public:
#ifdef DEBUG
	IC		bool		correct				() const;
#endif
};

#include "space_restriction_base_inline.h"
