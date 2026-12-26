#pragma once
// spawn_files_ahead: which postponed spawns may go at once and which wait for files.
#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

// Moves those that need not wait from events to ready, both keep their order. Spawns that name the same object, as
// themselves or as their parent, stay together, so that none overtakes its parent, an older spawn of the same object or
// one for the same owner: if one of them waits (waits(event)), all do. no_parent: the id that means none.
template <class Events, class Id, class Waits>
void split_ready_spawns(Events& events, Events& ready, Id no_parent, Waits&& waits)
{
	const size_t count = events.size();
	std::vector<size_t> root(count);
	const auto find = [&root](size_t i)
	{
		while (root[i] != i)
			i = root[i] = root[root[i]];
		return i;
	};

	std::unordered_map<Id, size_t> named;
	for (size_t i = 0; i < count; ++i)
	{
		root[i] = i;
		for (const Id id : {events[i].id, events[i].parent})
		{
			if (id == no_parent)
				continue;
			const auto known = named.emplace(id, i);
			if (!known.second)
				root[find(i)] = find(known.first->second);
		}
	}

	std::vector<char> waiting(count, 0);
	for (size_t i = 0; i < count; ++i)
		if (waits(events[i]))
			waiting[find(i)] = 1;

	Events rest;
	for (size_t i = 0; i < count; ++i)
		(waiting[find(i)] ? rest : ready).push_back(std::move(events[i]));
	events.swap(rest);
}
