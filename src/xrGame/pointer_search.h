#pragma once
// The place of the first pointer in a row that equals what, or count. The same answer as std::find, sixteen at a time.
// Engine-free: tests/near_texts.
#include <cstddef>
#include <emmintrin.h>

inline size_t pointer_search(const void* const* first, size_t count, const void* what)
{
	size_t i = 0;
	const __m128i wanted = _mm_set1_epi32(int(reinterpret_cast<size_t>(what)));
	// The lower halves of four pointers next to each other: they differ almost always if the pointers do
	const auto lower = [&](size_t at)
	{
		const __m128 a = _mm_loadu_ps(reinterpret_cast<const float*>(first + at));
		const __m128 b = _mm_loadu_ps(reinterpret_cast<const float*>(first + at + 2));
		return _mm_cmpeq_epi32(_mm_castps_si128(_mm_shuffle_ps(a, b, _MM_SHUFFLE(2, 0, 2, 0))), wanted);
	};
	for (; i + 16 <= count; i += 16)
	{
		const __m128i any = _mm_or_si128(_mm_or_si128(lower(i), lower(i + 4)), _mm_or_si128(lower(i + 8), lower(i + 12)));
		if (_mm_movemask_epi8(any))
			for (size_t j = i; j < i + 16; ++j)
				if (first[j] == what)
					return j;
	}
	for (; i < count; ++i)
		if (first[i] == what)
			break;
	return i;
}
