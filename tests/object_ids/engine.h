#pragma once
// Just enough of the engine to build the real id, game graph and cross table code with g++.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

typedef uint8_t u8; typedef int8_t s8; typedef uint16_t u16; typedef int16_t s16;
typedef uint32_t u32; typedef int32_t s32; typedef uint64_t u64; typedef int64_t s64;
typedef const char* LPCSTR;
typedef char string64[64]; typedef char string256[256]; typedef char string_path[520];
typedef uint8_t BYTE;
typedef uint32_t DWORD;
#define IC inline
#define ICF inline
#define ENGINE_API
#define XRCORE_API
#define DEFINE_VECTOR(T, N, I) typedef std::vector<T> N; typedef N::iterator I;
#define DECLARE_SCRIPT_REGISTER_FUNCTION

struct fatal { std::string text; };
#define R_ASSERT2(e, text_) do { if (!(e)) throw fatal{text_}; } while (0)
#define R_ASSERT3(e, text_, more) R_ASSERT2(e, std::string(text_) + " " + (more))
#define R_ASSERT(e) R_ASSERT2(e, #e)
#define VERIFY(e) R_ASSERT2(e, "VERIFY " #e) // on in the tests, although the shipped game has it off
#define CopyMemory memcpy
#define NODEFAULT throw fatal{"NODEFAULT"}
inline std::string make_string(const char* format, ...) { return format; }
static const double zero = 0.;
static const float flt_max = 3.4e38f;

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #e); exit(1); } } while (0)

template <typename T> const T& _min(const T& a, const T& b) { return a < b ? a : b; }
template <typename T> const T& _max(const T& a, const T& b) { return a > b ? a : b; }
template <typename T, typename... A> T* xr_new(A&&... a) { return new T(std::forward<A>(a)...); }
template <typename T> void xr_delete(T*& p) { delete p; p = nullptr; }
inline void* xr_malloc(size_t n) { return malloc(n); }
template <typename T> void xr_free(T*& p) { free((void*)p); p = nullptr; }
template <typename T> using xr_vector = std::vector<T>;
template <typename K, typename V> using xr_map = std::map<K, V>;
template <typename A, typename B> std::pair<A, B> mk_pair(const A& a, const B& b) { return {a, b}; }
template <typename T, int N> struct svector { T data[N]; u32 count; u32 size() const { return count; } const T& operator[](u32 i) const { return data[i]; } };
inline void xr_strcpy(string256& d, LPCSTR s) { snprintf(d, sizeof(d), "%s", s); }
inline int xr_strcmp(LPCSTR a, LPCSTR b) { return strcmp(a, b); }
#define xr_sprintf(d, ...) snprintf(d, sizeof(d), __VA_ARGS__)
#define xr_strconcat(d, ...) do { const std::string s_ = join(__VA_ARGS__); snprintf(d, sizeof(d), "%s", s_.c_str()); } while (0)
inline std::string join(LPCSTR a, LPCSTR b) { return std::string(a) + b; }

struct shared_str
{
	std::string s;
	shared_str(LPCSTR p = "") : s(p) {}
	LPCSTR operator*() const { return s.c_str(); }
	bool operator<(const shared_str& o) const { return s < o.s; }
};
inline int xr_strcmp(const shared_str& a, const shared_str& b) { return a.s.compare(b.s); }
inline int xr_strcmp(const shared_str& a, LPCSTR b) { return a.s.compare(b); }

template <typename T> struct _vector3
{
	T x, y, z;
	_vector3& set(T a, T b, T c) { x = a; y = b; z = c; return *this; }
	_vector3& add(const _vector3& a) { x += a.x; y += a.y; z += a.z; return *this; }
	_vector3& add(const _vector3& a, const _vector3& b) { x = a.x + b.x; y = a.y + b.y; z = a.z + b.z; return *this; }
	_vector3& sub(const _vector3& a, const _vector3& b) { x = a.x - b.x; y = a.y - b.y; z = a.z - b.z; return *this; }
	T distance_to(const _vector3& o) const { return std::sqrt((x - o.x) * (x - o.x) + (y - o.y) * (y - o.y) + (z - o.z) * (z - o.z)); }
};
typedef _vector3<float> Fvector;

struct xrGUID
{
	u64 g[2];
	bool operator==(const xrGUID& o) const { return g[0] == o.g[0] && g[1] == o.g[1]; }
	bool operator!=(const xrGUID& o) const { return !(*this == o); }
};

struct memory_functions { void mem_copy(void* d, const void* s, size_t n) { memcpy(d, s, n); } };
inline memory_functions Memory;

#include "src/xrCore/wide_id.h"

extern std::atomic<u32> g_wide_ids_written;

struct NET_Packet
{
	struct { u8 data[16384]; u32 count = 0; } B;
	u32 r_pos = 0;
	void w(const void* p, u32 n) { R_ASSERT2(B.count + n <= sizeof(B.data), "packet overflow"); memcpy(B.data + B.count, p, n); B.count += n; }
	void r(void* p, u32 n) { R_ASSERT2(r_pos + n <= B.count, "packet end"); memcpy(p, B.data + r_pos, n); r_pos += n; }
	template <typename Tag> void w(const xr_wide_id<Tag>*, u32) = delete;
	template <typename Tag> void r(xr_wide_id<Tag>*, u32) = delete;
	void w_u8(u8 v) { w(&v, 1); }
	void w_u16(u16 v) { w(&v, 2); }
	void w_u32(u32 v) { w(&v, 4); }
	u16 r_u16() { u16 v; r(&v, 2); return v; }
	void r_u16(u16& v) { r(&v, 2); }
	void w_wide_id(u32 value);
	u32 r_wide_id();
	template <typename Tag> void w_id(const xr_wide_id<Tag>& id) { w_wide_id(id.value()); }
	template <typename Tag> void r_id(xr_wide_id<Tag>& id) { id = xr_wide_id<Tag>(r_wide_id()); }
};

struct IWriter
{
	std::vector<u8> data;
	void w(const void* p, u32 n) { data.insert(data.end(), (const u8*)p, (const u8*)p + n); }
	template <typename Tag> void w(const xr_wide_id<Tag>*, u32) = delete;
	void w_u8(u8 v) { w(&v, 1); }
	void w_u16(u16 v) { w(&v, 2); }
	void w_u32(u32 v) { w(&v, 4); }
	void w_stringZ(const shared_str& s) { w(*s, u32(s.s.size() + 1)); }
	void w_fvector3(const Fvector& v) { w(&v, sizeof(v)); }
	void w_wide_id(u32 value);
	template <typename Tag> void w_id(const xr_wide_id<Tag>& id) { w_wide_id(id.value()); }
};

struct IReader
{
	u8* start; int size; int pos = 0;
	std::vector<u8> own;
	IReader(const void* p, int n) : start((u8*)p), size(n) {}
	int length() const { return size; }
	int elapsed() const { return size - pos; }
	void* pointer() const { return start + pos; }
	void advance(int n) { pos += n; }
	void close() { delete this; }
	void r(void* p, int n) { R_ASSERT2(n <= elapsed(), "end of file"); memcpy(p, pointer(), n); pos += n; }
	template <typename Tag> void r(xr_wide_id<Tag>*, int) = delete;
	u8 r_u8() { u8 v; r(&v, 1); return v; }
	u16 r_u16() { u16 v; r(&v, 2); return v; }
	void r_u16(u16& v) { r(&v, 2); }
	u32 r_u32() { u32 v; r(&v, 4); return v; }
	void r_stringZ(shared_str& s) { s.s = (LPCSTR)pointer(); pos += int(s.s.size() + 1); }
	void r_fvector3(Fvector& v) { r(&v, sizeof(v)); }
	u32 r_wide_id();
	template <typename Tag> void r_id(xr_wide_id<Tag>& id) { id = xr_wide_id<Tag>(r_wide_id()); }
	IReader* open_chunk(u32 id)
	{
		for (int at = 0; at + 8 <= size;)
		{
			u32 head[2];
			memcpy(head, start + at, 8);
			if (head[0] == id)
				return new IReader(start + at + 8, int(head[1]));
			at += 8 + int(head[1]);
		}
		return nullptr;
	}
};

struct file_system
{
	std::map<std::string, std::vector<u8>> files;
	bool exist(string_path& out, LPCSTR, LPCSTR name) { const std::string n = name; snprintf(out, sizeof(out), "%s", n.c_str()); return files.count(n) != 0; }
	IReader* r_open(LPCSTR name) { auto& f = files[name]; return new IReader(f.data(), int(f.size())); }
	void r_close(IReader*& r) { delete r; r = nullptr; }
};
extern file_system FS;
