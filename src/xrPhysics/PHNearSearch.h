#pragma once

// One search of the spatial tree for several collisions of the same object in a row: a step of an NPC collides three
// times within a few centimetres, the correction of the camera up to a hundred times. begin() takes everything near a
// box somewhat larger than the object; take() then picks out what the search for the object's own box would have
// found, in the same order. No engine headers: tests/near_search builds this file alone.
//
// List holds what the tree gives out (->spatial.sphere), Box is Fbox, Vector is Fvector.
template <typename List, typename Box, typename Vector>
class CPHNearSearch
{
	const void* m_owner = nullptr;
	Box m_box;
	List m_found;

public:
	// search(list, center, size): ISpatial_DB::q_box with the mask of the later questions
	template <typename Search>
	void begin(const void* owner, const Vector& center, const Vector& size, float margin, const Search& search)
	{
		Vector wide;
		wide.set(size.x + margin, size.y + margin, size.z + margin);
		m_owner = nullptr;
		m_found.clear_not_free();
		search(m_found, center, wide);
		m_box.setb(center, wide);
		m_owner = owner;
	}

	// Also when an object other than the owner moves, comes or goes: the list may lack it, or have it too much
	void drop()
	{
		if (!m_owner)
			return;
		m_owner = nullptr;
		m_found.clear_not_free();
	}

	const void* owner() const { return m_owner; }

	// False: not known here, ask the tree
	bool take(const void* owner, const Vector& center, const Vector& size, List& result) const
	{
		if (!owner || (m_owner != owner))
			return false;

		Box box;
		box.setb(center, size);
		if (!((box.min.x >= m_box.min.x) && (box.min.y >= m_box.min.y) && (box.min.z >= m_box.min.z) &&
			(box.max.x <= m_box.max.x) && (box.max.y <= m_box.max.y) && (box.max.z <= m_box.max.z)))
			return false;

		result.clear_not_free();
		for (const auto& item : m_found)
		{
			// As spatial_box_walker::walk
			const Vector& P = item->spatial.sphere.P;
			const float R = item->spatial.sphere.R;
			Box sphere;
			sphere.set(P.x - R, P.y - R, P.z - R, P.x + R, P.y + R, P.z + R);
			if (sphere.intersect(box))
				result.push_back(item);
		}
		return true;
	}
};
