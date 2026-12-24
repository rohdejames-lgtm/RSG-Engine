////////////////////////////////////////////////////////////////////////////
//	Module 		: id_generator.h
//	Created 	: 28.08.2003
//  Modified 	: 24.12.2026
//	Author		: Dmitriy Iassenev and Oles' Shyshkovtsov
//	Description : ID generation class template
////////////////////////////////////////////////////////////////////////////

#pragma once

#include <algorithm>
#include "../xrCore/wide_id.h"

// Hands out ids from 0 to tMaxValue. An id is free again after vfFreeID; of the free ones those that were
// freed longest ago go first, by blocks of 256.
//
// Ids below tLowEnd fit in 16 bits everywhere: in packets, saves and scripts. They are handed out in the same
// order as ever, and the high ones only when fewer than LOW_RESERVE low ones are left. The reserve keeps an
// id that was just freed from being used again at once. 65535 is the invalid id and is never handed out;
// 65534 stands for the escape of the stored form and is only given to an old save that asks for it.
template <typename TIME_ID, unsigned int tLowEnd, unsigned int tMaxValue>
class CWideIDGenerator
{
	static const unsigned int BLOCK_SIZE = 256;
	static const unsigned int LOW_BLOCKS = (xr_wide_id_invalid + 1) / BLOCK_SIZE;
	static const unsigned int BLOCKS = (tMaxValue + 1) / BLOCK_SIZE;
	static const unsigned int LOW_RESERVE = 1024;
	static const unsigned int HIGH_RESERVE = 1024;

	static_assert(tLowEnd <= xr_wide_id_invalid && tLowEnd > xr_wide_id_invalid - BLOCK_SIZE, "the low ids end in their last block");
	static_assert(tMaxValue <= xr_wide_id_max && (tMaxValue + 1) % BLOCK_SIZE == 0 && BLOCKS > LOW_BLOCKS, "whole blocks");

	struct SBlock
	{
		unsigned int m_count;
		TIME_ID m_time;
		unsigned char m_ids[BLOCK_SIZE];

		bool operator<(const SBlock& b) const
		{
			return (m_count && ((m_time < b.m_time) || !b.m_count));
		}
	};

	SBlock m_blocks[BLOCKS];
	unsigned int m_low_reserve = LOW_RESERVE;
	unsigned int m_low_free;
	unsigned int m_high_free; // in the open blocks
	unsigned int m_open; // high blocks from here on were never used
	bool m_special[BLOCK_SIZE]; // ids of the last low block that are not handed out: true = taken on request

	static bool special(unsigned int id) { return id >= tLowEnd && id < xr_wide_id_invalid; }

	unsigned int take(SBlock& block)
	{
		const unsigned int index = static_cast<unsigned int>(&block - m_blocks);
		--(index < LOW_BLOCKS ? m_low_free : m_high_free);
		return index * BLOCK_SIZE + block.m_ids[--block.m_count];
	}

	void open_until(unsigned int blocks)
	{
		for (; m_open < blocks; ++m_open)
			m_high_free += BLOCK_SIZE;
	}

public:
	CWideIDGenerator() { reset(); }

	void reset()
	{
		for (unsigned int i = 0; i < BLOCKS; ++i)
		{
			SBlock& block = m_blocks[i];
			block.m_count = i == LOW_BLOCKS - 1 ? tLowEnd % BLOCK_SIZE : BLOCK_SIZE;
			block.m_time = 0;
			for (unsigned int j = 0; j < block.m_count; ++j)
				block.m_ids[j] = static_cast<unsigned char>(block.m_count - 1 - j);
		}
		std::fill(m_special, m_special + BLOCK_SIZE, false);
		m_low_free = tLowEnd;
		m_high_free = 0;
		m_open = LOW_BLOCKS;
	}

	// Test only: all ids are high ones from now on, as on a map that has used up the low ones
	void high_ids_only() { m_low_reserve = tLowEnd; }

	unsigned int free_count() const { return m_low_free + m_high_free + (BLOCKS - m_open) * BLOCK_SIZE; }

	// The invalid id asks for any free one, another value for exactly this one
	unsigned int tfGetID(unsigned int id = xr_wide_id_invalid)
	{
		if (id == xr_wide_id_invalid)
		{
			if (m_low_free > m_low_reserve)
				return take(*std::min_element(m_blocks, m_blocks + LOW_BLOCKS));

			if (m_high_free <= HIGH_RESERVE && m_open < BLOCKS)
				open_until(m_open + 1);
			if (m_high_free)
				return take(*std::min_element(m_blocks + LOW_BLOCKS, m_blocks + m_open));

			R_ASSERT2(m_low_free, "Not enough IDs");
			return take(*std::min_element(m_blocks, m_blocks + LOW_BLOCKS));
		}

		R_ASSERT2(id <= tMaxValue, "Requesting ID is invalid!");
		if (special(id))
		{
			R_ASSERT2(!m_special[id % BLOCK_SIZE], "Requesting ID has already been used!");
			m_special[id % BLOCK_SIZE] = true;
			return id;
		}

		const unsigned int index = id / BLOCK_SIZE;
		if (index >= m_open)
			open_until(index + 1);
		SBlock& block = m_blocks[index];
		unsigned char* const end = block.m_ids + block.m_count;
		unsigned char* const found = std::find(block.m_ids, end, static_cast<unsigned char>(id % BLOCK_SIZE));
		R_ASSERT2(found != end, "Requesting ID has already been used!");
		*found = block.m_ids[--block.m_count];
		--(index < LOW_BLOCKS ? m_low_free : m_high_free);
		return id;
	}

	void vfFreeID(unsigned int id, TIME_ID time)
	{
		if (id == xr_wide_id_invalid) // an object that never got an id
			return;
		if (id > tMaxValue)
			return;
		if (special(id))
		{
			m_special[id % BLOCK_SIZE] = false;
			return;
		}

		const unsigned int index = id / BLOCK_SIZE;
		SBlock& block = m_blocks[index];
		// Freed twice: once is enough, else two objects would get the same id
		if (index >= m_open || std::find(block.m_ids, block.m_ids + block.m_count, static_cast<unsigned char>(id % BLOCK_SIZE)) != block.m_ids + block.m_count)
			return;
		block.m_ids[block.m_count++] = static_cast<unsigned char>(id % BLOCK_SIZE);
		block.m_time = time;
		++(index < LOW_BLOCKS ? m_low_free : m_high_free);
	}
};
