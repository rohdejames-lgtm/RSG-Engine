// What game_graph.h and game_graph_builder.cpp need of the engine, for the test alone
#pragma once
#include <atomic>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

typedef uint8_t u8; typedef int8_t s8; typedef int16_t s16; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32; typedef int64_t s64;
typedef const char* LPCSTR; typedef char* LPSTR; typedef char string64[64]; typedef char string128[128]; typedef char string256[256]; typedef char string_path[520];
#define IC inline
#define ICF inline
#define VERIFY(x) check(!!(x), #x, "")
#define VERIFY2(x, t) check(!!(x), #x, t)
#define R_ASSERT(x) check(!!(x), #x, "")
#define R_ASSERT2(x, t) check(!!(x), #x, t)
#define R_ASSERT3(x, t, u) check(!!(x), #x, t)
#define NODEFAULT abort()
#define DECLARE_SCRIPT_REGISTER_FUNCTION
#define XRGAME_EXPORTS
inline void check(bool ok, const char* what, const char* text) { if (!ok) { printf("stopped: %s %s\n", what, text); exit(1); } }
inline LPCSTR make_string(LPCSTR, ...) { return ""; }
#define _min(a, b) ((a) < (b) ? (a) : (b))
const float flt_max = FLT_MAX;
const u32 CFS_CompressMark = 1u << 31;

struct xrMemory { void mem_copy(void* a, const void* b, u32 n) { memcpy(a, b, n); } };
inline xrMemory Memory;
// memory that is not cleared holds rubbish here, so that a byte nobody writes is seen
inline void* xr_malloc(size_t n) { return calloc(n ? n : 1, 1); }
inline int raw_blocks = 0;
template <typename T> T* xr_alloc_raw(u32 n) { ++raw_blocks; void* p = malloc(n * sizeof(T)); memset(p, 0xcd, n * sizeof(T)); return (T*)p; }
template <typename T> void xr_free(T*& p) { free((void*)p); p = nullptr; }
template <typename T, typename... A> T* xr_new(A&&... a) { return new T(std::forward<A>(a)...); }
template <typename T> void xr_delete(T*& p) { delete p; p = nullptr; }
template <typename T> struct xr_vector : std::vector<T> { using std::vector<T>::vector; u32 size() const { return u32(std::vector<T>::size()); } };
template <typename K, typename V> using xr_map = std::map<K, V>;
template <typename K, typename V> using associative_vector = std::map<K, V>;
#define mk_pair std::make_pair
#define DEFINE_VECTOR(T, V, I) typedef xr_vector<T> V; typedef V::iterator I;
#define CopyMemory memcpy
template <typename T, int N> struct svector { T a[N]; const T& operator[](int i) const { return a[i]; } };
typedef std::string xr_string;
struct shared_str { std::string s; LPCSTR operator*() const { return s.c_str(); } };
inline int xr_strcmp(LPCSTR a, LPCSTR b) { return strcmp(a, b); }
inline int xr_strcmp(const shared_str& a, LPCSTR b) { return strcmp(*a, b); }
inline int xr_strcmp(const shared_str& a, const shared_str& b) { return strcmp(*a, *b); }
template <size_t N> void xr_strcpy(char (&a)[N], LPCSTR b) { snprintf(a, N, "%s", b); }
template <size_t N> void xr_strconcat(char (&a)[N], LPCSTR b, LPCSTR c) { snprintf(a, N, "%s%s", b, c); }
template <size_t N, typename... A> void xr_sprintf(char (&a)[N], LPCSTR f, A... v) { snprintf(a, N, f, v...); }
inline char* strconcat(int, char* d, LPCSTR a, LPCSTR b) { strcpy(d, a); return strcat(d, b); }

struct Fvector
{
	float x, y, z;
	Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	Fvector& sub(const Fvector& a, const Fvector& b) { return set(a.x - b.x, a.y - b.y, a.z - b.z); }
	Fvector& add(const Fvector& a, const Fvector& b) { return set(a.x + b.x, a.y + b.y, a.z + b.z); }
	Fvector& add(const Fvector& a) { return add(*this, a); }
	float distance_to(const Fvector& a) const { return sqrtf((x - a.x) * (x - a.x) + (y - a.y) * (y - a.y) + (z - a.z) * (z - a.z)); }
};
struct Fbox { Fvector min, max; };

struct IWriter
{
	std::vector<u8> data;
	void w(const void* p, u32 n) { data.insert(data.end(), (const u8*)p, (const u8*)p + n); }
	void w_u8(u8 v) { w(&v, 1); }
	void w_u32(u32 v) { w(&v, 4); }
	void w_stringZ(const shared_str& v) { w(*v, u32(v.s.size()) + 1); }
	void w_fvector3(const Fvector& v) { w(&v, 12); }
};
struct IReader
{
	const u8* p; size_t n, at = 0;
	int* closed = nullptr;
	IReader(const void* d, size_t c) : p((const u8*)d), n(c) {}
	void r(void* d, u32 c) { memcpy(d, p + at, c); at += c; }
	u8 r_u8() { u8 v; r(&v, 1); return v; }
	u16 r_u16() { u16 v; r(&v, 2); return v; }
	u32 r_u32() { u32 v; r(&v, 4); return v; }
	void r_fvector3(Fvector& v) { r(&v, 12); }
	void r_stringZ(shared_str& v) { v.s = (const char*)p + at; at += v.s.size() + 1; }
	const void* pointer() const { return p + at; }
	size_t elapsed() const { return n - at; }
	int length() const { return int(n); }
	s64 length64() const { return s64(n); }
	IReader* open_chunk(u32) { return nullptr; }
	void close() { if (closed) ++*closed; delete this; }
};
inline void Msg(LPCSTR, ...) {}
struct CInifile { u64 r_u64(LPCSTR, LPCSTR) { return 0; } void w_u64(LPCSTR, LPCSTR, u64) {} };
struct CLocator { bool exist(char*, LPCSTR, LPCSTR) { return false; } IReader* r_open(LPCSTR) { return nullptr; }
	void r_close(IReader*& r) { r->close(); r = nullptr; } u32 get_file_age(LPCSTR) { return test_age; } u32 test_age = 1; } inline FS;
struct FILETIME_ { u32 dwLowDateTime, dwHighDateTime; };
struct WIN32_FILE_ATTRIBUTE_DATA { u32 nFileSizeHigh, nFileSizeLow; FILETIME_ ftLastWriteTime; };
enum { GetFileExInfoStandard };
inline bool GetFileAttributesExA(LPCSTR, int, void*) { return false; }

#include "wide_id.h"
