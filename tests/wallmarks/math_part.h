// The vectors and matrices of src/xrCore, without the rest of it
#pragma once
#define _sin(x) std::sin(x)
#define _cos(x) std::cos(x)
#define _tan(x) std::tan(x)
#define _asin(x) std::asin(x)
#define _acos(x) std::acos(x)
#define _atan2(x, y) std::atan2(x, y)
#define _sqrt(x) std::sqrt(x)
#define _abs(x) std::abs(x)
#define _copysign copysign
#define __declspec(x)
#define XRCORE_API
#define __fastcall
#define _BCL
#define __stdcall
#undef M_PI
#undef M_SQRT1_2
const float EPS_S = 0.0000001f, EPS = 0.0000100f, EPS_L = 0.0010000f, flt_max = FLT_MAX, flt_min = FLT_MIN, flt_eps = FLT_EPSILON;
const double dbl_max = DBL_MAX;
const float M_PI = 3.1415926535897932384626433832795f, PI = M_PI, PI_MUL_2 = 6.2831853071795864769252867665590f;
const float PI_DIV_2 = PI / 2, PI_DIV_3 = PI / 3, PI_DIV_4 = PI / 4, PI_DIV_6 = PI / 6, PI_DIV_8 = PI / 8, M_SQRT1_2 = .70710678f;
#define type_max(T) (std::numeric_limits<T>::max())
#define type_min(T) (-std::numeric_limits<T>::max())
#define type_epsilon(T) (std::numeric_limits<T>::epsilon())
inline int iFloor(float x) { return int(std::floor(x)); }
inline int iCeil(float x) { return int(std::ceil(x)); }
inline bool _valid(float x) { return std::isfinite(x); }
inline BOOL fis_zero(float v, float c = EPS_S) { return std::abs(v) < c; }
inline BOOL fsimilar(float a, float b, float c = EPS) { return std::abs(a - b) < c; }
template <class T> T _min(T a, T b) { return a < b ? a : b; }
template <class T> T _max(T a, T b) { return a > b ? a : b; }
template <class T> T _sqr(T a) { return a * a; }
template <class T> void clamp(T& v, const T& a, const T& b) { if (v < a) v = a; else if (v > b) v = b; }
inline float deg2rad(float v) { return v * PI / 180.f; }
inline float rad2deg(float v) { return v * 180.f / PI; }
template <class T> struct _quaternion;
struct CRandom
{
	bool fixed = false;
	u32 state = 1;
	float randF(float a, float b)
	{
		state = state * 1103515245u + 12345u;
		return fixed ? .1f : a + (b - a) * float((state >> 8) & 0xffff) / 65535.f;
	}
	float randF(float a) { return randF(0.f, a); }
	float randFs(float a) { return randF(-a, a); }
	float randFs(float a, float o) { return o + randF(-a, a); }
};
static CRandom Random;
#pragma pack(push, 1)
#include "_vector3d.h"
#include "_vector2.h"
#include "_vector4.h"
#include "_matrix.h"
#include "_matrix33.h"
#include "_fbox.h"
#include "_obb.h"
#include "_sphere.h"
#pragma pack(pop)
