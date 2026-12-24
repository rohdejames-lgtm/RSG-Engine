#pragma once
#include <atomic>
#include <cstddef>

// Direct ways to the entries of a callback map whose keys are below "count". The map stays the owner and makes an entry
// at the first question, as before; its entries do not move. The game thread and the main thread may both ask.
template <typename Value, size_t count>
class first_callbacks
{
	std::atomic<Value*> m_known[count];

public:
	first_callbacks()
	{
		for (std::atomic<Value*>& known : m_known)
			known.store(nullptr, std::memory_order_relaxed);
	}

	template <typename Map, typename Key>
	Value& get(Map& map, const Key key)
	{
		const size_t index = size_t(key);
		if (index >= count)
			return map[key];
		if (Value* const known = m_known[index].load(std::memory_order_acquire))
			return *known;
		Value& made = map[key];
		m_known[index].store(&made, std::memory_order_release);
		return made;
	}

	// The entry of a key below "count", 0 if nobody has asked for it yet: then nobody can have set it either. Makes none,
	// so any number of threads may ask at once. get() from two threads for an entry that is not there breaks the map
	template <typename Key>
	Value* find(const Key key) const
	{
		return m_known[size_t(key)].load(std::memory_order_acquire);
	}
};
