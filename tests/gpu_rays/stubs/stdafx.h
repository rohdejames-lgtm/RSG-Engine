// Stand-ins for the engine headers that xrCDB needs, so that the engine's own collision code builds with g++
#pragma once
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <atomic>
#include <xmmintrin.h>

typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef int BOOL;
#define BOOL BOOL
typedef uint32_t DWORD;
typedef void* LPVOID;
typedef void* HANDLE;
typedef const char* LPCSTR;
typedef char string_path[520];
#define TRUE 1
#define FALSE 0
#define IC inline
#define ICF inline __attribute__((always_inline))
#define __stdcall
#define __fastcall
#define _MM_ALIGN16 __attribute__((aligned(16)))
#define _fpclass fpclassify
#define __int64 long long
#define EPS 0.0000100f
#define EPS_S 0.0000001f
#define EPS_L 0.0010000f
#define flt_eps FLT_EPSILON
#define PROF_EVENT(...)
#define PROF_CAT(...)
#define VERIFY(x)
#define R_ASSERT(x) do { if (!(x)) { puts("failed: " #x); abort(); } } while (0)
#define CopyMemory memcpy
#define ZeroMemory(p, n) memset(p, 0, n)
#define _finite std::isfinite
#define _copysign copysign
#define DLL_PROCESS_ATTACH 1
#define DLL_THREAD_ATTACH 2
#define DLL_THREAD_DETACH 3
#define DLL_PROCESS_DETACH 0
#define MOVEFILE_REPLACE_EXISTING 1
inline bool MoveFileExA(const char* a, const char* b, int) { return !rename(a, b); }
inline void DeleteFileA(const char* a) { remove(a); }
template <class... T> void strconcat(int, char* d, const T*... s) { *d = 0; (strcat(d, s), ...); }
#define xr_strlen strlen
template <class... T> void Msg(const char*, T...) {}
inline u32 crc32(const void*, u32, u32) { return 0; }
template <class T> T _abs(T a) { return std::fabs(a); }
template <class T> T _min(T a, T b) { return a < b ? a : b; }
template <class T> T _max(T a, T b) { return a > b ? a : b; }
inline float _sqrt(float a) { return sqrtf(a); }
using std::sqrt;
template <class T> T _sin(T a) { return std::sin(a); }
template <class T> T _cos(T a) { return std::cos(a); }
template <class T> T Sin(T a) { return std::sin(a); }
const float flt_max = FLT_MAX, flt_min = -FLT_MAX;
template <class T> void xr_free(T*& p) { free(p); p = 0; }

template <class T> struct xr_vector : std::vector<T>
{
	using std::vector<T>::vector;
	void clear_not_free() { this->clear(); }
	void clear_and_free() { std::vector<T>().swap(*this); }
};
typedef std::string xr_string;

struct Fvector3
{
	float x, y, z;
	float& operator[](int i) const { return ((float*)this)[i]; }
	Fvector3& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	Fvector3& set(const Fvector3& a) { return set(a.x, a.y, a.z); }
	Fvector3& add(const Fvector3& a, const Fvector3& b) { return set(a.x + b.x, a.y + b.y, a.z + b.z); }
	Fvector3& sub(const Fvector3& a, const Fvector3& b) { return set(a.x - b.x, a.y - b.y, a.z - b.z); }
	Fvector3& div(const Fvector3& a) { return set(x / a.x, y / a.y, z / a.z); }
	Fvector3& mul(float s) { return set(x * s, y * s, z * s); }
	Fvector3& mad(const Fvector3& d, float m) { return set(x + d.x * m, y + d.y * m, z + d.z * m); }
	float dotproduct(const Fvector3& a) const { return x * a.x + y * a.y + z * a.z; }
	Fvector3& crossproduct(const Fvector3& a, const Fvector3& b)
	{
		return set(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
	}
	float square_magnitude() const { return dotproduct(*this); }
	float magnitude() const { return sqrtf(square_magnitude()); }
	float distance_to_sqr(const Fvector3& a) const { Fvector3 d; d.sub(a, *this); return d.square_magnitude(); }
};
typedef Fvector3 Fvector;
struct Fbox
{
	Fvector min, max;
	void set(float a, float b, float c, float d, float e, float f) { min.set(a, b, c); max.set(d, e, f); }
};
struct Fobb;

struct xr_atomic_u32 : std::atomic<u32> { using std::atomic<u32>::operator=; };
struct xr_task_group { void wait() {} };
template <class T> T* xr_alloc(size_t n) { return (T*)calloc(n, sizeof(T)); }
#define CNEW(type) new type
#define CDELETE(ptr) do { delete (ptr); (ptr) = 0; } while (0)
#define CFREE(ptr) do { free(ptr); (ptr) = 0; } while (0)
#define CALLOC(type, count) xr_alloc<type>(count)

struct cpu_id { u32 feature; };
namespace CPU { static cpu_id ID = {1}; }
#define _CPU_FEATURE_SSE 1

#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#include "Opcode.h"
#undef Log
#define Log(...)
