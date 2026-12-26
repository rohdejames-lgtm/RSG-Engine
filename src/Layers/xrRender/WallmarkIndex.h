#pragma once

// The different corners of a mark and its triangles as numbers into them (r2_wallmarks_indexed).
// A mark is kept as three whole corners per triangle, and neighbours share most of them.
struct WallmarkIndex
{
	static constexpr u32 max_corners = 65535;

	xr_vector<u16> corners; // the first place of each different corner in the mark
	xr_vector<u16> triangles; // into corners, three each
	bool built = false; // with corners empty: too many for 16 bits

	void clear()
	{
		corners.clear();
		triangles.clear();
		built = false;
	}

	// same(a, b) must be true only for corners that give the same vertex bit for bit. table is scratch
	template <typename Hash, typename Same>
	void build(u32 total, xr_vector<u16>& table, Hash&& hash, Same&& same)
	{
		clear();
		built = true;
		if (total > max_corners)
			return;
		constexpr u16 none = 0xffff;
		u32 size = 16;
		while (size < total * 2)
			size *= 2;
		table.assign(size, none);
		triangles.reserve(total);
		for (u32 corner = 0; corner < total; corner++)
		{
			u32 at = hash(corner) & (size - 1);
			while (table[at] != none && !same(u32(corners[table[at]]), corner))
				at = (at + 1) & (size - 1);
			if (table[at] == none)
			{
				table[at] = u16(corners.size());
				corners.push_back(u16(corner));
			}
			triangles.push_back(table[at]);
		}
	}

	static u32 hash_bytes(const void* data, u32 dwords)
	{
		const u32* values = (const u32*)data;
		u32 hash = 2166136261u;
		for (u32 i = 0; i < dwords; i++)
			hash = (hash ^ values[i]) * 16777619u;
		return hash ^ (hash >> 15);
	}
};
