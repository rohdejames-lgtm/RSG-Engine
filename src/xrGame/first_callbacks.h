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
};
