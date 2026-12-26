// What Xr_ini.cpp, xr_ini.h, mezz_stringbuffer.cpp and xr_trims.cpp need of the engine, for the test alone
#pragma once
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

typedef uint8_t u8; typedef int8_t s8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32; typedef int32_t s32; typedef uint64_t u64; typedef int64_t s64;
typedef int BOOL; typedef const char* LPCSTR; typedef char* LPSTR; typedef u64 CLASS_ID;
typedef char string128[128]; typedef char string256[256]; typedef char string4096[4096]; typedef char string_path[520];
#define TRUE 1
#define FALSE 0
#define IC inline
#define XRCORE_API
#define DEBUG_INFO 0
#define PROF_EVENT(...)
#define VERIFY(...)
#define VERIFY2(...)
#define _min(a, b) ((a) < (b) ? (a) : (b))
[[noreturn]] inline void stop(LPCSTR what, LPCSTR text = "") { printf("stopped: %s %s\n", what, text); exit(1); }
#define R_ASSERT(x) do { if (!(x)) stop(#x); } while (0)
#define R_ASSERT2(x, t) do { if (!(x)) stop(#x); } while (0)
#define R_ASSERT3(x, t, u) do { if (!(x)) stop(#x, u); } while (0)

// every request is counted with what the heap takes for it
inline size_t held_bytes = 0;
template <typename T> struct counting
{
	typedef T value_type;
	counting() = default;
	template <typename U> counting(const counting<U>&) {}
	T* allocate(size_t n) { held_bytes += n * sizeof(T); return static_cast<T*>(malloc(n * sizeof(T))); }
	void deallocate(T* p, size_t n) { held_bytes -= n * sizeof(T); free(p); }
	bool operator==(const counting&) const { return true; }
	bool operator!=(const counting&) const { return false; }
};
template <typename T> using xr_vector = std::vector<T, counting<T>>;
struct xr_string : std::string { using std::string::string; xr_string() {} xr_string(const std::string& s) : std::string(s) {} }; // another type, as in the engine
template <typename T, typename... A> T* xr_new(A&&... a) { return new T(std::forward<A>(a)...); }
template <typename T> void xr_delete(T*& p) { delete p; p = nullptr; }

inline int xr_strcmp(LPCSTR a, LPCSTR b) { return strcmp(a, b); }
inline u32 xr_strlen(LPCSTR a) { return u32(strlen(a)); }
inline void xr_strcpy(LPSTR a, size_t n, LPCSTR b) { if (strlen(b) >= n) stop("too long", b); strcpy(a, b); }
inline void xr_strcat(LPSTR a, size_t n, LPCSTR b) { if (strlen(a) + strlen(b) >= n) stop("too long", b); strcat(a, b); }
template <size_t N> void xr_strcpy(char (&a)[N], LPCSTR b) { xr_strcpy(a, N, b); }
#define xr_sprintf snprintf
inline LPSTR strconcat(size_t n, LPSTR d, LPCSTR a, LPCSTR b) { snprintf(d, n, "%s%s", a, b); return d; }
inline std::string make_string(LPCSTR, ...) { return ""; }

#include <robin_hood/robin_hood.h>

// texts that are never given back, as in the engine
struct shared_str
{
	const std::string* p_ = nullptr;
	void _set(LPCSTR s)
	{
		static std::unordered_set<std::string> all;
		p_ = s ? &*all.insert(s).first : nullptr;
	}
	shared_str() {}
	shared_str(LPCSTR s) { _set(s); }
	shared_str& operator=(LPCSTR s) { _set(s); return *this; }
	struct value_length { const std::string* p; LPCSTR value; };
	const value_length* _get() const { static thread_local value_length v; if (!p_) return nullptr; v = {p_, p_->c_str()}; return &v; }
	LPCSTR operator*() const { return c_str(); }
	LPCSTR c_str() const { return p_ ? p_->c_str() : nullptr; }
	bool operator!() const { return !p_; }
	u32 size() const { return p_ ? u32(p_->size()) : 0; }
	bool equal(const shared_str& o) const { return p_ == o.p_; }
	bool operator==(const shared_str& o) const { return p_ == o.p_; }
	bool operator!=(const shared_str& o) const { return p_ != o.p_; }
};
inline int xr_strcmp(const shared_str& a, LPCSTR b) { return strcmp(*a, b); }
inline int xr_strcmp(const shared_str& a, const shared_str& b) { return a.equal(b) ? 0 : strcmp(*a, *b); }
// by the text and not by its address as in the engine: the messages about deleted sections come in the order of this number
template <> struct robin_hood::hash<shared_str> { size_t operator()(const shared_str& s) const { return s.p_ ? robin_hood::hash_bytes(s.p_->data(), s.p_->size()) : 0; } };
template <> struct robin_hood::hash<xr_string> { size_t operator()(const xr_string& s) const { return robin_hood::hash_bytes(s.data(), s.size()); } };
template <typename K, typename V> using xr_unordered_flat_map = robin_hood::unordered_flat_map<K, V>;
template <typename T> using xr_unordered_flat_set = robin_hood::unordered_flat_set<T>;
typedef xr_vector<shared_str> RStringVec;

struct Flags8 { u8 f = 0; void zero() { f = 0; } bool test(int m) const { return (f & m) != 0; } void set(int m, bool on) { f = on ? f | m : f & ~m; } };
struct xrCriticalSection { std::recursive_mutex m; };
struct xrCriticalSectionGuard { std::lock_guard<std::recursive_mutex> g; xrCriticalSectionGuard(xrCriticalSection& c) : g(c.m) {} };
struct xr_token { LPCSTR name; int id; };
struct Fcolor { float r, g, b, a; };
struct Ivector2 { int x, y; }; struct Ivector3 { int x, y, z; }; struct Ivector4 { int x, y, z, w; };
struct Fvector2 { float x, y; }; struct Fvector3 { float x, y, z; }; struct Fvector4 { float x, y, z, w; }; typedef Ivector3 Ivector; typedef Fvector3 Fvector;
inline u32 color_rgba(u32 r, u32 g, u32 b, u32 a) { return a << 24 | r << 16 | g << 8 | b; }
#define color_get_R(c) (((c) >> 16) & 255)
#define color_get_G(c) (((c) >> 8) & 255)
#define color_get_B(c) ((c) & 255)
#define color_get_A(c) ((c) >> 24)
inline CLASS_ID TEXT2CLSID(LPCSTR) { return 0; }

extern std::string log_text; // Msg writes here
void Msg(LPCSTR format, ...);
inline void Log(LPCSTR a, LPCSTR b) { Msg("%s %s", a, b); }
struct xrDebug { template <typename... A> void fatal(int, LPCSTR format, A... a) { printf(format, a...); exit(1); } }; inline xrDebug Debug;

struct IReader
{
	std::string data; size_t at = 0;
	bool eof() const { return at >= data.size(); }
	const void* pointer() const { return data.data() + at; }
	static bool is_term(char c) { return c == 13 || c == 10; }
	void r_string(LPSTR dest, u32 size)
	{
		const size_t from = at;
		size_t n = 0;
		while (!eof())
		{
			++at; ++n;
			if (!eof() && is_term(data[at])) { while (!eof() && is_term(data[at])) ++at; break; }
		}
		if (n >= size - 1) stop("line too long");
		memcpy(dest, data.data() + from, n); dest[n] = 0;
		dest[strlen(dest)] = 0;
	}
};
struct IWriter { std::string data; void w_string(LPCSTR s) { data += s; data += "\r\n"; } };
enum { FS_ListFiles = 1 };
struct FS_File { xr_string name; bool operator<(const FS_File& o) const { return strcmp(name.c_str(), o.name.c_str()) < 0; } };
typedef std::set<FS_File> FS_FileSet;
struct CLocator // files by their full name in lower case; in memory or, with a root, read from the disk
{
	std::map<std::string, std::string> files;
	void add_folder(const std::string& root);
	IReader* r_open(LPCSTR name);
	void r_close(IReader*& r) { delete r; r = nullptr; }
	IWriter* w_open_ex(LPCSTR) { return new IWriter; }
	void w_close(IWriter*& w) { delete w; w = nullptr; }
	int file_list(FS_FileSet& dest, LPCSTR path, u32, LPCSTR mask);
};
extern CLocator FS;

#include "xr_trims.h"
#include "xr_ini.h"
