// What CSkeletonX::_Render needs of the engine. The mathematics and the constant buffer are the engine's own.
#pragma once
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
#define __forceinline inline
#define IC inline
#define ICF inline
#define VERIFY(x) CHECK(x)
#define VERIFY2(x, y) CHECK(x)
#define PROF_EVENT(...)
#define NODEFAULT std::abort()
#define USE_DX11
#define TRUE 1
#define FALSE 0
#define CopyMemory memcpy
#define ZeroMemory(p, n) memset(p, 0, n)
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef int BOOL; typedef unsigned char BYTE; typedef const char* LPCSTR;
#include "math_part.h"
#define xr_vector std::vector
typedef std::atomic<u32> xr_atomic_u32;

struct xrCriticalSection : std::recursive_mutex {};
struct xrCriticalSectionGuard : std::lock_guard<std::recursive_mutex>
{
	xrCriticalSectionGuard(xrCriticalSection* cs) : std::lock_guard<std::recursive_mutex>(*cs) {}
};
struct shared_str : std::string { using std::string::string; };
enum { RC_float = 0, RC_int = 1 };
enum { RC_1x1 = 0, RC_1x4, RC_1x3, RC_1x2, RC_2x4, RC_3x4, RC_4x4 };
struct R_constant_load { u16 index, cls; u32 size; };
struct R_constant { shared_str name; u16 type = RC_float; R_constant_load vs; };
enum { D3DPT_TRIANGLELIST = 4 };
typedef int ref_geom;
static struct { u32 dwFrame = 0; } Device;
static struct { enum { PHASE_NORMAL, PHASE_SMAP }; struct { bool ssfx_motionvectors = true; } o; } RImplementation;

// What a draw sees: the whole constant buffer and the world matrix
struct Draw
{
	std::vector<u8> constants; Fmatrix world; int geom; u32 first, count;
};
struct Statistic { struct E { u32 n = 0; void add(u32 c) { n += c; } } s_dynamic, s_dynamic_sw, s_dynamic_inst, s_dynamic_1B, s_dynamic_2B, s_dynamic_3B, s_dynamic_4B; };
