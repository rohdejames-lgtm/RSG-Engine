#pragma once
#include <algorithm>

// The entry about an object in a hit or sound memory: what std::find(first, last, id) finds. Comparing ids reads every
// remembered object, up to 32 of them for each noise; the pointer is in the entry itself. Entries are only added when
// none has the id, so the one with the pointer is the only one with its id. Without it the ids decide as before.
template <typename Iterator, typename Object, typename Id>
inline Iterator find_remembered(Iterator first, Iterator last, const Object* object, const Id& id)
{
	for (Iterator I = first; I != last; ++I)
		if ((*I).m_object == object)
			return I;
	return std::find(first, last, id);
}
