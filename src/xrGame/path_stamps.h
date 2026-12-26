#pragma once

// One number for every node of the level, 0 at first: the marks of a search space of mt_paths (path_batch.h).
//
// On a large level (tens of millions of nodes) this is up to 200 MB for each search space, of which a search touches a
// small part. From 4 million nodes on, as with the index table of the search (vertex_manager_fixed_inline.h), it is
// taken as pages from the system: they are zero already and take memory only where they are touched.
class CPathStamps
{
	u32* m_data = nullptr;
	u32 m_count = 0;
	bool m_pages = false;

public:
	enum { pages_from_count = 4 * 1024 * 1024 };

	CPathStamps() = default;
	CPathStamps(const CPathStamps&) = delete;
	CPathStamps& operator=(const CPathStamps&) = delete;
	~CPathStamps() { release(); }

	void create(const u32 count)
	{
		release();
		if (count >= u32(pages_from_count))
		{
			m_data = (u32*)VirtualAlloc(0, size_t(count) * sizeof(u32), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
			m_pages = (m_data != 0);
		}
		if (!m_pages)
			m_data = xr_alloc<u32>(count);
		m_count = count;
		if (!m_pages)
			clear();
	}

	void release()
	{
		if (m_pages)
			VirtualFree(m_data, 0, MEM_RELEASE);
		else
			xr_free(m_data);
		m_data = nullptr;
		m_count = 0;
		m_pages = false;
	}

	// once in 4 billion searches, so it may touch every page
	void clear() { ZeroMemory(m_data, size_t(m_count) * sizeof(u32)); }

	IC u32& operator[](const u32 index) { return m_data[index]; }
	IC const u32& operator[](const u32 index) const { return m_data[index]; }
};
