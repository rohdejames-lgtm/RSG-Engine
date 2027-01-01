#pragma once

// The closed vertices of a search space of mt_paths (path_batch.h), one bit each.
//
// A search closes the vertices along the borders of a few restrictors, so the bits are held in tiles of 32768, and a
// page (the upper 17 bits of a vertex number) gets one when its first vertex is closed. Any number may be asked about.
// open_all() goes over the pages in use only.
class CPathMarks
{
	enum
	{
		tile_shift = 15,
		tile_words = 1 << (tile_shift - 5),
		page_count = 1 << (32 - tile_shift)
	};

	xr_vector<u16> m_tile_of; // for each page its tile; 0: no vertex of it is closed
	xr_vector<u32> m_bits; // the tiles side by side; those not in use, and tile 0 for ever, are all zero
	xr_vector<u32> m_pages; // the pages with a tile; the first has tile 1, and so on

	IC u32 word(const u32 vertex_id) const
	{
		return ((u32(m_tile_of[vertex_id >> tile_shift]) << (tile_shift - 5)) + ((vertex_id & ((1 << tile_shift) - 1)) >> 5));
	}

	void give_tile(const u32 page)
	{
		m_pages.push_back(page);
		const u32 tile = m_pages.size();
		R_ASSERT2(tile <= 65535, "Closed vertices in too many pages");
		if (m_bits.size() < (tile + 1) * tile_words)
			m_bits.resize((tile + 1) * tile_words, 0u);
		m_tile_of[page] = u16(tile);
	}

public:
	CPathMarks() : m_tile_of(page_count, u16(0)), m_bits(tile_words, 0u) {}
	CPathMarks(const CPathMarks&) = delete;
	CPathMarks& operator=(const CPathMarks&) = delete;

	IC bool closed(const u32 vertex_id) const { return ((m_bits[word(vertex_id)] >> (vertex_id & 31)) & 1) != 0; }

	IC void close(const u32 vertex_id)
	{
		const u32 page = vertex_id >> tile_shift;
		if (!m_tile_of[page])
			give_tile(page);
		m_bits[word(vertex_id)] |= 1u << (vertex_id & 31);
	}

	// where nothing is closed this writes a zero over a zero of tile 0
	IC void open(const u32 vertex_id) { m_bits[word(vertex_id)] &= ~(1u << (vertex_id & 31)); }

	void open_all()
	{
		if (m_pages.empty())
			return;
		ZeroMemory(m_bits.data() + tile_words, size_t(m_pages.size()) * tile_words * sizeof(u32));
		for (u32 i = 0, n = m_pages.size(); i < n; ++i)
			m_tile_of[m_pages[i]] = 0;
		m_pages.clear();
	}

	size_t memory() const
	{
		return (m_tile_of.capacity() * sizeof(u16) + (m_bits.capacity() + m_pages.capacity()) * sizeof(u32));
	}
};
