#include "stdafx.h"
#include "rt_lzo1x.h"
#ifdef _WIN32
#define EXPORT extern "C" __declspec(dllexport)
#else
#define EXPORT extern "C"
#endif

// All return the bytes written, 0 on failure. compress needs size + size / 16 + 67 bytes of room.
EXPORT size_t cook_compress(void* to, const void* from, size_t size)
{
	void* memory = malloc(LZO1X_999_MEM_COMPRESS);
	if (!memory)
		return 0;
	lzo_uint out = 0;
	const int r = lzo1x_999_compress((const lzo_bytep)from, size, (lzo_bytep)to, &out, memory);
	free(memory);
	return r == LZO_E_OK ? out : 0;
}

EXPORT size_t cook_decompress(void* to, size_t to_size, const void* from, size_t from_size)
{
	lzo_uint out = to_size;
	return lzo1x_decompress_safe((const lzo_bytep)from, from_size, (lzo_bytep)to, &out, nullptr) == LZO_E_OK ? out : 0;
}
