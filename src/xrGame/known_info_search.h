#pragma once
// Is this info among the known ones? The player has thousands of them after some days of play, and conditions of scripts
// (has_alife_info, "+info -info" in the settings of the logic) ask all the time. script_quick_calls 0 = one after the other
#include "InfoPortionDefs.h"
#include "pointer_search.h"

inline bool known_info_has(const KNOWN_INFO_VECTOR& known, const shared_str& info)
{
	// A shared_str is only the pointer to its text, and equal texts have one pointer
	static_assert(sizeof(shared_str) == sizeof(const void*), "shared_str is more than a pointer");
	if (!psScriptQuickCalls)
		return std::find_if(known.begin(), known.end(), CFindByIDPred(info)) != known.end();

	return !known.empty() &&
		pointer_search(reinterpret_cast<const void* const*>(known.data()), known.size(), info._get()) != known.size();
}
