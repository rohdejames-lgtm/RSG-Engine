// What the engine headers of the path search expect from the rest of the engine
#pragma once
#define NOMINMAX
#include <windows.h>
#include <vector>
#include <array>
#include <algorithm>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cfloat>
#include <limits>
#include <type_traits>
#include <iterator>
#include <functional>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64; typedef const char* LPCSTR;
#define IC inline
#define ICF __forceinline
#define VERIFY(x)
#define VERIFY2(x, y)
#define THROW(x)
#define THROW2(x, y)
#define NODEFAULT __assume(0)
#define XRCORE_API
#define DEBUG_INFO 0
#define type_max(T) (std::numeric_limits<T>::max())
#define flt_max FLT_MAX
template <class T> IC T _sqr(T a) { return a * a; }
template <class T> IC T _abs(T a) { return a < 0 ? -a : a; }
template <class T> IC T _min(T a, T b) { return a < b ? a : b; }
template <class T> IC T _max(T a, T b) { return a < b ? b : a; }
IC int iFloor(float x) { return int(floorf(x)); }
IC void Msg(LPCSTR, ...) {}
struct { template <class... A> void fatal(A...) { puts("fatal"); exit(2); } } Debug;
template <class T> T* xr_alloc(size_t n) { return (T*)malloc(n * sizeof(T)); }
template <class T> void xr_free(T*& p) { if (p) { free((void*)p); p = 0; } }
template <class T, class... A> T* xr_new(A&&... a) { return new (malloc(sizeof(T))) T(std::forward<A>(a)...); }
template <class T> void xr_delete(T*& p) { if (p) { p->~T(); xr_free(p); } }
IC void* xr_malloc(size_t n) { return malloc(n); }
#include "containers.inc"
struct Fvector
{
	float x, y, z;
	float distance_to_xz_sqr(const Fvector& v) const { return _sqr(x - v.x) + _sqr(z - v.z); }
};
struct Fbox { Fvector min, max; };
struct xrGUID { u64 g[2]; };
struct shared_str
{
	u32 id;
	bool operator==(const shared_str& o) const { return id == o.id; }
	bool operator<(const shared_str& o) const { return id < o.id; }
};
namespace hash_fixed_vertex_manager { IC u32 to_u32(shared_str const& s) { return s.id; } }
namespace CPU { IC u64 QPC() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; } }
struct { struct { struct { void Begin() {} void End() {} } AI_Path; } statistic, *Statistic = &statistic; } Device;
extern u64 g_list_steps;
#include "nodes.inc"
