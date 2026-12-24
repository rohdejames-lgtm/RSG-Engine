#pragma once
#include <xmmintrin.h>
#include <intrin.h>

// Four pairs of a ray and a sphere at a time. A lane without its bit in the answer is surely missed: no point of the
// ray up to range is within the radius of the centre. A lane with its bit needs the exact test.
//
// With k = start - centre and a direction D of about length 1, the exact tests say "hit" if (k * D)^2 - (k * k - R^2) > 0
// and the crossing lies on the ray. Their rounding is below 30 * 2^-24 * k * k = 1.8e-6 * k * k, so the slack here is
// more than five times that. radius2: the squared radius, with what the caller wants to add to it
static const float ray_four_spheres_slack = 1e-5f;

ICF u32 ray_four_spheres(__m128 kx, __m128 ky, __m128 kz, __m128 dx, __m128 dy, __m128 dz, __m128 range, __m128 radius2)
{
	const __m128 zero = _mm_setzero_ps();
	const __m128 kd = _mm_add_ps(_mm_add_ps(_mm_mul_ps(kx, dx), _mm_mul_ps(ky, dy)), _mm_mul_ps(kz, dz));
	const __m128 kk = _mm_add_ps(_mm_add_ps(_mm_mul_ps(kx, kx), _mm_mul_ps(ky, ky)), _mm_mul_ps(kz, kz));
	// How far the centre lies before the start or behind the end
	const __m128 beyond = _mm_max_ps(_mm_max_ps(kd, _mm_sub_ps(zero, _mm_add_ps(kd, range))), zero);
	const __m128 distance2 = _mm_add_ps(_mm_sub_ps(kk, _mm_mul_ps(kd, kd)), _mm_mul_ps(beyond, beyond));
	const __m128 limit = _mm_add_ps(radius2, _mm_mul_ps(kk, _mm_set1_ps(ray_four_spheres_slack)));
	return u32(_mm_movemask_ps(_mm_cmpngt_ps(distance2, limit)));
}

ICF u32 lowest_bit(u32 bits)
{
	unsigned long n = 0;
	_BitScanForward(&n, bits);
	return n;
}
