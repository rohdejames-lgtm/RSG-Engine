#pragma once
#include <memory>

// Positions of skinned vertices, remembered while the faces of one bone are walked: neighbouring faces share their
// vertices, so each one came up about six times and was put together from up to four bones every time.
// One per thread. A place is used by several vertices; the later one takes it, so a miss only costs the work of before.
// No engine headers: tests/wallmarks builds this file on its own.
template <typename Position>
class SkinnedVertexCache
{
	enum : unsigned { places = 4096, rounds = 0xffff }; // 64 KB

	struct Place
	{
		Position position;
		unsigned key; // round << 16 | vertex; round 0 is never used
	};

	std::unique_ptr<Place[]> table;
	unsigned round = 0;

public:
	// Before the first vertex of another mesh, bone or pose
	void begin()
	{
		if (!table || (round == rounds))
		{
			if (!table)
				table.reset(new Place[places]);
			for (unsigned i = 0; i < places; ++i)
				table[i].key = 0;
			round = 0;
		}
		++round;
	}

	// skin(position) works the vertex out. The reference is good until the next call
	template <typename Skin>
	const Position& get(unsigned short vertex, const Skin& skin)
	{
		Place& place = table[vertex % places];
		const unsigned key = (round << 16) | vertex;
		if (place.key != key)
		{
			skin(place.position);
			place.key = key;
		}
		return place.position;
	}
};
