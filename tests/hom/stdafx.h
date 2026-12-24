// Stand-ins for the engine headers that occRasterizer.cpp needs
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>

typedef uint32_t u32;
typedef int32_t s32;
typedef int16_t s16;
typedef int BOOL;
typedef void* LPVOID;
typedef u32* LPDWORD;
#define TRUE 1
#define FALSE 0
#define IC inline
#define __stdcall
#ifndef NULL
#define NULL 0
#endif

struct Fvector { float x, y, z; };
struct Fplane { Fvector n; float d; };

inline int iFloor(float x) { return int(std::floor(x)); }
inline int iCeil(float x) { return int(std::ceil(x)); }
template <class T> inline void clamp(T& value, const T& low, const T& high)
{
	if (value < low) value = low;
	else if (value > high) value = high;
}
template <class T> inline T _max(T a, T b) { return a > b ? a : b; }

struct xrMemory
{
	void mem_fill32(void* dest, u32 value, u32 count)
	{
		u32* p = (u32*)dest;
		for (u32 i = 0; i < count; ++i) p[i] = value;
	}
};
extern xrMemory Memory;
