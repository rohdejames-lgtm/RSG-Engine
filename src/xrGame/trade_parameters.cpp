////////////////////////////////////////////////////////////////////////////
//	Module 		: trade_parameters.cpp
//	Created 	: 13.01.2006
//  Modified 	: 13.01.2006
//	Author		: Dmitriy Iassenev
//	Description : trade parameters class
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "trade_parameters.h"
#include "kept_lists.h"
#include <mutex>

CTradeParameters* CTradeParameters::m_instance = 0;

// trade_lists_once. Every NPC that sets up trade had its buy and its sell list worked out from the same section of
// the same file: for each line a search through all sections of the game's settings, two numbers cut out of a text and
// an insert. The lists depend on the content of the trade file, the section and the game's settings only, so the
// first result is kept and copied. The key holds the data of the file (a writer then gets a copy of its own, see
// CInifile::shared_data) and the number of the state of the settings, so no entry can go out of date.
int g_trade_lists_once = 1;

namespace trade_lists
{
	struct key
	{
		std::shared_ptr<const CInifile::Root> data;
		shared_str section;
		u64 settings;
		bool operator==(const key& other) const
		{
			return data == other.data && section == other.section && settings == other.settings;
		}
	};

	// a list of GAMMA has up to a few thousand lines of 16 bytes: a few megabytes at most
	static const size_t max_kept = 64;
	static std::mutex lock;
	// made at the first use and never freed, only emptied: its texts must not outlive the table of texts at exit
	static kept_lists<key, CTradeActionParameters>* kept = nullptr;

	static bool make_key(const CInifile& ini_file, const shared_str& section, key& result)
	{
		if (!g_trade_lists_once || !pSettings || !pSettings->m_flags.test(CInifile::eReadOnly))
			return false;
		result.data = ini_file.shared_data();
		if (!result.data)
			return false;
		result.section = section;
		result.settings = pSettings->stamp();
		return true;
	}

	bool find(const CInifile& ini_file, const shared_str& section, CTradeActionParameters& to)
	{
		key k;
		if (!make_key(ini_file, section, k))
			return false;
		std::lock_guard<std::mutex> guard(lock);
		const CTradeActionParameters* found = kept ? kept->find(k) : nullptr;
		if (!found)
			return false;
		to.copy_lists(*found);
		return true;
	}

	void keep(const CInifile& ini_file, const shared_str& section, const CTradeActionParameters& from)
	{
		key k;
		if (!make_key(ini_file, section, k))
			return;
		std::lock_guard<std::mutex> guard(lock);
		if (!kept)
			kept = xr_new<kept_lists<key, CTradeActionParameters>>(max_kept);
		kept->keep(k, from);
	}

	void clear()
	{
		std::lock_guard<std::mutex> guard(lock);
		if (kept)
			kept->clear();
	}
}

void CTradeParameters::process(action_show, CInifile& ini_file, const shared_str& section)
{
	VERIFY(ini_file.section_exist(section));
	m_show.clear();
	const CInifile::Sect& S = ini_file.r_section(section);
	CInifile::SectCIt I = S.Data.begin();
	CInifile::SectCIt E = S.Data.end();
	for (; I != E; ++I)
		if (!(*I).second.size())
			m_show.disable((*I).first);
}
