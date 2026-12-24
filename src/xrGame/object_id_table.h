#pragma once

#include <atomic>
#include "../xrCore/wide_id.h"

// Object id -> pointer in two steps: a page of 4096 ids, then the place in it. Scripts ask alife():object(i) for all
// 65534 ids in one go; in the tree of the registry each of these is a walk of some 16 nodes all over the memory.
// Pages are made when the first id of them is entered and stay until the end, so a reader on another thread never
// sees one move. Entering and removing belong to one thread, as with the tree.
template <typename T>
class object_id_table
{
	enum : unsigned { page_bits = 12, page_size = 1u << page_bits, page_count = (xr_wide_id_max + 1) >> page_bits };

	struct page
	{
		std::atomic<T*> items[page_size];
		page() { clear(); }
		void clear()
		{
			for (auto& item : items)
				item.store(nullptr, std::memory_order_relaxed);
		}
	};

	std::atomic<page*> m_pages[page_count];

public:
	object_id_table()
	{
		for (auto& p : m_pages)
			p.store(nullptr, std::memory_order_relaxed);
	}

	~object_id_table()
	{
		for (auto& p : m_pages)
		{
			page* used = p.load(std::memory_order_relaxed);
			xr_delete(used);
		}
	}

	object_id_table(const object_id_table&) = delete;
	object_id_table& operator=(const object_id_table&) = delete;

	// nullptr for every id that is not entered, also for one that is none
	T* get(const xr_object_id& id) const
	{
		const unsigned value = id.value();
		if (value > xr_wide_id_max)
			return nullptr;
		const page* const p = m_pages[value >> page_bits].load(std::memory_order_acquire);
		return p ? p->items[value & (page_size - 1)].load(std::memory_order_acquire) : nullptr;
	}

	// The first object entered with this id or a larger one; its id is left in value. nullptr when none is left.
	// for (unsigned id = 0; T* object = table.next(id); ++id) goes through all in the order of their ids, and it may
	// be changed on the way
	T* next(unsigned& value) const
	{
		for (; value <= xr_wide_id_max; ++value)
		{
			const page* const p = m_pages[value >> page_bits].load(std::memory_order_acquire);
			if (!p)
				value |= page_size - 1;
			else if (T* const object = p->items[value & (page_size - 1)].load(std::memory_order_acquire))
				return object;
		}
		return nullptr;
	}

	void set(const xr_object_id& id, T* object)
	{
		const unsigned value = id.value();
		VERIFY(value <= xr_wide_id_max);
		if (value > xr_wide_id_max)
			return;
		page* p = m_pages[value >> page_bits].load(std::memory_order_relaxed);
		if (!p)
		{
			if (!object)
				return;
			p = xr_new<page>();
			m_pages[value >> page_bits].store(p, std::memory_order_release);
		}
		p->items[value & (page_size - 1)].store(object, std::memory_order_release);
	}

	void clear()
	{
		for (auto& p : m_pages)
			if (page* used = p.load(std::memory_order_relaxed))
				used->clear();
	}
};
