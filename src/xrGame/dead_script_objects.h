#pragma once

// What scripts still hold of game objects that are gone (tests/dead_objects uses this file as well).
// Lua keeps plain pointers to a CScriptGameObject in as many userdata as it likes and nobody counts them, so the
// memory stays until that Lua state is closed, which happens at every load and level change. The object itself is
// empty by then: 32 bytes each.

#include <vector>
#include <unordered_map>
#include <string>

template <class T>
class dead_script_objects
{
public:
	void add(T* object) { m_objects.push_back(object); }
	size_t size() const { return m_objects.size(); }

	// After the Lua state is gone
	template <class Delete>
	void clear(Delete destroy)
	{
		for (T* object : m_objects)
			destroy(object);
		std::vector<T*>().swap(m_objects);
	}

private:
	std::vector<T*> m_objects;
};

// How often an error came from the same place, to log the first one in full and later only the 10th, 100th...
class script_error_places
{
public:
	// The number if this one is to be logged, else 0
	unsigned count(const char* text)
	{
		if (m_places.size() >= 512 && !m_places.count(text))
			return 0; // the text holds something that changes
		const unsigned n = ++m_places[text];
		unsigned power = 1;
		while (power < n && power < 1000000000)
			power *= 10;
		return power == n ? n : 0;
	}

	void clear() { m_places.clear(); }

private:
	std::unordered_map<std::string, unsigned> m_places;
};
