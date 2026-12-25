#include "StdAfx.h"
#include "ISpatial.h"

#include "sse_intersect.h"
#include "ray_four_spheres.h"

extern Fvector c_spatial_offset[8];

// The loose boxes of a node's eight children against one ray. A child's centre is half of the node's radius R away from
// the node's in every direction, and its box reaches R from there: along each axis there are only two pairs of planes,
// -3/2 R and 1/2 R for the lower children, -1/2 R and 3/2 R for the upper ones. All of these are multiples of 4 m below
// 4096 m (initialize: centre 0, radius 1024 m; whole numbers far below 2^24 for the larger trees too), so the sums are exact and the answers those of _box_sse for each child
struct children_boxes
{
	__m128 pos[3], inv_dir[3];

	children_boxes(const ray_t& ray)
	{
		for (int a = 0; a < 3; ++a)
		{
			pos[a] = _mm_set1_ps(ray.pos[a]);
			inv_dir[a] = _mm_set1_ps(ray.inv_dir[a]);
		}
	}

	// Lower, lower, upper, upper
	static ICF void axis(__m128 center, __m128 planes, __m128 pos, __m128 inv_dir, __m128& t_near, __m128& t_far)
	{
		const __m128 t = _mm_mul_ps(_mm_sub_ps(_mm_add_ps(center, planes), pos), inv_dir);
		// The order of the operands filters the NaN of 0 * inf, see isect_sse
		t_far = _mm_min_ps(t, _mm_loadu_ps(ps_cst_plus_inf));
		t_near = _mm_max_ps(t, _mm_loadu_ps(ps_cst_minus_inf));
		t_far = _mm_max_ps(t_far, _mm_shuffle_ps(t_far, t_far, _MM_SHUFFLE(2, 3, 0, 1)));
		t_near = _mm_min_ps(t_near, _mm_shuffle_ps(t_near, t_near, _MM_SHUFFLE(2, 3, 0, 1)));
	}

	// A bit for every child whose box the ray enters before range, and the distances. node: centre and radius
	ICF u32 hit(__m128 node, float range, __m128 (&dist)[2]) const
	{
		const __m128 planes = _mm_mul_ps(_mm_shuffle_ps(node, node, _MM_SHUFFLE(3, 3, 3, 3)), _mm_setr_ps(-1.5f, 0.5f, -0.5f, 1.5f));
		__m128 near_x, near_y, near_z, far_x, far_y, far_z;
		axis(_mm_shuffle_ps(node, node, _MM_SHUFFLE(0, 0, 0, 0)), planes, pos[0], inv_dir[0], near_x, far_x);
		axis(_mm_shuffle_ps(node, node, _MM_SHUFFLE(1, 1, 1, 1)), planes, pos[1], inv_dir[1], near_y, far_y);
		axis(_mm_shuffle_ps(node, node, _MM_SHUFFLE(2, 2, 2, 2)), planes, pos[2], inv_dir[2], near_z, far_z);

		// Bit 0 of the octant is x, bit 1 is y, bit 2 is z
		const __m128 near_xy = _mm_max_ps(_mm_shuffle_ps(near_x, near_x, _MM_SHUFFLE(2, 0, 2, 0)), near_y);
		const __m128 far_xy = _mm_min_ps(_mm_shuffle_ps(far_x, far_x, _MM_SHUFFLE(2, 0, 2, 0)), far_y);
		const __m128 far_0 = _mm_min_ps(far_xy, _mm_shuffle_ps(far_z, far_z, _MM_SHUFFLE(0, 0, 0, 0)));
		const __m128 far_1 = _mm_min_ps(far_xy, _mm_shuffle_ps(far_z, far_z, _MM_SHUFFLE(2, 2, 2, 2)));
		dist[0] = _mm_max_ps(near_xy, _mm_shuffle_ps(near_z, near_z, _MM_SHUFFLE(0, 0, 0, 0)));
		dist[1] = _mm_max_ps(near_xy, _mm_shuffle_ps(near_z, near_z, _MM_SHUFFLE(2, 2, 2, 2)));

		const __m128 zero = _mm_setzero_ps(), limit = _mm_set1_ps(range);
		const __m128 hit_0 = _mm_and_ps(_mm_and_ps(_mm_cmpge_ps(far_0, zero), _mm_cmpge_ps(far_0, dist[0])), _mm_cmpngt_ps(dist[0], limit));
		const __m128 hit_1 = _mm_and_ps(_mm_and_ps(_mm_cmpge_ps(far_1, zero), _mm_cmpge_ps(far_1, dist[1])), _mm_cmpngt_ps(dist[1], limit));
		return u32(_mm_movemask_ps(hit_0)) | (u32(_mm_movemask_ps(hit_1)) << 4);
	}
};

// c_spatial_offset; the fourth halves the radius
static const float _MM_ALIGN16 child_offset[8][4] = {
	{-1, -1, -1, -1}, {1, -1, -1, -1}, {-1, 1, -1, -1}, {1, 1, -1, -1}, {-1, -1, 1, -1}, {1, -1, 1, -1}, {-1, 1, 1, -1}, {1, 1, 1, -1}};

// Fsphere::intersect with some room for rounding, see ray_four_spheres
ICF __m128 radius_squared(__m128 radius)
{
	return _mm_add_ps(_mm_mul_ps(radius, _mm_mul_ps(radius, _mm_set1_ps(1.0001f))), _mm_set1_ps(0.0001f));
}

void ISpatial_DB::q_ray(xr_vector<ISpatialShared>& R, u32 _o, u32 _mask_and, const Fvector&	_start,  const Fvector&	_dir, float _range)
{
	PROF_EVENT("ISpatial_DB::q_ray", PROF_CAT(Scene));

	ray_t ray;
	ray.pos.set(_start);
	ray.inv_dir.set(1.f, 1.f, 1.f).div(_dir);
	ray.fwd_dir.set(_dir);
	const bool first = !!(_o & O_ONLYFIRST), nearest = !!(_o & O_ONLYNEAREST);
	float range = _range;

	// Nodes whose box is hit, the next one on top: a node's own objects, then its children in their order, as a
	// recursion would take them. Every level leaves at most 7 waiting nodes, and there are 8 levels from 1024 m down
	// to c_spatial_min, 12 from the largest tree (c_spatial_bounds_max)
	struct waiting
	{
		__m128 place; // centre and radius
		const ISpatial_NODE* node;
		float dist;
	} stack[96];
	u32 size = 0;
	const children_boxes boxes(ray);

	// Objects of the right type, in that order, whose spheres have not been tested yet
	const ISpatialShared* some[64 + 3];
	u32 some_count = 0;

	// Four spheres at a time; what they do not rule out gets the full test. False: enough found
	auto test_some = [&]() -> bool
	{
		const u32 count = some_count;
		some_count = 0;
		if (!count)
			return true;
		some[count] = some[count + 1] = some[count + 2] = some[count - 1];
		const __m128 sx = _mm_set1_ps(ray.pos.x), sy = _mm_set1_ps(ray.pos.y), sz = _mm_set1_ps(ray.pos.z);
		const __m128 dx = _mm_set1_ps(ray.fwd_dir.x), dy = _mm_set1_ps(ray.fwd_dir.y), dz = _mm_set1_ps(ray.fwd_dir.z);
		for (u32 i = 0; i < count; i += 4)
		{
			// Copies: the owners may be moving the objects
			static_assert(sizeof(Fsphere) == 16, "centre and radius");
			_MM_ALIGN16 Fsphere spheres[4];
			__m128 px = _mm_loadu_ps(&(*some[i])->spatial.sphere.P.x), py = _mm_loadu_ps(&(*some[i + 1])->spatial.sphere.P.x);
			__m128 pz = _mm_loadu_ps(&(*some[i + 2])->spatial.sphere.P.x), radius = _mm_loadu_ps(&(*some[i + 3])->spatial.sphere.P.x);
			_mm_store_ps(&spheres[0].P.x, px);
			_mm_store_ps(&spheres[1].P.x, py);
			_mm_store_ps(&spheres[2].P.x, pz);
			_mm_store_ps(&spheres[3].P.x, radius);
			_MM_TRANSPOSE4_PS(px, py, pz, radius);
			u32 left = ray_four_spheres(_mm_sub_ps(sx, px), _mm_sub_ps(sy, py), _mm_sub_ps(sz, pz), dx, dy, dz, _mm_set1_ps(range), radius_squared(radius));
			for (; left; left &= left - 1)
			{
				const u32 lane = lowest_bit(left);
				if (i + lane >= count)
					break;

				int quantity;
				float afT[2];
				const Fsphere::ERP_Result result = spheres[lane].intersect(ray.pos, ray.fwd_dir, range, quantity, afT);
				if (!(result == Fsphere::rpOriginInside || ((result == Fsphere::rpOriginOutside) && (afT[0] < range))))
					continue;

				if (nearest)
					range = (result == Fsphere::rpOriginOutside) || (afT[0] < range) ? afT[0] : range;
				R.push_back(*some[i + lane]);
				if (first)
					return false;
			}
		}
		return true;
	};

	xrSRWLockGuard guard(&db_lock, true);
	if (!m_root)
		return;

	R.clear();

	float d;
	if (!_box_sse(ray, m_center, m_bounds, d))
		return;
	stack[size++] = {_mm_setr_ps(m_center.x, m_center.y, m_center.z, m_bounds), m_root, d};

	while (size)
	{
		--size;
		if (stack[size].dist > range) // of the root, or an object found since then has shortened it
			continue;
		const __m128 place = stack[size].place;
		const ISpatial_NODE* const node = stack[size].node;

		for (const ISpatialShared& S : node->items)
		{
			if (some_count == 64 && !test_some())
				return;
			some[some_count] = &S;
			some_count += S.get() && (_mask_and == (S->spatial.type & _mask_and));
		}
		// The next boxes depend on what was found only with these two
		if ((first || nearest) && !test_some())
			return;

		const __m128 radius = _mm_shuffle_ps(place, place, _MM_SHUFFLE(3, 3, 3, 3));
		if (_mm_cvtss_f32(radius) <= c_spatial_min) // a leaf
			continue;

		__m128 dist[2];
		const u32 hit = boxes.hit(place, range, dist);
		const __m128 half = _mm_mul_ps(radius, _mm_set1_ps(0.5f));
		// From the last to the first, so that the first is on top
		for (int octant = 7; octant >= 0; --octant)
		{
			const ISpatial_NODE* child = node->children[octant];
			if (!child || !(hit & (1u << octant)))
				continue;

			_mm_prefetch((const char*)child, _MM_HINT_T0);
			_mm_prefetch((const char*)child + 64, _MM_HINT_T0);
			waiting& next = stack[size++];
			next.place = _mm_add_ps(place, _mm_mul_ps(_mm_load_ps(child_offset[octant]), half));
			next.node = child;
			next.dist = ((const float*)dist)[octant];
		}
	}
	test_some();
}

//////////////////////////////////////////////////////////////////////////
// q_rays: every object of the tree part around the rays is tested against four rays at a time. That test only throws
// out what is clearly missed; what is left goes through the tests of q_ray itself, so the answers are the same.
//
// The rounding of Fsphere::intersect as a length: how much farther than R the ray can be, for objects up to range + R away
static const float box_slack = 0.004f;

struct four_rays
{
	float start[3][4];
	float dir[3][4];
	float range[4];
};

namespace
{
	thread_local xr_vector<four_rays> t_rays;
}

class spatial_rays_walker
{
public:
	struct place // a node and those above it
	{
		const place* parent;
		Fvector center;
		float radius;
	};

	spatial_ray_answers& R;
	const u32 (&masks)[2];
	const spatial_ray* rays;
	u32 count;
	const ISpatial* skip_all;
	Fbox around; // all rays
	u32 wanted_by_any = 0;

	spatial_rays_walker(spatial_ray_answers& _R, const u32 (&_masks)[2], const spatial_ray* _rays, u32 _count, const ISpatial* _skip_all)
		: R(_R), masks(_masks), rays(_rays), count(_count), skip_all(_skip_all)
	{
	}

	// q_ray gets to this node only if the ray hits its box and those of all nodes above
	bool reached(const place* node, const spatial_ray& r) const
	{
		ray_t ray;
		ray.pos.set(r.start);
		ray.inv_dir.set(1.f, 1.f, 1.f).div(r.dir);
		ray.fwd_dir.set(r.dir);
		for (; node; node = node->parent)
		{
			float d;
			if (!_box_sse(ray, node->center, node->radius, d) || (d > r.range))
				return false;
		}
		return true;
	}

	void test(const ISpatialShared& item, const place& node)
	{
		ISpatial* S = item.get();
		if (!S || (S == skip_all))
			return;
		const u32 type = S->spatial.type;
		const u32 what = (u32(masks[0] == (type & masks[0])) | (u32(masks[1] == (type & masks[1])) << 1)) & wanted_by_any;
		if (!what)
			return;

		// One copy: its owner may be moving it
		const Fsphere sphere = S->spatial.sphere;
		if (sphere.P.x + sphere.R < around.min.x || sphere.P.x - sphere.R > around.max.x ||
			sphere.P.y + sphere.R < around.min.y || sphere.P.y - sphere.R > around.max.y ||
			sphere.P.z + sphere.R < around.min.z || sphere.P.z - sphere.R > around.max.z)
			return;

		const __m128 px = _mm_set1_ps(sphere.P.x), py = _mm_set1_ps(sphere.P.y), pz = _mm_set1_ps(sphere.P.z), radius2 = radius_squared(_mm_set1_ps(sphere.R));
		bool kept = false;
		for (u32 b = 0; b < count; b += 4)
		{
			const four_rays& f = t_rays[b / 4];
			u32 left = ray_four_spheres(_mm_sub_ps(_mm_loadu_ps(f.start[0]), px), _mm_sub_ps(_mm_loadu_ps(f.start[1]), py), _mm_sub_ps(_mm_loadu_ps(f.start[2]), pz),
				_mm_loadu_ps(f.dir[0]), _mm_loadu_ps(f.dir[1]), _mm_loadu_ps(f.dir[2]), _mm_loadu_ps(f.range), radius2);
			for (; left; left &= left - 1)
			{
				const u32 n = b + lowest_bit(left);
				if (n >= count)
					break;
				const spatial_ray& r = rays[n];
				const u32 wanted = what & r.wants & ((S == r.skip) ? ~r.skip_for : ~0u);
				if (!wanted)
					continue;

				int quantity;
				float afT[2];
				const Fsphere::ERP_Result result = sphere.intersect(r.start, r.dir, r.range, quantity, afT);
				if (!(result == Fsphere::rpOriginInside || ((result == Fsphere::rpOriginOutside) && (afT[0] < r.range))))
					continue;

				// A ray that passes a sphere well inside the node's box passes the box too, and the boxes of the nodes
				// above reach at least 8 m farther. Only near the border, or for an object that has left its node
				// since its last Move, the boxes have to be asked
				const float reach = sphere.R + 0.01f + box_slack * (r.range + sphere.R), size = 2 * node.radius;
				if (!((_abs(sphere.P.x - node.center.x) + reach < size) && (_abs(sphere.P.y - node.center.y) + reach < size) &&
					(_abs(sphere.P.z - node.center.z) + reach < size)) && !reached(&node, r))
					continue;

				if (!kept)
				{
					R.kept.push_back(item);
					kept = true;
				}
				R.unsorted.push_back({n, wanted, S});
			}
		}
	}

	void walk(const ISpatial_NODE* N, const place& node)
	{
		const float size = 2 * node.radius;
		if (node.center.x + size < around.min.x || node.center.x - size > around.max.x ||
			node.center.y + size < around.min.y || node.center.y - size > around.max.y ||
			node.center.z + size < around.min.z || node.center.z - size > around.max.z)
			return;

		const u32 items = u32(N->items.size());
		for (u32 i = 0; i < items; ++i)
		{
			if (i + 3 < items)
				_mm_prefetch((const char*)&N->items[i + 3].get()->spatial, _MM_HINT_T0);
			test(N->items[i], node);
		}

		if (node.radius <= c_spatial_min) // a leaf
			return;

		place child;
		child.parent = &node;
		child.radius = node.radius / 2;
		for (u32 octant = 0; octant < 8; ++octant)
		{
			if (!N->children[octant])
				continue;
			child.center.mad(node.center, c_spatial_offset[octant], child.radius);
			walk(N->children[octant], child);
		}
	}
};

void ISpatial_DB::q_rays(spatial_ray_answers& R, const u32 (&masks)[2], const spatial_ray* rays, u32 count, const ISpatial* skip_all)
{
	PROF_EVENT("ISpatial_DB::q_rays", PROF_CAT(Scene));
	R.clear();
	R.first.resize(count + 1, 0);
	if (!count)
		return;

	spatial_rays_walker W(R, masks, rays, count, skip_all);
	t_rays.resize((count + 3) / 4);
	W.around.invalidate();
	float longest = 0;
	for (u32 i = 0; i < (count + 3) / 4 * 4; ++i)
	{
		const spatial_ray& r = rays[i < count ? i : count - 1];
		four_rays& f = t_rays[i / 4];
		for (u32 a = 0; a < 3; ++a)
		{
			f.start[a][i % 4] = r.start[a];
			f.dir[a][i % 4] = r.dir[a];
		}
		f.range[i % 4] = r.range;
		W.wanted_by_any |= r.wants;
		W.around.modify(r.start);
		W.around.modify(Fvector().mad(r.start, r.dir, r.range));
		longest = _max(longest, r.range);
	}
	W.around.grow(0.05f + box_slack * longest);

	{
		xrSRWLockGuard guard(&db_lock, true);
		if (!m_root)
			return;
		const spatial_rays_walker::place root = {nullptr, m_center, m_bounds};
		W.walk(m_root, root);
	}

	// By ray; the order within a ray stays
	for (const spatial_ray_answers::found& f : R.unsorted)
		++R.first[f.ray + 1];
	for (u32 i = 0; i < count; ++i)
		R.first[i + 1] += R.first[i];
	R.sorted.resize(R.unsorted.size());
	for (const spatial_ray_answers::found& f : R.unsorted)
		R.sorted[R.first[f.ray]++] = f;
	for (u32 i = count; i > 0; --i)
		R.first[i] = R.first[i - 1];
	R.first[0] = 0;
}
