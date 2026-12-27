#pragma once
#include <vector>

// A few answers that are costly to work out, each under a key. When the table is full the one that was asked for
// longest ago makes room. The key says all the answer depends on, so an entry never goes out of date. Not locked.
template <typename Key, typename Value>
class kept_lists
{
	struct entry
	{
		Key key;
		Value value;
		unsigned long long used;
	};
	std::vector<entry> m_entries;
	unsigned long long m_clock = 0;
	size_t m_max;

public:
	explicit kept_lists(size_t max) : m_max(max ? max : 1) {}

	const Value* find(const Key& key)
	{
		for (entry& e : m_entries)
			if (e.key == key)
			{
				e.used = ++m_clock;
				return &e.value;
			}
		return nullptr;
	}

	void keep(const Key& key, const Value& value)
	{
		entry* place = nullptr;
		for (entry& e : m_entries)
			if (e.key == key)
				place = &e;
		if (!place && m_entries.size() < m_max)
		{
			m_entries.push_back(entry{key, value, ++m_clock});
			return;
		}
		if (!place)
		{
			place = &m_entries.front();
			for (entry& e : m_entries)
				if (e.used < place->used)
					place = &e;
		}
		place->key = key;
		place->value = value;
		place->used = ++m_clock;
	}

	void clear()
	{
		std::vector<entry>().swap(m_entries);
		m_clock = 0;
	}

	size_t size() const { return m_entries.size(); }
};
