#pragma once
#include <atomic>
#include <cstdint>

// What the relation registry holds about one pair of characters: the personal goodwill of "from" for "to" plus the
// goodwill of the community of "from" for "to". Finding it is four searches in trees with an entry for every character
// of the game, and each shot asks it again for everyone who hears it.
//
// An answer belongs to the state of the registry it was read from. changed() is called AFTER every write that can change
// an answer (the list is in relation_registry.cpp), changes() is read BEFORE the registry is, so an answer read while
// another thread writes is stored under a number that is over. Rank, reputation and the table between communities are not
// part of it: they are read as before, and change with every hit.
//
// Ids of objects go beyond 16 bits (xrCore/wide_id.h), and number, goodwill, community and two whole ids are more than
// the two words of an entry hold. So the lower half of "from" is not in it: the place in the table tells it, because for
// one "to" each lower half has a place of its own. Exact for ids of up to id_bits bits.
//
// The game thread, the main thread and workers ask at the same time. An entry is two plain atomics; the first one is
// mixed with the second, so halves of two entries are no entry. Losing an entry only means searching again.
namespace relation_cache
{
	inline std::atomic<uint32_t>& change_counter()
	{
		static std::atomic<uint32_t> counter(1); // 0 is in the entries never written
		return counter;
	}

	inline uint32_t changes() { return change_counter().load(std::memory_order_acquire); }

	inline void changed()
	{
		if (change_counter().fetch_add(1, std::memory_order_acq_rel) == UINT32_MAX)
			change_counter().fetch_add(1, std::memory_order_acq_rel);
	}

	struct entry
	{
		std::atomic<uint64_t> mixed;
		std::atomic<uint64_t> answer; // goodwill, community of "from" in the upper half
	};

	enum : uint32_t { entries_count = 1u << 16, id_bits = 24 };

	class table
	{
		entry m_entries[entries_count];

		// With the place it names the pair: see above
		static uint64_t key(uint32_t state, uint32_t from, uint32_t to)
		{
			return uint64_t(to | ((from >> 16) << id_bits)) | (uint64_t(state) << 32);
		}

		// Everyone who hears one shooter lies close together. The lower half of "from" must stay recognisable: key()
		// leaves it out
		static uint32_t place(uint32_t from, uint32_t to)
		{
			return (((to * 2654435769u) >> 16) + from) & (entries_count - 1);
		}

		static uint64_t mix(uint64_t answer) { return answer * 0x9E3779B97F4A7C15ull; }

	public:
		bool find(uint32_t state, uint32_t from, uint32_t to, int32_t community, int32_t& goodwill) const
		{
			const entry& e = m_entries[place(from, to)];
			const uint64_t answer = e.answer.load(std::memory_order_relaxed);
			if ((e.mixed.load(std::memory_order_relaxed) ^ mix(answer)) != key(state, from, to))
				return false;
			if (uint32_t(answer >> 32) != uint32_t(community))
				return false;
			goodwill = int32_t(uint32_t(answer));
			return true;
		}

		void store(uint32_t state, uint32_t from, uint32_t to, int32_t community, int32_t goodwill)
		{
			entry& e = m_entries[place(from, to)];
			const uint64_t answer = uint64_t(uint32_t(goodwill)) | (uint64_t(uint32_t(community)) << 32);
			e.answer.store(answer, std::memory_order_relaxed);
			e.mixed.store(key(state, from, to) ^ mix(answer), std::memory_order_relaxed);
		}
	};
}
