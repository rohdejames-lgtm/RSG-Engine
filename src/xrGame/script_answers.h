#pragma once
// The answer board: where script workers leave their verdicts about pairs of
// objects and where NPC updates pick them up. A reader never waits: it takes no
// lock, and when a writer is in the same cell at that moment it reads again.
// No engine headers: tests/script_answers builds this file alone.
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>

namespace script_answers
{
	struct answer
	{
		float value;
		uint32_t time_ms; // level time of the facts the value was made from
		uint16_t spawn_lo[2]; // low half of the spawn serials of observer and target at that time
	};

	enum { id_bits = 20, key_bits = 2 * id_bits }; // object ids go up to 1048575 (xrCore/wide_id.h)

	inline uint64_t make_key(uint32_t observer_id, uint32_t target_id)
	{
		return (uint64_t(observer_id) << id_bits) | target_id;
	}

	// No answer is used after this long, whatever limit the caller gives, and a cell
	// not written for this long may be taken for another pair
	enum { oldest_ms = 30000 };

	// May this answer be used for the two objects that have these ids now?
	inline bool usable(const answer& a, uint32_t now_ms, uint32_t max_age_ms, uint32_t observer_serial, uint32_t target_serial)
	{
		if (a.spawn_lo[0] != uint16_t(observer_serial) || a.spawn_lo[1] != uint16_t(target_serial))
			return false; // an id has a new owner
		if (max_age_ms > oldest_ms)
			max_age_ms = oldest_ms;
		// A time in the future is one from before a time reset: not usable either
		return (now_ms >= a.time_ms) && (now_ms - a.time_ms <= max_age_ms);
	}

	class board
	{
	public:
		enum { cell_count = 32768, max_probe = 32 };
		// A cell not written for this long may be taken for another pair
		enum { reclaim_ms = oldest_ms };

		board() : m_cells(new cell[cell_count]), m_dropped(0)
		{
		}

		// Writers are worker threads. Returns false when no cell could be had;
		// the pair then simply has no answer.
		bool write(uint64_t key, uint32_t generation, const answer& a, uint32_t now_ms)
		{
			const uint64_t mine = tag_of(key, generation);
			uint32_t index = hash(key);
			cell* reusable = nullptr;
			uint64_t reusable_tag = 0;

			for (int probe = 0; probe < max_probe; ++probe, index = (index + 1) & (cell_count - 1))
			{
				cell& c = m_cells[index];
				uint64_t tag = c.tag.load(std::memory_order_acquire);
				if (tag == mine)
				{
					store(c, mine, a);
					return true;
				}
				if (generation_of(tag) != generation)
				{
					// A writer that is still at work from before a level unload or a
					// script reload must not take cells from the answers of now
					if (generation_of(tag) > generation)
						return false;
					// Empty, and the end of this key's run of cells: it is not further on
					if (!reusable)
					{
						reusable = &c;
						reusable_tag = tag;
					}
					break;
				}
				// Signed: the cell may be from a newer frame than the one this writer is still at
				if (!reusable && int32_t(now_ms - c.time_ms.load(std::memory_order_relaxed)) > int32_t(reclaim_ms))
				{
					// Remembered, but the key may still sit further on
					reusable = &c;
					reusable_tag = tag;
				}
			}

			// Another writer may take the cell first; this answer is then lost and the next one finds a place
			if (reusable && reusable->tag.compare_exchange_strong(reusable_tag, mine, std::memory_order_acq_rel))
			{
				store(*reusable, mine, a);
				return true;
			}
			m_dropped.fetch_add(1, std::memory_order_relaxed);
			return false;
		}

		// Readers are NPC updates on the game or main thread
		bool read(uint64_t key, uint32_t generation, answer& out) const
		{
			const uint64_t wanted = tag_of(key, generation);
			uint32_t index = hash(key);
			for (int probe = 0; probe < max_probe; ++probe, index = (index + 1) & (cell_count - 1))
			{
				const cell& c = m_cells[index];
				const uint64_t tag = c.tag.load(std::memory_order_acquire);
				if (generation_of(tag) != generation)
					return false;
				if (tag != wanted)
					continue;

				for (int attempt = 0; attempt < 64; ++attempt)
				{
					const uint32_t before = c.seq.load(std::memory_order_acquire);
					if (before & 1)
						continue; // being written
					const uint64_t owner = c.data_tag.load(std::memory_order_relaxed);
					const uint32_t bits = c.value_bits.load(std::memory_order_relaxed);
					const uint32_t time = c.time_ms.load(std::memory_order_relaxed);
					const uint32_t spawn = c.spawn.load(std::memory_order_relaxed);
					if (c.seq.load(std::memory_order_acquire) != before)
						continue;
					// The cell was claimed for this pair but may still hold another pair's value
					if (owner != wanted)
						return false;
					memcpy(&out.value, &bits, sizeof(bits));
					out.time_ms = time;
					out.spawn_lo[0] = uint16_t(spawn >> 16);
					out.spawn_lo[1] = uint16_t(spawn);
					return true;
				}
				return false; // a writer kept the cell busy: no answer this time
			}
			return false;
		}

		uint64_t dropped() const
		{
			return m_dropped.load(std::memory_order_relaxed);
		}

	private:
		struct cell
		{
			std::atomic<uint64_t> tag; // generation << key_bits | key: who the cell belongs to
			std::atomic<uint32_t> seq; // odd while a writer is inside
			std::atomic<uint64_t> data_tag; // who the value below belongs to
			std::atomic<uint32_t> value_bits;
			std::atomic<uint32_t> time_ms;
			std::atomic<uint32_t> spawn;

			cell() : tag(0), seq(0), data_tag(0), value_bits(0), time_ms(0), spawn(0)
			{
			}
		};

		// 24 bits of generation: it counts level unloads and script reloads
		static uint64_t tag_of(uint64_t key, uint32_t generation)
		{
			return (uint64_t(generation) << key_bits) | key;
		}

		static uint32_t generation_of(uint64_t tag)
		{
			return uint32_t(tag >> key_bits);
		}

		static uint32_t hash(uint64_t key)
		{
			return uint32_t((key * 0x9E3779B97F4A7C15ull) >> 49); // 15 bits
		}

		static void store(cell& c, uint64_t owner, const answer& a)
		{
			// Two worker threads can be at one pair when a new frame's work overtakes the old one's
			uint32_t seq = c.seq.load(std::memory_order_relaxed);
			for (;;)
			{
				if (seq & 1)
				{
					seq = c.seq.load(std::memory_order_relaxed);
					continue;
				}
				if (c.seq.compare_exchange_weak(seq, seq + 1, std::memory_order_acq_rel))
					break;
			}
			uint32_t bits;
			memcpy(&bits, &a.value, sizeof(bits));
			c.data_tag.store(owner, std::memory_order_relaxed);
			c.value_bits.store(bits, std::memory_order_relaxed);
			c.time_ms.store(a.time_ms, std::memory_order_relaxed);
			c.spawn.store((uint32_t(a.spawn_lo[0]) << 16) | a.spawn_lo[1], std::memory_order_relaxed);
			c.seq.store(seq + 2, std::memory_order_release);
		}

		std::unique_ptr<cell[]> m_cells;
		std::atomic<uint64_t> m_dropped;
	};

	// The boards of all kinds, by name. Generation 0 is never used, so a fresh
	// board is empty.
	class boards
	{
	public:
		enum { max_kinds = 8 };

		boards() : m_generation(1), m_count(0)
		{
			for (int i = 0; i < max_kinds; ++i)
				m_names[i][0] = 0;
		}

		// Level unload and script reload, while no worker writes: everything becomes empty
		void next_generation()
		{
			m_generation.fetch_add(1, std::memory_order_acq_rel);
		}

		uint32_t generation() const
		{
			return m_generation.load(std::memory_order_acquire);
		}

		// Index of the kind, -1 when unknown. Any thread.
		int find(const char* name) const
		{
			const int count = m_count.load(std::memory_order_acquire);
			for (int i = 0; i < count; ++i)
				if (!strcmp(m_names[i], name))
					return i;
			return -1;
		}

		// One thread at a time (the one that loads worker scripts). -1 when the table is full.
		int add(const char* name)
		{
			int index = find(name);
			if (index >= 0)
				return index;
			index = m_count.load(std::memory_order_relaxed);
			if (index >= max_kinds || strlen(name) >= sizeof(m_names[0]))
				return -1;
			strcpy(m_names[index], name);
			m_boards[index].reset(new board());
			m_count.store(index + 1, std::memory_order_release);
			return index;
		}

		board* get(int index) const
		{
			return (index >= 0 && index < m_count.load(std::memory_order_acquire)) ? m_boards[index].get() : nullptr;
		}

		const char* name(int index) const
		{
			return (index >= 0 && index < m_count.load(std::memory_order_acquire)) ? m_names[index] : "";
		}

	private:
		std::atomic<uint32_t> m_generation;
		std::atomic<int> m_count;
		char m_names[max_kinds][32];
		std::unique_ptr<board> m_boards[max_kinds];
	};
}
