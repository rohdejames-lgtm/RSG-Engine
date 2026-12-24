// More of the engine for Frustum.cpp, after tests/cheap_rays/stand_in.h
#define ZeroMemory(p, n) memset(p, 0, n)
#define CopyMemory memcpy
class CFrustum;
#undef _abs
template <class T> T _abs(T a) { return std::fabs(a); }
inline bool positive(float f) { return f >= 0; }
inline bool negative(float f) { return f < 0; } // as in xrCore/_bitwise.h for 64 bit
#define flt_min (-FLT_MAX) // as in xrCore/_types.h
#include "../xrCore/fixedvector.h"
