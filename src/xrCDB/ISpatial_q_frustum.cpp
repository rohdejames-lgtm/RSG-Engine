#include "stdafx.h"
#include "ISpatial.h"
#include "frustum.h"

#include <xmmintrin.h>

// Console variable fast_frustum. 1: the search below. 0: the one before it, at the end of the file; same objects, same order
int g_fast_frustum = 1;

// A search looks at some hundred nodes that are nowhere near the cache. So a child is asked for only when its box is known
// to be reached, and before it is needed; all planes are tested at once. The sums are those of CFrustum::testAABB and
// testSphere, in the same order and without the early ends, so the answers are the same to the last bit. The corners of the
// nodes are reached by another way than before: both are exact, the tree is 2048 m wide around 0 or a doubling of that, and halves down to
// c_spatial_min (ISpatial_DB::initialize), so all of them are whole numbers.
namespace
{
struct frustum_planes
{
	static const u32 groups = (FRUSTUM_MAXPLANES + 3) / 4;
	struct
	{
		__m128 x, y, z, d;
	} four[groups]; // for spheres: four planes against one sphere
	struct box_plane // four children against one plane. Corners of their boxes from the centre of the parent, in its radii
	{
		__m128 n_x, n_y, n_z, d;
		__m128 near_x, near_y, far_x, far_y; // child 0 to 3, the lowest bit of their number is x, the next one y
		__m128 near_z[2], far_z[2]; // children 0 to 3 and 4 to 7
	} planes[FRUSTUM_MAXPLANES];
	u32 count, used;

	explicit frustum_planes(const CFrustum& F) : count(u32(F.p_count)), used((count + 3) / 4)
	{
		_MM_ALIGN16 float n[4][groups * 4] = {};
		for (u32 i = 0; i < count; ++i)
		{
			const CFrustum::fplane& P = F.planes[i];
			n[0][i] = P.n.x;
			n[1][i] = P.n.y;
			n[2][i] = P.n.z;
			n[3][i] = P.d;

			// frustum_aabb_remap: with a positive normal the lower side is the near one. A child's centre is half a radius
			// away from the parent's, its box reaches one radius from there
			const float lower_side[2] = {-1.5f, -0.5f}, upper_side[2] = {0.5f, 1.5f}; // of the lower and the upper child
			const bool x = !(P.aabb_overlap_id & 4), y = !(P.aabb_overlap_id & 2), z = !(P.aabb_overlap_id & 1);
			const float *const nx = x ? lower_side : upper_side, *const fx = x ? upper_side : lower_side;
			const float *const ny = y ? lower_side : upper_side, *const fy = y ? upper_side : lower_side;
			const float *const nz = z ? lower_side : upper_side, *const fz = z ? upper_side : lower_side;
			box_plane& B = planes[i];
			B.n_x = _mm_set1_ps(P.n.x);
			B.n_y = _mm_set1_ps(P.n.y);
			B.n_z = _mm_set1_ps(P.n.z);
			B.d = _mm_set1_ps(P.d);
			B.near_x = _mm_setr_ps(nx[0], nx[1], nx[0], nx[1]);
			B.far_x = _mm_setr_ps(fx[0], fx[1], fx[0], fx[1]);
			B.near_y = _mm_setr_ps(ny[0], ny[0], ny[1], ny[1]);
			B.far_y = _mm_setr_ps(fy[0], fy[0], fy[1], fy[1]);
			for (int upper = 0; upper < 2; ++upper)
			{
				B.near_z[upper] = _mm_set1_ps(nz[upper]);
				B.far_z[upper] = _mm_set1_ps(fz[upper]);
			}
		}
		for (u32 g = 0; g < groups; ++g)
			four[g] = {_mm_load_ps(n[0] + g * 4), _mm_load_ps(n[1] + g * 4), _mm_load_ps(n[2] + g * 4), _mm_load_ps(n[3] + g * 4)};
	}

	// Is the sphere behind one of the planes in mask?
	ICF bool outside(const Fsphere& S, u32 mask) const
	{
		const __m128 x = _mm_set1_ps(S.P.x), y = _mm_set1_ps(S.P.y), z = _mm_set1_ps(S.P.z), r = _mm_set1_ps(S.R);
		u32 behind = 0;
		for (u32 g = 0; g < used; ++g)
		{
			const auto& P = four[g];
			const __m128 dot = _mm_add_ps(_mm_add_ps(_mm_mul_ps(P.x, x), _mm_mul_ps(P.y, y)), _mm_mul_ps(P.z, z));
			behind |= u32(_mm_movemask_ps(_mm_cmpgt_ps(_mm_add_ps(dot, P.d), r))) << (g * 4);
		}
		return (behind & mask) != 0;
	}

	// The eight children of the node at place (centre and radius): a bit for each whose box is not behind one of the planes
	// in mask; masks: for these the planes their box is not entirely in front of
	ICF u32 children(__m128 place, u32 mask, u32 (&masks)[8]) const
	{
		const __m128 cx = _mm_shuffle_ps(place, place, _MM_SHUFFLE(0, 0, 0, 0)), cy = _mm_shuffle_ps(place, place, _MM_SHUFFLE(1, 1, 1, 1));
		const __m128 cz = _mm_shuffle_ps(place, place, _MM_SHUFFLE(2, 2, 2, 2)), radius = _mm_shuffle_ps(place, place, _MM_SHUFFLE(3, 3, 3, 3));
		const __m128 zero = _mm_setzero_ps();
		u32 left = 255;
		for (u32& m : masks)
			m = mask;
		for (u32 i = 0; i < count && left; ++i)
		{
			if (!(mask & (1u << i)))
				continue;
			const box_plane& P = planes[i];
			const auto dot = [&](__m128 x, __m128 y, __m128 z)
			{
				const __m128 xy = _mm_add_ps(_mm_mul_ps(P.n_x, _mm_add_ps(cx, _mm_mul_ps(x, radius))), _mm_mul_ps(P.n_y, _mm_add_ps(cy, _mm_mul_ps(y, radius))));
				return _mm_add_ps(_mm_add_ps(xy, _mm_mul_ps(P.n_z, _mm_add_ps(cz, _mm_mul_ps(z, radius)))), P.d);
			};
			const u32 behind = u32(_mm_movemask_ps(_mm_cmpgt_ps(dot(P.near_x, P.near_y, P.near_z[0]), zero)))
				| (u32(_mm_movemask_ps(_mm_cmpgt_ps(dot(P.near_x, P.near_y, P.near_z[1]), zero))) << 4);
			left &= ~behind;
			u32 in_front = left & (u32(_mm_movemask_ps(_mm_cmple_ps(dot(P.far_x, P.far_y, P.far_z[0]), zero)))
				| (u32(_mm_movemask_ps(_mm_cmple_ps(dot(P.far_x, P.far_y, P.far_z[1]), zero))) << 4));
			for (u32 child = 0; in_front; ++child, in_front >>= 1)
				if (in_front & 1)
					masks[child] &= ~(1u << i);
		}
		return left;
	}
};

// c_spatial_offset; the fourth halves the radius
const float _MM_ALIGN16 child_offset[8][4] = {
	{-1, -1, -1, -1}, {1, -1, -1, -1}, {-1, 1, -1, -1}, {1, 1, -1, -1}, {-1, -1, 1, -1}, {1, -1, 1, -1}, {-1, 1, 1, -1}, {1, 1, 1, -1}};

// found(object) for the objects of these types in the frustum: a node's own ones, then those of its children in their order
template <class Found>
ICF void walk(const ISpatial_NODE* root, const Fvector& center, float bounds, u32 types, const CFrustum& F, Found&& found)
{
	u32 root_mask = F.getMask();
	{
		const float n_vR = 2 * bounds;
		Fbox BB;
		BB.set(center.x - n_vR, center.y - n_vR, center.z - n_vR, center.x + n_vR, center.y + n_vR, center.z + n_vR);
		if (fcvNone == F.testAABB(BB.data(), root_mask))
			return;
	}
	const frustum_planes planes(F);

	// Nodes that are reached, the next one on top. Every level leaves at most 7 waiting, and there are 8 levels from 1024 m
	// down to c_spatial_min, 12 from the largest tree (c_spatial_bounds_max)
	struct waiting
	{
		__m128 place; // centre and radius
		const ISpatial_NODE* node;
		u32 mask; // planes that cut its box
	} stack[96];
	u32 size = 0;
	stack[size++] = {_mm_setr_ps(center.x, center.y, center.z, bounds), root, root_mask};

	// Objects on their way from memory: each one is asked for when its node is reached, and tested when as many others
	// have been asked for after it. First in, first out, so their order stays
	struct
	{
		const ISpatialShared* object;
		u32 mask;
	} coming[16];
	const u32 places = sizeof(coming) / sizeof(coming[0]);
	u32 asked = 0, tested = 0;
	const auto test_next = [&]
	{
		const auto& next = coming[tested++ % places];
		const ISpatial* const S = next.object->get();
		if ((S->spatial.type & types) && !planes.outside(S->spatial.sphere, next.mask))
			found(*next.object);
	};

	while (size)
	{
		--size;
		const __m128 place = stack[size].place;
		const ISpatial_NODE* const node = stack[size].node;
		const u32 mask = stack[size].mask;

		const u32 count = u32(node->items.size());
		const ISpatialShared* const items = count ? &node->items.front() : nullptr;
		for (u32 i = 0; i < count; ++i)
		{
			const ISpatial* const S = items[i].get();
			if (!S)
				continue;
			_mm_prefetch((const char*)&S->spatial.type, _MM_HINT_T0);
			_mm_prefetch((const char*)&S->spatial.sphere, _MM_HINT_T0);
			if (asked - tested == places)
				test_next();
			coming[asked++ % places] = {items + i, mask};
		}

		u32 there = 0;
		for (u32 octant = 0; octant < 8; ++octant)
			there |= u32(node->children[octant] != nullptr) << octant;
		if (!there)
			continue;

		u32 masks[8];
		there &= planes.children(place, mask, masks);
		const __m128 half = _mm_mul_ps(_mm_shuffle_ps(place, place, _MM_SHUFFLE(3, 3, 3, 3)), _mm_set1_ps(0.5f));
		// From the last to the first, so that the first is on top
		for (int octant = 7; octant >= 0; --octant)
		{
			if (!(there & (1u << octant)))
				continue;
			const ISpatial_NODE* const child = node->children[octant];
			_mm_prefetch((const char*)child, _MM_HINT_T0);
			_mm_prefetch((const char*)child + 64, _MM_HINT_T0);
			stack[size++] = {_mm_add_ps(place, _mm_mul_ps(_mm_load_ps(child_offset[octant]), half)), child, masks[octant]};
		}
	}
	while (tested != asked)
		test_next();
}
}

// fast_frustum 0
extern Fvector c_spatial_offset[8];

class _MM_ALIGN16 spatial_frustum_walker
{
public:
	u32 mask;
	CFrustum* F;
	ISpatial_DB* space;
	Fbox BB;

public:
	spatial_frustum_walker(ISpatial_DB* _space, u32 _mask, const CFrustum* _F)
	{
		mask = _mask;
		F = (CFrustum*)_F;
		space = _space;
	}

	void walk(xr_vector<ISpatialShared>& R, ISpatial_NODE* N, Fvector& n_C, float n_R, u32 fmask)
	{
		// box
		float n_vR = 2 * n_R;
		BB.set(n_C.x - n_vR, n_C.y - n_vR, n_C.z - n_vR, n_C.x + n_vR, n_C.y + n_vR, n_C.z + n_vR);

		if (fcvNone == F->testAABB(BB.data(), fmask))
			return;

		// test items
		for (const ISpatialShared& S : N->items)
		{
			if (!S.get()) continue;
			if (0 == (S->spatial.type & mask))
				continue;

			Fvector& sC = S->spatial.sphere.P;
			float sR = S->spatial.sphere.R;
			u32 tmask = fmask;

			if (fcvNone == F->testSphere(sC, sR, tmask))
				continue;

			R.push_back(S);
		}

		// recurse
		float c_R = n_R / 2;
		for (u32 octant = 0; octant < 8; octant++)
		{
			if (0 == N->children[octant])
				continue;

			Fvector c_C;
			c_C.mad(n_C, c_spatial_offset[octant], c_R);
			walk(R, N->children[octant], c_C, c_R, fmask);
		}
	}
};

void ISpatial_DB::q_frustum(xr_vector<ISpatialShared>& R, u32 _o, u32 _mask, const CFrustum& _frustum)
{
	PROF_EVENT("ISpatial_DB::q_frustum", PROF_CAT(Visibility));
	xrSRWLockGuard guard(&db_lock, true);
	if (!m_root)
		return;

	R.clear();
	if (!g_fast_frustum)
	{
		spatial_frustum_walker W(this, _mask, &_frustum);
		W.walk(R, m_root, m_center, m_bounds, _frustum.getMask());
		return;
	}
	walk(m_root, m_center, m_bounds, _mask, _frustum, [&R](const ISpatialShared& S) { R.push_back(S); });
}

void ISpatial_DB::q_frustum_objects(xr_vector<CObject*>& R, u32 _mask, const CFrustum& _frustum)
{
	R.clear();
	if (!g_fast_frustum)
	{
		xr_vector<ISpatialShared> list;
		q_frustum(list, 0, _mask, _frustum);
		for (const ISpatialShared& S : list)
			if (CObject* object = S->dcast_CObject())
				R.push_back(object);
		return;
	}

	PROF_EVENT("ISpatial_DB::q_frustum", PROF_CAT(Visibility));
	xrSRWLockGuard guard(&db_lock, true);
	if (!m_root)
		return;

	walk(m_root, m_center, m_bounds, _mask, _frustum, [&R](const ISpatialShared& S)
	{
		if (CObject* object = S->dcast_CObject())
			R.push_back(object);
	});
}
