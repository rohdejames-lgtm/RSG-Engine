#pragma once
// What the snapshot builder (npc_frame_build.cpp) keeps from one frame to the
// next so that a frame costs little. No engine headers: tests/npc_frame builds
// this file alone.
#include "npc_frame.h"
#include <cmath>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace npc_frame_space
{
	// Frames are used again once their last reader is done, with the memory of
	// their lists. Any thread may be the last reader.
	class frame_recycler
	{
	public:
		frame_recycler() : m_store(std::make_shared<store>())
		{
		}

		std::shared_ptr<npc_frame> take()
		{
			npc_frame* frame = nullptr;
			{
				std::lock_guard<std::mutex> guard(m_store->lock);
				if (!m_store->spare.empty())
				{
					frame = m_store->spare.back();
					m_store->spare.pop_back();
				}
			}
			if (!frame)
				frame = new npc_frame();
			frame->restart();
			// The store lives as long as any frame: a reader may outlast the recycler
			std::shared_ptr<store> home = m_store;
			return std::shared_ptr<npc_frame>(frame, [home](npc_frame* done) { home->give_back(done); });
		}

	private:
		struct store
		{
			enum { most = 4 };
			std::mutex lock;
			std::vector<npc_frame*> spare;

			~store()
			{
				for (npc_frame* frame : spare)
					delete frame;
			}

			void give_back(npc_frame* frame)
			{
				{
					std::lock_guard<std::mutex> guard(lock);
					if (spare.size() < size_t(most))
					{
						spare.push_back(frame);
						return;
					}
				}
				delete frame;
			}
		};

		std::shared_ptr<store> m_store;
	};

	// The targets of one observer, each once, handed out in the order of their slots
	class target_set
	{
	public:
		void start(size_t row_count)
		{
			m_bits.assign((row_count + 63) / 64, 0);
			if (m_time.size() < row_count)
				m_time.resize(row_count);
		}

		// Added more than once: the newest time counts
		void add(uint16_t slot, uint32_t time)
		{
			uint64_t& word = m_bits[slot / 64];
			const uint64_t bit = uint64_t(1) << (slot % 64);
			if (!(word & bit))
			{
				word |= bit;
				m_time[slot] = time;
			}
			else if (m_time[slot] < time)
				m_time[slot] = time;
		}

		// Calls function(slot, time) for each and empties the set
		template <typename F>
		void take(F function)
		{
			for (size_t i = 0; i < m_bits.size(); ++i)
			{
				uint64_t word = m_bits[i];
				m_bits[i] = 0;
				while (word)
				{
					const uint16_t slot = uint16_t(i * 64 + lowest_bit(word));
					word &= word - 1;
					function(slot, m_time[slot]);
				}
			}
		}

	private:
		static uint32_t lowest_bit(uint64_t word)
		{
#ifdef _MSC_VER
			unsigned long index;
			_BitScanForward64(&index, word);
			return uint32_t(index);
#else
			return uint32_t(__builtin_ctzll(word));
#endif
		}

		std::vector<uint64_t> m_bits;
		std::vector<uint32_t> m_time;
	};

	// The relation of everyone to everyone, looked up again only after relation_changes()
	// has moved. Objects are known by a small number they keep while they live.
	class relation_cache
	{
	public:
		struct cell
		{
			uint32_t changes; // value of the change counter it was looked up at, 0 = never
			int8_t relation;
			uint8_t enemy;
			uint16_t reserved;
		};

		relation_cache() : m_size(0)
		{
		}

		// The number has a new owner (or its first): nothing is known about it
		void forget(uint16_t number)
		{
			if (number >= m_size)
			{
				// Everything is looked up again; happens a few times in a session
				m_size = (size_t(number) + 32) / 32 * 32;
				m_cells.assign(m_size * m_size, cell());
				return;
			}
			for (size_t i = 0; i < m_size; ++i)
				m_cells[number * m_size + i] = m_cells[i * m_size + number] = cell();
		}

		// lookup(cell&) sets relation and enemy
		template <typename F>
		const cell& get(uint16_t observer, uint16_t target, uint32_t changes, F lookup)
		{
			cell& c = m_cells[observer * m_size + target];
			if (c.changes != changes)
			{
				lookup(c);
				c.changes = changes;
			}
			return c;
		}

	private:
		size_t m_size;
		std::vector<cell> m_cells;
	};

	// True once per interval, for different numbers at different times, so that the work
	// spreads over the frames. "last" belongs to the caller and starts at 0.
	inline bool due(uint32_t now_ms, uint32_t interval_ms, uint32_t number, uint32_t& last)
	{
		if (!interval_ms)
			interval_ms = 1;
		const uint32_t turn = uint32_t((uint64_t(now_ms) + uint64_t(number % 16) * interval_ms / 16) / interval_ms) + 1;
		if (turn == last)
			return false;
		last = turn;
		return true;
	}

	// Same objects in the same slots: pairs of the one frame can go into the other
	inline bool same_rows(const npc_frame& a, const npc_frame& b)
	{
		if (a.rows.size() != b.rows.size())
			return false;
		for (size_t i = 0; i < a.rows.size(); ++i)
			if (a.rows[i].id != b.rows[i].id || a.rows[i].spawn_serial != b.rows[i].spawn_serial)
				return false;
		return true;
	}

	// The parts of a pair that follow from this frame's rows. askable: per slot, the
	// engine's tests of the target alone let it through.
	inline void refresh_pair(const npc_frame& frame, const std::vector<uint8_t>& askable, pair_row& pair)
	{
		const npc_row& from = frame.rows[pair.observer_slot];
		const npc_row& to = frame.rows[pair.target_slot];
		const float dx = from.pos[0] - to.pos[0], dy = from.pos[1] - to.pos[1], dz = from.pos[2] - to.pos[2];
		pair.dist = std::sqrt(dx * dx + dy * dy + dz * dz);
		pair.flags &= uint8_t(~pair_tests_passed);
		if ((pair.flags & pair_relation_enemy) && askable[pair.target_slot])
			pair.flags |= pair_tests_passed;
	}

	// One observer's pairs as they were in the frame before, with this frame's distances
	inline void carry_over(npc_frame& frame, const npc_frame& before, int list, uint16_t observer_slot, const std::vector<uint8_t>& askable)
	{
		const uint32_t end = before.first_pair[list][size_t(observer_slot) + 1];
		for (uint32_t i = before.first_pair[list][observer_slot]; i < end; ++i)
		{
			frame.pairs[list].push_back(before.pairs[list][i]);
			refresh_pair(frame, askable, frame.pairs[list].back());
		}
	}
}
