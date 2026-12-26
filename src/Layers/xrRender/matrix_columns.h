#pragma once
#include <xmmintrin.h>

// Fmatrix::mul and mul_43 four numbers at a time: the same products added in the same order, so the same result to the
// bit. No engine headers: tests/fast_constants builds this file on its own.
namespace matrix_columns
{
	// to = a * b, all 4x4 floats, row after row; to must not be a or b
	inline void mul(float* to, const float* a, const float* b)
	{
		const __m128 a0 = _mm_loadu_ps(a), a1 = _mm_loadu_ps(a + 4), a2 = _mm_loadu_ps(a + 8), a3 = _mm_loadu_ps(a + 12);
		for (int row = 0; row < 16; row += 4)
		{
			__m128 sum = _mm_mul_ps(a0, _mm_set1_ps(b[row]));
			sum = _mm_add_ps(sum, _mm_mul_ps(a1, _mm_set1_ps(b[row + 1])));
			sum = _mm_add_ps(sum, _mm_mul_ps(a2, _mm_set1_ps(b[row + 2])));
			sum = _mm_add_ps(sum, _mm_mul_ps(a3, _mm_set1_ps(b[row + 3])));
			_mm_storeu_ps(to + row, sum);
		}
	}

	// Without projection: the fourth column of the result is 0, 0, 0, 1
	inline void mul_43(float* to, const float* a, const float* b)
	{
		const __m128 a0 = _mm_loadu_ps(a), a1 = _mm_loadu_ps(a + 4), a2 = _mm_loadu_ps(a + 8), a3 = _mm_loadu_ps(a + 12);
		for (int row = 0; row < 16; row += 4)
		{
			__m128 sum = _mm_mul_ps(a0, _mm_set1_ps(b[row]));
			sum = _mm_add_ps(sum, _mm_mul_ps(a1, _mm_set1_ps(b[row + 1])));
			sum = _mm_add_ps(sum, _mm_mul_ps(a2, _mm_set1_ps(b[row + 2])));
			if (row == 12)
				sum = _mm_add_ps(sum, a3);
			_mm_storeu_ps(to + row, sum);
			to[row + 3] = row == 12 ? 1.f : 0.f;
		}
	}
}
