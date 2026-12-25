#include "stdafx.h"
#include "ISpatial.h"

#include <xmmintrin.h>

// Console variable fast_box. 1: the search below, with the ideas of the one in ISpatial_q_frustum.cpp. 0: the one before
// it, spatial_box_walker; same objects, same order
int g_fast_box = 1;

namespace
{
// c_spatial_offset; the fourth halves the radius
const float _MM_ALIGN16 child_offset[8][4] = {
	{-1, -1, -1, -1}, {1, -1, -1, -1}, {-1, 1, -1, -1}, {1, 1, -1, -1}, {-1, -1, 1, -1}, {1, -1, 1, -1}, {-1, 1, 1, -1}, {1, 1, 1, -1}};

// found(object) for the objects of these types whose box touches the box: a node's own ones, then those of its children in
// their order. It ends when found returns true.
// The sums and comparisons are those of Fbox::intersect in spatial_box_walker, so a sphere that is not a number is found
// here too. The corners of the nodes are reached by another way: both are exact, the tree is some power of two wide around
// 0 and halves down to c_spatial_min (ISpatial_DB::initialize), so all of them are whole numbers.
template <class Found>
ICF void walk_box(const ISpatial_NODE* root, const Fvector& center, float bounds, u32 types, const Fvector& at, const Fvector& size, Found&& found)
{
	Fbox box;
	box.setb(at, size);
	const __m128 box_min = _mm_setr_ps(box.min.x, box.min.y, box.min.z, 0), box_max = _mm_setr_ps(box.max.x, box.max.y, box.max.z, 0);
	// Bits 0 to 2: the axes on which the two lie apart
	const auto apart = [&](__m128 low, __m128 high)
	{
		return u32(_mm_movemask_ps(_mm_or_ps(_mm_cmplt_ps(high, box_min), _mm_cmpgt_ps(low, box_max)))) & 7;
	};

	const __m128 root_place = _mm_setr_ps(center.x, center.y, center.z, bounds);
	const __m128 root_reach = _mm_set1_ps(2 * bounds);
	if (apart(_mm_sub_ps(root_place, root_reach), _mm_add_ps(root_place, root_reach)))
		return;

	// Nodes that are reached, the next one on top. Every level leaves at most 7 waiting, and there are 10 levels from
	// 4096 m down to c_spatial_min: at most 64
	struct waiting
	{
		__m128 place; // centre and radius
		const ISpatial_NODE* node;
	} stack[96];
	u32 nodes = 0;
	stack[nodes++] = {root_place, root};

	// Objects on their way from memory: each one is asked for when its node is reached, and tested when as many others
	// have been asked for after it. First in, first out, so their order stays
	const ISpatialShared* coming[16];
	const u32 places = sizeof(coming) / sizeof(coming[0]);
	u32 asked = 0, tested = 0;
	const auto test_next = [&]
	{
		const ISpatialShared& next = *coming[tested++ % places];
		const ISpatial* const S = next.get();
		if (!(S->spatial.type & types))
			return false;
		const __m128 sphere = _mm_loadu_ps(&S->spatial.sphere.P.x); // centre and radius
		const __m128 radius = _mm_shuffle_ps(sphere, sphere, _MM_SHUFFLE(3, 3, 3, 3));
		return !apart(_mm_sub_ps(sphere, radius), _mm_add_ps(sphere, radius)) && found(next);
	};
	static_assert(offsetof(Fsphere, R) == 3 * sizeof(float), "centre and radius are read together");

	while (nodes)
	{
		--nodes;
		const __m128 place = stack[nodes].place;
		const ISpatial_NODE* const node = stack[nodes].node;

		const u32 count = u32(node->items.size());
		const ISpatialShared* const items = count ? &node->items.front() : nullptr;
		for (u32 i = 0; i < count; ++i)
		{
			const ISpatial* const S = items[i].get();
			if (!S)
				continue;
			_mm_prefetch((const char*)&S->spatial.type, _MM_HINT_T0);
			_mm_prefetch((const char*)&S->spatial.sphere.R, _MM_HINT_T0);
			if (asked - tested == places && test_next())
				return;
			coming[asked++ % places] = items + i;
		}

		u32 there = 0;
		for (u32 octant = 0; octant < 8; ++octant)
			there |= u32(node->children[octant] != nullptr) << octant;
		if (!there)
			continue;

		// A child's centre is half a radius away from the parent's, its box reaches one radius from there. So on every axis
		// four children reach from -1.5 to 0.5 and the four others from -0.5 to 1.5
		const __m128 radius = _mm_shuffle_ps(place, place, _MM_SHUFFLE(3, 3, 3, 3));
		const __m128 half = _mm_mul_ps(radius, _mm_set1_ps(0.5f)), more = _mm_add_ps(radius, half);
		const u32 lower = apart(_mm_sub_ps(place, more), _mm_add_ps(place, half));
		const u32 upper = apart(_mm_sub_ps(place, half), _mm_add_ps(place, more));
		static const u8 lower_children[3] = {0x55, 0x33, 0x0f};
		for (u32 axis = 0; axis < 3; ++axis)
		{
			if (lower & (1u << axis))
				there &= ~u32(lower_children[axis]);
			if (upper & (1u << axis))
				there &= lower_children[axis];
		}

		// From the last to the first, so that the first is on top
		for (int octant = 7; octant >= 0; --octant)
		{
			if (!(there & (1u << octant)))
				continue;
			const ISpatial_NODE* const child = node->children[octant];
			_mm_prefetch((const char*)child, _MM_HINT_T0);
			_mm_prefetch((const char*)child + 64, _MM_HINT_T0);
			stack[nodes++] = {_mm_add_ps(place, _mm_mul_ps(_mm_load_ps(child_offset[octant]), half)), child};
		}
	}
	while (tested != asked)
		if (test_next())
			return;
}
}

// fast_box 0
extern Fvector c_spatial_offset[8];

class _MM_ALIGN16 spatial_box_walker
{
public:
	u32 mask;
	Fvector center;
	Fvector size;
	Fbox box;
	ISpatial_DB* space;

	bool bFirst = false;
public:
	spatial_box_walker(ISpatial_DB* _space, u32 _mask, const Fvector& _center, const Fvector& _size)
	{
		mask = _mask;
		center = _center;
		size = _size;
		box.setb(center, size);
		space = _space;
	}

	void walk(xr_vector<ISpatialShared>& R, ISpatial_NODE* N, Fvector& n_C, float n_R)
	{
		// box
		float n_vR = 2 * n_R;
		Fbox BB;
		BB.set(n_C.x - n_vR, n_C.y - n_vR, n_C.z - n_vR, n_C.x + n_vR, n_C.y + n_vR, n_C.z + n_vR);
		if (!BB.intersect(box))
			return;

		// test items
		for (const ISpatialShared& S : N->items)
		{
			if (!S.get()) continue;
			if (0 == (S->spatial.type & mask))
				continue;

			Fvector& sC = S->spatial.sphere.P;
			float sR = S->spatial.sphere.R;
			Fbox sB;
			sB.set(sC.x - sR, sC.y - sR, sC.z - sR, sC.x + sR, sC.y + sR, sC.z + sR);
			if (!sB.intersect(box)) continue;

			R.push_back(S);
			if (bFirst) return;
		}

		// recurse
		float c_R = n_R / 2;
		for (u32 octant = 0; octant < 8; octant++)
		{
			if (0 == N->children[octant]) continue;
			Fvector c_C;
			c_C.mad(n_C, c_spatial_offset[octant], c_R);
			walk(R, N->children[octant], c_C, c_R);
			if (bFirst && !R.empty()) return;
		}
	}
};

void ISpatial_DB::q_box(xr_vector<ISpatialShared>& R, u32 _o, u32 _mask, const Fvector& _center, const Fvector& _size)
{
	PROF_EVENT(PROF_CAT(Scene));
	xrSRWLockGuard guard(&db_lock, true);
	if (!m_root)
		return;

	R.clear();
	if (g_fast_box)
	{
		const bool first = !!(_o & O_ONLYFIRST);
		walk_box(m_root, m_center, m_bounds, _mask, _center, _size, [&R, first](const ISpatialShared& S)
		{
			R.push_back(S);
			return first;
		});
		return;
	}

	spatial_box_walker W(this, _mask, _center, _size);
	W.bFirst = !!(_o&O_ONLYFIRST);
	W.walk(R, m_root, m_center, m_bounds);
}

void ISpatial_DB::q_sphere(xr_vector<ISpatialShared>& R, u32 _o, u32 _mask, const Fvector& _center, const float _radius)
{
	Fvector _size = {_radius, _radius, _radius};
	q_box(R, _o, _mask, _center, _size);
}

void ISpatial_DB::q_sphere_objects(xr_vector<CObject*>& R, u32 _mask, const Fvector& _center, const float _radius, const CObject* _ignore)
{
	PROF_EVENT("ISpatial_DB::q_box", PROF_CAT(Scene));
	R.clear();
	xrSRWLockGuard guard(&db_lock, true);
	if (!m_root)
		return;

	Fsphere sphere;
	sphere.set(_center, _radius);
	const Fvector size = {_radius, _radius, _radius};
	walk_box(m_root, m_center, m_bounds, _mask, _center, size, [&](const ISpatialShared& S)
	{
		if (sphere.intersect(S->spatial.sphere))
			if (CObject* object = S->dcast_CObject())
				if (object != _ignore)
					R.push_back(object);
		return false;
	});
}
