// What xrstring.h and xrstring.cpp need of the engine
#pragma once
#include <atomic>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <forward_list>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>
typedef unsigned u32;
typedef const char* LPCSTR;
typedef const char* str_c;
typedef char string4096[4096];
typedef std::atomic<u32> xr_atomic_u32;
#define XRCORE_API
#define IC inline
#define __cdecl
#define __declspec(x)
#define _vsnprintf vsnprintf
#define DEBUG_INFO 0
#define VERIFY(x)
template <typename T> using xr_vector = std::vector<T>;
template <typename T> using xr_forward_list = std::forward_list<T>;
template <typename T> using xr_hash = std::hash<T>;
using xr_string = std::string;
inline u32 xr_strlen(const char* s) { return u32(std::strlen(s)); }
template <typename T> T _max(T a, T b) { return a > b ? a : b; }
struct { template <typename... A> void fatal(A...) { std::abort(); } } Debug;
struct xrSRWLock
{
	std::shared_mutex m;
	void ReleaseExclusive() { m.unlock(); }
};
struct xrSRWLockGuard
{
	xrSRWLock* lock; bool shared;
	xrSRWLockGuard(xrSRWLock* l, bool s) : lock(l), shared(s) { shared ? lock->m.lock_shared() : lock->m.lock(); }
	~xrSRWLockGuard() { shared ? lock->m.unlock_shared() : lock->m.unlock(); }
};
inline void* xr_malloc(size_t n) { return std::malloc(n); }
#define xr_free(p) (std::free(p), (p) = nullptr)
template <typename T, typename... A> T* xr_new(A&&... a) { return new T(std::forward<A>(a)...); }
// The container is not really freed here, so that a test can see that it would have been
inline std::atomic<int> container_freed{0};
template <typename T> void xr_delete(T*& p) { ++container_freed; p = nullptr; }
template <typename T> void xr_delete(T* const& p) { ++container_freed; }
