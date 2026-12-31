#include "stdafx.h"
#pragma hdrstop
#pragma warning(push)
#pragma warning(disable:4995)
#include <xmmintrin.h>
#pragma warning(pop)

#include "rsg_junction.h"
#include "sse_intersect.h"

using namespace CDB;
using namespace Opcode;

class _MM_ALIGN16 cform_ray_collider
{
public:
	COLLIDER* dest;
	TRI* tris;
	Fvector* verts;

	ray_t ray;
	float rRange;
	float rRange2;

	bool bSSE = false;
	bool bCull = false;
	bool bFirst = false;
	bool bNearest = false;

	cform_ray_collider(bool SSE, bool Cull, bool First, bool Nearest)
		:bSSE(SSE), bCull(Cull), bFirst(First), bNearest(Nearest) {}

	IC void _init(COLLIDER* CL, Fvector* V, TRI* T, const Fvector& C, const Fvector& D, float R)
	{
		dest = CL;
		tris = T;
		verts = V;
		ray.pos.set(C);
		ray.inv_dir.set(1.f, 1.f, 1.f).div(D);
		ray.fwd_dir.set(D);
		ray.pos.pad = ray.inv_dir.pad = ray.fwd_dir.pad = 0; // not used, but a denormal left there made every box slower
		rRange = R;
		rRange2 = R * R;
		if (!bSSE)
		{
			// for FPU - zero out inf
			if (_abs(D.x) > flt_eps)
			{
			}
			else ray.inv_dir.x = 0;
			if (_abs(D.y) > flt_eps)
			{
			}
			else ray.inv_dir.y = 0;
			if (_abs(D.z) > flt_eps)
			{
			}
			else ray.inv_dir.z = 0;
		}
	}

	// fpu
	ICF BOOL _box_fpu(const Fvector& bCenter, const Fvector& bExtents, Fvector& coord)
	{
		Fbox BB;
		BB.min.sub(bCenter, bExtents);
		BB.max.add(bCenter, bExtents);
		return isect_fpu(BB.min, BB.max, ray, coord);
	}

	// sse
	ICF BOOL _box_sse(const Fvector& bCenter, const Fvector& bExtents, float& dist)
	{
		aabb_t box;
		/*
			box.min.sub (bCenter,bExtents);	box.min.pad = 0;
			box.max.add	(bCenter,bExtents); box.max.pad = 0;
		*/
		__m128 CN = _mm_unpacklo_ps(_mm_load_ss((float*)&bCenter.x), _mm_load_ss((float*)&bCenter.y));
		CN = _mm_movelh_ps(CN, _mm_load_ss((float*)&bCenter.z));
		__m128 EX = _mm_unpacklo_ps(_mm_load_ss((float*)&bExtents.x), _mm_load_ss((float*)&bExtents.y));
		EX = _mm_movelh_ps(EX, _mm_load_ss((float*)&bExtents.z));

		_mm_store_ps((float*)&box.min, _mm_sub_ps(CN, EX));
		_mm_store_ps((float*)&box.max, _mm_add_ps(CN, EX));

		return isect_sse(box, ray, dist);
	}

	IC bool _tri(u32* p, float& u, float& v, float& range)
	{
		Fvector edge1, edge2, tvec, pvec, qvec;
		float det, inv_det;

		// find vectors for two edges sharing vert0
		Fvector& p0 = verts[p[0]];
		Fvector& p1 = verts[p[1]];
		Fvector& p2 = verts[p[2]];
		edge1.sub(p1, p0);
		edge2.sub(p2, p0);
		// begin calculating determinant - also used to calculate U parameter
		// if determinant is near zero, ray lies in plane of triangle
		pvec.crossproduct(ray.fwd_dir, edge2);
		det = edge1.dotproduct(pvec);
		if (bCull)
		{
			if (det < EPS) return false;
			tvec.sub(ray.pos, p0); // calculate distance from vert0 to ray origin
			u = tvec.dotproduct(pvec); // calculate U parameter and test bounds
			if (u < 0.f || u > det) return false;
			qvec.crossproduct(tvec, edge1); // prepare to test V parameter
			v = ray.fwd_dir.dotproduct(qvec); // calculate V parameter and test bounds
			if (v < 0.f || u + v > det) return false;
			range = edge2.dotproduct(qvec); // calculate t, scale parameters, ray intersects triangle
			inv_det = 1.0f / det;
			range *= inv_det;
			u *= inv_det;
			v *= inv_det;
		}
		else
		{
			if (det > -EPS && det < EPS) return false;
			inv_det = 1.0f / det;
			tvec.sub(ray.pos, p0); // calculate distance from vert0 to ray origin
			u = tvec.dotproduct(pvec) * inv_det; // calculate U parameter and test bounds
			if (u < 0.0f || u > 1.0f) return false;
			qvec.crossproduct(tvec, edge1); // prepare to test V parameter
			v = ray.fwd_dir.dotproduct(qvec) * inv_det; // calculate V parameter and test bounds
			if (v < 0.0f || u + v > 1.0f) return false;
			range = edge2.dotproduct(qvec) * inv_det; // calculate t, ray intersects triangle
		}
		return true;
	}

	void _prim(DWORD prim)
	{
		float u, v, r;
		if (!_tri(tris[prim].verts, u, v, r)) return;
		if (r <= 0 || r > rRange) return;

		if (bNearest)
		{
			if (dest->r_count())
			{
				RESULT& R = *dest->r_begin();
				if (r < R.range)
				{
					R.id = prim;
					R.range = r;
					R.u = u;
					R.v = v;
					R.verts[0] = verts[tris[prim].verts[0]];
					R.verts[1] = verts[tris[prim].verts[1]];
					R.verts[2] = verts[tris[prim].verts[2]];
					R.dummy = tris[prim].dummy;
					rRange = r;
					rRange2 = r * r;
				}
			}
			else
			{
				RESULT& R = dest->r_add();
				R.id = prim;
				R.range = r;
				R.u = u;
				R.v = v;
				R.verts[0] = verts[tris[prim].verts[0]];
				R.verts[1] = verts[tris[prim].verts[1]];
				R.verts[2] = verts[tris[prim].verts[2]];
				R.dummy = tris[prim].dummy;
				rRange = r;
				rRange2 = r * r;
			}
		}
		else
		{
			RESULT& R = dest->r_add();
			R.id = prim;
			R.range = r;
			R.u = u;
			R.v = v;
			R.verts[0] = verts[tris[prim].verts[0]];
			R.verts[1] = verts[tris[prim].verts[1]];
			R.verts[2] = verts[tris[prim].verts[2]];
			R.dummy = tris[prim].dummy;
		}
	}

	// The boxes of two nodes at once: _box_sse for each of them, bit 0 and bit 1. The minimum and the maximum over the
	// axes are the same in any order
	ICF u32 _two_boxes(const AABBNoLeafNode* a, const AABBNoLeafNode* b, float (&dist)[4]) const
	{
		const __m128 pos = loadps(&ray.pos), inv_dir = loadps(&ray.inv_dir);
		__m128 a_far, a_near, b_far, b_near;
		_slabs(&a->mAABB.mCenter.x, pos, inv_dir, a_far, a_near);
		_slabs(&b->mAABB.mCenter.x, pos, inv_dir, b_far, b_near);

		const __m128 far_xy = _mm_unpacklo_ps(a_far, b_far), near_xy = _mm_unpacklo_ps(a_near, b_near);
		const __m128 far_all = minps(minps(far_xy, muxhps(far_xy, far_xy)), _mm_unpackhi_ps(a_far, b_far));
		const __m128 near_all = maxps(maxps(near_xy, muxhps(near_xy, near_xy)), _mm_unpackhi_ps(a_near, b_near));
		_mm_storeu_ps(dist, near_all);
		return u32(_mm_movemask_ps(_mm_and_ps(_mm_cmpge_ps(far_all, _mm_setzero_ps()), _mm_cmpge_ps(far_all, near_all)))) & 3;
	}

	// Where the ray leaves and enters the three pairs of planes of a box: isect_sse up to its horizontal part.
	// box: centre, half size
	static ICF void _slabs(const float* box, __m128 pos, __m128 inv_dir, __m128& t_far, __m128& t_near)
	{
		const __m128 center = _mm_loadu_ps(box);
		const __m128 half = _mm_loadu_ps(box + 2);
		const __m128 extents = _mm_shuffle_ps(half, half, _MM_SHUFFLE(3, 3, 2, 1));
		const __m128 l1 = mulps(subps(subps(center, extents), pos), inv_dir);
		const __m128 l2 = mulps(subps(_mm_add_ps(center, extents), pos), inv_dir);
		const __m128 plus_inf = loadps(ps_cst_plus_inf), minus_inf = loadps(ps_cst_minus_inf);
		t_far = maxps(minps(l1, plus_inf), minps(l2, plus_inf));
		t_near = minps(maxps(l1, minus_inf), maxps(l2, minus_inf));
	}

	// A node whose own box is hit: its triangles, and the children whose boxes are hit, in the order of _stab. The box
	// of the second child does not depend on the first one, only the range may be shorter afterwards
	void _stab_sse(const AABBNoLeafNode* node)
	{
		for (;;)
		{
			const bool leaf = !!node->HasLeaf(), leaf2 = !!node->HasLeaf2();
			const AABBNoLeafNode* const pos = leaf ? nullptr : node->GetPos();
			const AABBNoLeafNode* const neg = leaf2 ? nullptr : node->GetNeg();
			float dist[4];
			const u32 hit = (leaf && leaf2) ? 0 : _two_boxes(leaf ? neg : pos, leaf2 ? pos : neg, dist);

			// 1st child
			if (leaf) _prim(node->GetPrimitive());
			else if ((hit & 1) && !(dist[0] > rRange)) _stab_sse(pos);

			// Early exit for "only first"
			if (bFirst && dest->r_count()) return;

			// 2nd child
			if (leaf2)
			{
				_prim(node->GetPrimitive2());
				return;
			}
			if (!(hit & 2) || (dist[1] > rRange)) return;
			node = neg;
		}
	}

	void _stab(const AABBNoLeafNode* node)
	{
		// Actual ray/aabb test
		if (bSSE)
		{
			float d;
			if (!_box_sse((Fvector&)node->mAABB.mCenter, (Fvector&)node->mAABB.mExtents, d)) return;
			if (d > rRange) return;
			_stab_sse(node);
			return;
		}

		// use FPU
		Fvector P;
		if (!_box_fpu((Fvector&)node->mAABB.mCenter, (Fvector&)node->mAABB.mExtents, P)) return;
		if (P.distance_to_sqr(ray.pos) > rRange2) return;

		// 1st chield
		if (node->HasLeaf()) _prim(node->GetPrimitive());
		else _stab(node->GetPos());

		// Early exit for "only first"
		if (bFirst && dest->r_count()) return;

		// 2nd chield
		if (node->HasLeaf2()) _prim(node->GetPrimitive2());
		else _stab(node->GetNeg());
	}

	// ray_query_sight: every hit up to the nearest triangle that is opaque. Such a hit shortens the ray, and the
	// nearer child goes first, so that it is found early
	tri_opaque* opaque = nullptr;

	void _sight_prim(DWORD prim)
	{
		float u, v, r;
		if (!_tri(tris[prim].verts, u, v, r)) return;
		if (r <= 0 || r > rRange) return;

		RESULT& R = dest->r_add();
		R.id = prim;
		R.range = r;
		R.u = u;
		R.v = v;
		R.verts[0] = verts[tris[prim].verts[0]];
		R.verts[1] = verts[tris[prim].verts[1]];
		R.verts[2] = verts[tris[prim].verts[2]];
		R.dummy = tris[prim].dummy;
		if (opaque(tris[prim])) rRange = r;
	}

	ICF bool _sight_box(const AABBNoLeafNode* node, float& d)
	{
		return _box_sse((Fvector&)node->mAABB.mCenter, (Fvector&)node->mAABB.mExtents, d) && !(d > rRange);
	}

	// The node's own box is already known to be hit
	void _sight(const AABBNoLeafNode* node)
	{
		const bool leaf = !!node->HasLeaf(), leaf2 = !!node->HasLeaf2();
		const AABBNoLeafNode* first = leaf ? nullptr : node->GetPos();
		const AABBNoLeafNode* second = leaf2 ? nullptr : node->GetNeg();
		float dist[4];
		const u32 hit = (leaf && leaf2) ? 0 : _two_boxes(leaf ? second : first, leaf2 ? first : second, dist);
		float first_d = dist[0], second_d = dist[1];

		if (leaf) _sight_prim(node->GetPrimitive());
		else if (!(hit & 1) || (first_d > rRange)) first = nullptr;

		if (leaf2) _sight_prim(node->GetPrimitive2());
		else if (!(hit & 2) || (second_d > rRange)) second = nullptr;

		if (first && second && (second_d < first_d))
		{
			std::swap(first, second);
			std::swap(first_d, second_d);
		}
		// The ray may have become shorter since the boxes were tested
		if (first && !(first_d > rRange)) _sight(first);
		if (second && !(second_d > rRange)) _sight(second);
	}
};

void COLLIDER::ray_query_sight(const MODEL* m_def, const Fvector& r_start, const Fvector& r_dir, float r_range,
                               tri_opaque* opaque)
{
	PROF_EVENT("COLLIDER::ray_query_sight", PROF_CAT(Physics));
	r_clear();
	if (!m_def)
		return;

	if (!_finite(r_start.x) || !_finite(r_start.y) || !_finite(r_start.z))
		return;

	const_cast<MODEL*>(m_def)->syncronize();


	cform_ray_collider RC(true, !!(ray_mode & OPT_CULL), false, false);
	RC._init(this, m_def->verts, m_def->tris, r_start, r_dir, r_range);
	RC.opaque = opaque;

	m_def->visit_roots(*this, [&](const AABBNoLeafNode* root)
	{
		float d;
		if (RC._sight_box(root, d)) RC._sight(root);
		return true;
	});
	if (m_def->is_world())
		m_def->ray_beyond(*this, r_start, r_dir, r_range, false, false);
}

void COLLIDER::ray_query(const MODEL* m_def, const Fvector& r_start, const Fvector& r_dir, float r_range)
{
	PROF_EVENT("COLLIDER::ray_query", PROF_CAT(Physics));
	if (!m_def)
		return;

    if (!_finite(r_start.x) || !_finite(r_start.y) || !_finite(r_start.z))
    {
        VERIFY("![COLLIDER::ray_query] r_start has NaN members, abort ray_query");
        return;
    }

	const_cast<MODEL*>(m_def)->syncronize();

	// Get nodes
	r_clear();

	// SSE
	// Binary dispatcher
	const bool OptCull    = ray_mode & OPT_CULL;
	const bool OptFirst   = ray_mode & OPT_ONLYFIRST;
	const bool OptNearest = ray_mode & OPT_ONLYNEAREST;

	cform_ray_collider RC(CPU::ID.feature && _CPU_FEATURE_SSE, !!(ray_mode&OPT_CULL), !!(ray_mode&OPT_ONLYFIRST), !!(ray_mode&OPT_ONLYNEAREST));
	RC._init(this, m_def->verts, m_def->tris, r_start, r_dir, r_range);
	m_def->visit_roots(*this, [&](const AABBNoLeafNode* root)
	{
		RC._stab(root);
		return !OptFirst || !r_count();
	});
	if (m_def->is_world())
		m_def->ray_beyond(*this, r_start, r_dir, r_range, OptFirst, OptNearest);
}
