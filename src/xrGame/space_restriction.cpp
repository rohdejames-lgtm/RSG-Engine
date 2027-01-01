////////////////////////////////////////////////////////////////////////////
//	Module 		: space_restriction.cpp
//	Created 	: 17.08.2004
//  Modified 	: 27.08.2004
//	Author		: Dmitriy Iassenev
//	Description : Space restriction
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "space_restriction.h"
#include "space_restriction_manager.h"
#include "ai_space.h"
#include "level_graph.h"
#include "space_restriction_base.h"
#include "profiler.h"

const float dependent_distance = 100.f;

template <bool a>
struct CMergeInOutPredicate
{
	SpaceRestrictionHolder::CBaseRestrictionPtr m_out;
	SpaceRestrictionHolder::CBaseRestrictionPtr m_in;

	IC CMergeInOutPredicate(SpaceRestrictionHolder::CBaseRestrictionPtr out,
	                        SpaceRestrictionHolder::CBaseRestrictionPtr in)
	{
		m_out = out;
		m_in = in;
	}

	IC bool operator()(u32 level_vertex_id) const
	{
		if (!m_out || !m_in)
			return (false);
		return (a ? m_in->inside(level_vertex_id, false) : !m_out->inside(level_vertex_id, true));
	}
};

struct CRemoveMergedFreeInRestrictions
{
	CSpaceRestriction::RESTRICTIONS* m_restrictions;

	IC CRemoveMergedFreeInRestrictions(CSpaceRestriction::RESTRICTIONS& restrictions)
	{
		m_restrictions = &restrictions;
	}

	IC bool operator()(const CSpaceRestriction::CFreeInRestriction& free_in_restriction) const
	{
		return (std::find(m_restrictions->begin(), m_restrictions->end(), free_in_restriction.m_restriction) !=
			m_restrictions->end());
	}
};

bool CSpaceRestriction::accessible(const Fsphere& sphere)
{
	if (!initialized())
	{
		initialize();
		if (!initialized())
			return (true);
	}

	return (
		ai().level_graph().valid_vertex_position(sphere.P)
		&&
		(
			m_out_space_restriction
				? (
					m_out_space_restriction->inside(sphere) &&
					!m_out_space_restriction->on_border(sphere.P) &&
					!m_out_space_restriction->out_of_border(sphere.P)
				)
				: true
		)
		&&
		(
			m_in_space_restriction
				? (
					!m_in_space_restriction->inside(sphere) &&
					!m_in_space_restriction->on_border(sphere.P)
				)
				: true
		)
	);
}

bool CSpaceRestriction::accessible(u32 level_vertex_id, float radius)
{
	if (!initialized())
	{
		initialize();
		if (!initialized())
			return (true);
	}

	return (
		(
			m_out_space_restriction ? m_out_space_restriction->inside(level_vertex_id, false, radius) : true
		)
		&&
		(
			m_in_space_restriction ? !m_in_space_restriction->inside(level_vertex_id, true, radius) : true
		)
	);
}

IC bool CSpaceRestriction::intersects(SpaceRestrictionHolder::CBaseRestrictionPtr bridge0,
                                      SpaceRestrictionHolder::CBaseRestrictionPtr bridge1)
{
	xr_vector<u32>::const_iterator I = bridge1->border().begin();
	xr_vector<u32>::const_iterator E = bridge1->border().end();
	for (; I != E; ++I)
		if (bridge0->inside(*I, true))
			return (true);

	if (!bridge0->border().empty() && bridge1->inside(bridge0->border().front(), true))
		return (true);

	m_temp.resize(bridge0->border().size() + bridge1->border().size());
	xr_vector<u32>::iterator J = std::set_intersection(
		bridge0->border().begin(),
		bridge0->border().end(),
		bridge1->border().begin(),
		bridge1->border().end(),
		m_temp.begin()
	);
	return (J != m_temp.begin());
}

IC bool CSpaceRestriction::intersects(SpaceRestrictionHolder::CBaseRestrictionPtr bridge)
{
	if (!m_out_space_restriction)
		return (false);

	return (intersects(m_out_space_restriction, bridge));
}

void CSpaceRestriction::merge_in_out_restrictions()
{
	START_PROFILE("Restricted Object/Merge In-Out", PROF_CAT(Navigation))
		;
		m_border = m_out_space_restriction->border();
		m_border.erase(
			std::remove_if(
				m_border.begin(),
				m_border.end(),
				CMergeInOutPredicate<true>(
					m_out_space_restriction,
					m_in_space_restriction
				)
			),
			m_border.end()
		);

		if (m_in_space_restriction)
		{
			buffer_vector<u32> temp_border(
				_alloca(m_in_space_restriction->border().size() * sizeof(u32)),
				m_in_space_restriction->border().size(),
				m_in_space_restriction->border().begin(),
				m_in_space_restriction->border().end()
			);
			temp_border.erase(
				std::remove_if(
					temp_border.begin(),
					temp_border.end(),
					CMergeInOutPredicate<false>(
						m_out_space_restriction,
						m_in_space_restriction
					)
				),
				temp_border.end()
			);
			m_border.insert(m_border.end(), temp_border.begin(), temp_border.end());
		}

		std::sort(m_border.begin(), m_border.end());
		m_border.erase(
			std::unique(
				m_border.begin(),
				m_border.end()
			),
			m_border.end()
		);
	STOP_PROFILE;
}

static xr_vector<CSpaceRestriction*> g_merged_by_page; // main thread only

CSpaceRestriction::~CSpaceRestriction()
{
	if (m_by_page)
		g_merged_by_page.erase(std::remove(g_merged_by_page.begin(), g_merged_by_page.end(), this), g_merged_by_page.end());
}

void CSpaceRestriction::page_changed(u32 page)
{
	for (CSpaceRestriction* const restriction : g_merged_by_page)
		restriction->on_page_changed(page);
}

// merge_in_out_restrictions for the nodes of one page
void CSpaceRestriction::merge_page(const xr_vector<u32>& out, const xr_vector<u32>& in, u32 page, xr_vector<u32>& result) const
{
	const u32 first = page << 15, last = first | 32767;
	const auto add = [&](const xr_vector<u32>& border, const auto& unwanted)
	{
		const auto E = std::upper_bound(border.begin(), border.end(), last);
		for (auto I = std::lower_bound(border.begin(), border.end(), first); I != E; ++I)
			if (!unwanted(*I))
				result.push_back(*I);
	};
	result.clear();
	add(out, CMergeInOutPredicate<true>(m_out_space_restriction, m_in_space_restriction));
	add(in, CMergeInOutPredicate<false>(m_out_space_restriction, m_in_space_restriction));
	std::sort(result.begin(), result.end());
	result.erase(std::unique(result.begin(), result.end()), result.end());
}

void CSpaceRestriction::on_page_changed(u32 page)
{
	VERIFY(!m_applied);
	static const xr_vector<u32> none;
	// a restrictor that has left the level meanwhile has no border by page
	const bool out = m_out_space_restriction->by_page(), in = m_in_space_restriction && m_in_space_restriction->by_page();
	merge_page(out ? m_out_space_restriction->border() : none, in ? m_in_space_restriction->border() : none, page, m_temp);

	const u32 first = page << 15, last = first | 32767;
	const auto old_end = std::upper_bound(m_border.begin(), m_border.end(), last);
	const auto old_begin = std::lower_bound(m_border.begin(), old_end, first);
	// A border node next to the page has won or lost neighbours, even where the border itself has no node on the page
	bool close = (old_begin != old_end) || !m_temp.empty();
	for (auto I = m_border.begin(); !close && (I != m_border.end());)
	{
		const u32 other = *I >> 15;
		close = (_abs(int(other >> 8 & 255) - int(page >> 8 & 255)) <= 1) && (_abs(int(other & 255) - int(page & 255)) <= 1);
		I = std::upper_bound(I, m_border.end(), other << 15 | 32767);
	}
	if (!close)
		return;

	m_border.insert(m_border.erase(old_begin, old_end), m_temp.begin(), m_temp.end());
	// made again by the next accessible_nearest
	m_accessible_neighbour_border.clear();
	m_accessible_neighbour_border_actual = false;
}

// -rsg_ai_pages, stock levels: merge_page over all ids has to give what merge_in_out_restrictions gave
void CSpaceRestriction::check_merge() const
{
	xr_vector<u32> out(m_out_space_restriction->border()), in, now, part;
	if (m_in_space_restriction)
		in = m_in_space_restriction->border();
	std::sort(out.begin(), out.end());
	std::sort(in.begin(), in.end());
	for (u32 page = 0, n = ai().level_graph().flat_vertex_count() >> 15; page <= n; ++page)
	{
		merge_page(out, in, page, part);
		now.insert(now.end(), part.begin(), part.end());
	}
	if (strstr(Core.Params, "-rsg_ai_pages_fault") && !now.empty())
		now.pop_back();
	const bool good = now == m_border;
	Msg("%s [AI-PAGES] %s merged border of '%s' without '%s': %u nodes, by page %u", good ? "*" : "!", good ? "PASS" : "FAIL",
	    m_out_restrictions.size() ? *m_out_restrictions : "", m_in_restrictions.size() ? *m_in_restrictions : "",
	    u32(m_border.size()), u32(now.size()));
}

CSpaceRestriction::CBaseRestrictionPtr CSpaceRestriction::merge(CBaseRestrictionPtr bridge,
                                                                const RESTRICTIONS& temp_restrictions) const
{
	u32 acc_length = xr_strlen(*bridge->name()) + 1;
	{
		RESTRICTIONS::const_iterator I = temp_restrictions.begin();
		RESTRICTIONS::const_iterator E = temp_restrictions.end();
		for (; I != E; ++I)
			acc_length += xr_strlen(*(*I)->name()) + 1;
	}

	LPSTR S = xr_alloc<char>(acc_length);
	S[0] = 0;
	shared_str temp = bridge->name();
	RESTRICTIONS::const_iterator I = temp_restrictions.begin();
	RESTRICTIONS::const_iterator E = temp_restrictions.end();
	for (; I != E; ++I)
		temp = strconcat(strlen(S), S, *temp, ",", *(*I)->name()); //SizeOf to strlen because S is LPSTR pointer

	xr_free(S);

	return (m_space_restriction_manager->restriction(temp));
}

#ifdef USE_FREE_IN_RESTRICTIONS
void CSpaceRestriction::merge_free_in_retrictions	()
{
	START_PROFILE("Restricted Object/Merge Free In");
	string256								temp;
	for (u32 i=0, n=_GetItemCount(*m_in_restrictions); i<n ;++i) {
		SpaceRestrictionHolder::CBaseRestrictionPtr bridge = m_space_restriction_manager->restriction(shared_str(_GetItem(*m_in_restrictions,i,temp)));
		m_free_in_restrictions.push_back	(CFreeInRestriction(bridge,false));
	}

	RESTRICTIONS					temp_restrictions;
	for (bool ok = false; !ok; ) {
		ok							= true;
		temp_restrictions.clear		();
		
		FREE_IN_RESTRICTIONS::iterator	I = m_free_in_restrictions.begin(), J;
		FREE_IN_RESTRICTIONS::iterator	E = m_free_in_restrictions.end();
		for ( ; I != E; ++I) {
			for (J = I + 1; J != E; ++J)
				if (intersects((*I).m_restriction,(*J).m_restriction))
					temp_restrictions.push_back	((*J).m_restriction);

			if (!temp_restrictions.empty()) {
				J					= remove_if(m_free_in_restrictions.begin(),m_free_in_restrictions.end(),CRemoveMergedFreeInRestrictions(temp_restrictions));
				m_free_in_restrictions.erase	(J,m_free_in_restrictions.end());
				(*I).m_restriction	= merge((*I).m_restriction,temp_restrictions);
				ok					= false;
				break;
			}
		}
	}
	STOP_PROFILE;
}
#endif

void CSpaceRestriction::initialize()
{
	VERIFY(!m_initialized);
	m_out_space_restriction = m_space_restriction_manager->restriction(m_out_restrictions);
	m_in_space_restriction = m_space_restriction_manager->restriction(m_in_restrictions);

	if (!m_out_space_restriction && !m_in_space_restriction)
	{
		m_initialized = true;
		return;
	}

	if (m_out_space_restriction && !m_out_space_restriction->initialized())
		m_out_space_restriction->initialize();

#ifdef DEBUG
	if (m_out_space_restriction) {
		if (!m_out_space_restriction->object().correct()) {
			Msg						("~ BAD out restrictions combination :");
			Msg						("~ %s",*m_out_space_restriction->name());
		}
	}
#endif


	if (m_in_space_restriction && !m_in_space_restriction->initialized())
		m_in_space_restriction->initialize();

	if ((m_out_space_restriction && !m_out_space_restriction->initialized()) || (m_in_space_restriction && !
		m_in_space_restriction->initialized()))
		return;

	if (m_out_space_restriction)
	{
		merge_in_out_restrictions();
		if (border_pages::tiled())
		{
			m_by_page = true;
			g_merged_by_page.push_back(this);
		}
		else if (border_pages::check_wanted())
			check_merge();
	}
#ifdef USE_FREE_IN_RESTRICTIONS
	else
		merge_free_in_retrictions	();
#endif

#ifdef DEBUG
	if (!m_out_space_restriction)
		m_border					= m_in_space_restriction->border();
#endif

	m_initialized = true;
}

void CSpaceRestriction::remove_border()
{
	if (!initialized())
		return;

	VERIFY(m_applied);

	m_applied = false;

	if (m_out_space_restriction)
	{
		ai().level_graph().clear_mask(border());
		return;
	}

#ifdef USE_FREE_IN_RESTRICTIONS
	FREE_IN_RESTRICTIONS::iterator	I = m_free_in_restrictions.begin();
	FREE_IN_RESTRICTIONS::iterator	E = m_free_in_restrictions.end();
	for ( ; I != E; ++I)
		if ((*I).m_enabled) {
			VERIFY							((*I).m_restriction);
			(*I).m_enabled					= false;
			ai().level_graph().clear_mask	((*I).m_restriction->border());
		}
#else
	ai().level_graph().clear_mask(m_in_space_restriction->border());
#endif
}

u32 CSpaceRestriction::accessible_nearest(const Fvector& position, Fvector& result)
{
	if (m_out_space_restriction)
		return (m_out_space_restriction->accessible_nearest(this, position, result, true));

	VERIFY(m_in_space_restriction);
	return (m_in_space_restriction->accessible_nearest(m_in_space_restriction, position, result, false));
}

bool CSpaceRestriction::affect(SpaceRestrictionHolder::CBaseRestrictionPtr bridge, const Fsphere& sphere) const
{
	if (bridge->inside(sphere))
		return (false);

	return (true);

	//if (bridge->inside(start_position))
	//	return						(false);
	//Fvector							position;
	//bridge->accessible_nearest		(start_position,position,false);
	//return							(start_position.distance_to(position) <= radius + dependent_distance);
}

bool CSpaceRestriction::affect(SpaceRestrictionHolder::CBaseRestrictionPtr bridge, u32 start_vertex_id,
                               float radius) const
{
	Fsphere sphere;
	sphere.P = ai().level_graph().vertex_position(start_vertex_id);
	sphere.R = radius;
	return (affect(bridge, sphere));
}

bool CSpaceRestriction::affect(SpaceRestrictionHolder::CBaseRestrictionPtr bridge, const Fvector& start_position,
                               const Fvector& dest_position) const
{
	Fsphere sphere0, sphere1;
	sphere0.P = start_position;
	sphere0.R = 0.f;
	sphere1.P = dest_position;
	sphere1.R = 0.f;
	return (affect(bridge, sphere0) || affect(bridge, sphere1));
}

bool CSpaceRestriction::affect(SpaceRestrictionHolder::CBaseRestrictionPtr bridge, u32 start_vertex_id,
                               u32 dest_vertex_id) const
{
	return (affect(bridge, start_vertex_id, 0.f) || affect(bridge, dest_vertex_id, 0.f));
}

shared_str CSpaceRestriction::name() const
{
	return (m_out_restrictions);
}
