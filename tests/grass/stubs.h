#pragma once
// Stand-ins for the engine types used by DetailInstances.h.
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using u32 = uint32_t; using u16 = uint16_t; using s16 = int16_t; using u8 = uint8_t; using s32 = int32_t; using u64 = uint64_t;
#define IC inline
#define flt_max FLT_MAX
inline int iFloor(float x) { return int(floorf(x)); }
template <class T> T _min(T a, T b) { return a < b ? a : b; }
template <class T> T _max(T a, T b) { return a > b ? a : b; }
template <class T> struct xr_vector : std::vector<T>
{
	using std::vector<T>::vector;
	u32 size() const { return u32(std::vector<T>::size()); }
	void clear_not_free() { this->erase(this->begin(), this->end()); }
};
struct Fvector
{
	float x, y, z;
	Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	Fvector& min(const Fvector& v) { x = _min(x, v.x); y = _min(y, v.y); z = _min(z, v.z); return *this; }
	Fvector& max(const Fvector& v) { x = _max(x, v.x); y = _max(y, v.y); z = _max(z, v.z); return *this; }
	float distance_to_xz_sqr(const Fvector& v) const { return (x - v.x) * (x - v.x) + (z - v.z) * (z - v.z); }
	float distance_to_sqr(const Fvector& v) const { return (x - v.x) * (x - v.x) + (y - v.y) * (y - v.y) + (z - v.z) * (z - v.z); }
};
struct Fvector4 { float x, y, z, w; };
