// What the tree builder of OPCODE needs from the engine and from Opcode.h, for g++. Used as stdafx.h
#pragma once
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <new>
typedef void* LPVOID;
typedef unsigned u32;
#define __int64 long long
#define VERIFY(x) assert(x)
#define flt_max FLT_MAX
#define flt_min (-FLT_MAX) // as in xrCore/_types.h
#define ZeroMemory(p, n) memset(p, 0, n)
#define CopyMemory memcpy
template <typename T> using xr_vector = std::vector<T>;
template <typename T> T* xr_alloc(size_t count) { return (T*)malloc(count ? count * sizeof(T) : 1); }
template <typename T> void xr_free(T*& p) { free(p); p = nullptr; }
#define CNEW(type) new type
#define CDELETE(ptr) do { delete ptr; ptr = nullptr; } while (0)
#define CFREE(ptr) xr_free(ptr)
#define CMALLOC(size) malloc(size)
#define CALLOC(type, count) xr_alloc<type>(count)

// Opcode.h without windows.h, the x87 helpers and the colliders
#define OPCODE_API
#define ASSERT assert
#define Log(...)
#define SetIceError false
#define EC_OUTOFMEMORY "Out of memory"
#define Alignment
#define ICECORE_API
#define ICEMATHS_API
#define MESHMERIZER_API
#define inline_ inline
#define SIZEOFOBJECT sizeof(*this)
#define CHECKALLOC(x) if (!x) return false;
#include "OPC_Types.h"
#define IR(x) ((udword&)(x))
#define SIR(x) ((sdword&)(x))
#define AIR(x) (IR(x) & 0x7fffffff)
#define FR(x) ((float&)(x))
#define SIGN_BITMASK 0x80000000
#define IS_NEGATIVE_FLOAT(x) (IR(x) & 0x80000000)
#define FUNCTION extern "C"
#define ICF inline
template <typename T> inline T _min(T a, T b) { return a < b ? a : b; }
template <typename T> inline T _max(T a, T b) { return a > b ? a : b; }
inline float _sqrt(float x) { return sqrtf(x); }
inline float _cos(float x) { return cosf(x); }
inline float _sin(float x) { return sinf(x); }
inline float Sin(float x) { return sinf(x); }
inline float _abs(float x) { return fabsf(x); }
#define override(baseclass) virtual
namespace IceCore
{
#include "OPC_Container.h"
}
using namespace IceCore;
namespace IceMaths
{
#include "OPC_Point.h"
#include "OPC_Matrix3x3.h"
#include "OPC_Matrix4x4.h"
}
using namespace IceMaths;
namespace Meshmerizer
{
#include "OPC_Triangle.h"
#include "OPC_AABB.h"
}
using namespace Meshmerizer;
namespace Opcode
{
#include "OPC_Common.h"
#include "OPC_AABBTree.h"
#include "OPC_OptimizedTree.h"
#include "OPC_Model.h"
}
