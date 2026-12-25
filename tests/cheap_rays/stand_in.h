// What xrCDB's tree of moving objects needs from the engine: its own mathematics (src/xrCore) and stand-ins for the rest
#pragma once
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cfloat>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <pthread.h>
#include <mutex>
#include <random>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>
#include <xmmintrin.h>
#include <emmintrin.h>

typedef int8_t s8; typedef uint8_t u8; typedef int16_t s16; typedef uint16_t u16; typedef int32_t s32; typedef uint32_t u32; typedef int64_t s64; typedef uint64_t u64;
typedef int BOOL; typedef uint32_t DWORD; typedef void* LPVOID; typedef void* HANDLE; typedef const char* LPCSTR; typedef char* LPSTR; typedef char string_path[520]; typedef char string256[256];
#define TRUE 1
#define FALSE 0
#define IC inline
#define ICF inline __attribute__((always_inline))
#define _MM_ALIGN16 __attribute__((aligned(16)))
#define __int64 long long
#define LPCSTR_DEFINED
#define NODEFAULT __builtin_unreachable()
#define FORCEINLINE inline
#ifdef CHECKED
#define VERIFY(x) do { if (!(x)) { printf("VERIFY failed: %s, %s:%d\n", #x, __FILE__, __LINE__); abort(); } } while (0)
#else
#define VERIFY(x)
#endif
#define VERIFY2(x, ...) VERIFY(x)
#define VERIFY3(x, ...) VERIFY(x)
#define flt_zero FLT_MIN
#include "math_part.h"
#include "_cylinder.h"
#define XRCDB_API
#define ENGINE_API
#define PROF_EVENT(...)
#define PROF_CAT(...)
#define PROF_THREAD(...)
#define R_ASSERT(x) do { if (!(x)) { printf("R_ASSERT failed: %s, %s:%d\n", #x, __FILE__, __LINE__); abort(); } } while (0)
#define _finite std::isfinite
inline bool msg_off = false;
template <class... T> void Msg(const char* f, T... a) { if (msg_off) return; printf(f, a...); puts(""); }
template <class T> void xr_free(T*& p) { free(p); p = 0; }
template <class T> T* xr_alloc(size_t n) { return (T*)calloc(n, sizeof(T)); }
#define CNEW(type) new type
#define CDELETE(ptr) do { delete (ptr); (ptr) = 0; } while (0)
#define CFREE(ptr) do { free(ptr); (ptr) = 0; } while (0)
#define CALLOC(type, count) xr_alloc<type>(count)
template <bool, typename T> struct xr_special_free { static void run(T* p) { delete p; } };
template <class T> void xr_delete(T*& p) { xr_special_free<true, T>::run(p); p = nullptr; }
template <class T> void xr_delete(T* const& p) { xr_special_free<true, T>::run(p); }
template <class T, class... A> T* xr_new(A&&... a) { return new T(std::forward<A>(a)...); }

template <class T> struct xr_vector : std::vector<T>
{
	typedef std::vector<T> inherited;
	xr_vector() {}
	explicit xr_vector(size_t n) : inherited(n) {}
	xr_vector(size_t n, const T& v) : inherited(n, v) {}
	u32 size() const { return u32(inherited::size()); }
	void clear_not_free() { this->clear(); }
	void clear_and_free() { inherited().swap(*this); }
	void clear_and_reserve() { this->clear(); }
	typename inherited::iterator erase_fast(typename inherited::iterator it)
	{
		auto last = std::prev(this->end());
		if (it != last) std::iter_swap(it, last);
		this->pop_back();
		return it;
	}
};
typedef std::string xr_string;
#define DEFINE_VECTOR(T, N, I) typedef xr_vector<T> N; typedef N::iterator I
using xr_atomic_u32 = std::atomic<u32>;
using xr_atomic_bool = std::atomic<bool>;

struct xrSRWLock
{
	pthread_rwlock_t m;
	xrSRWLock() // one that waits to write is not overtaken for ever
	{
		pthread_rwlockattr_t a; pthread_rwlockattr_init(&a);
#ifdef __GLIBC__
		pthread_rwlockattr_setkind_np(&a, PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP);
#endif
		pthread_rwlock_init(&m, &a);
	}
	~xrSRWLock() { pthread_rwlock_destroy(&m); }
	void AcquireExclusive() { pthread_rwlock_wrlock(&m); }
	void ReleaseExclusive() { pthread_rwlock_unlock(&m); }
	void AcquireShared() { pthread_rwlock_rdlock(&m); }
	void ReleaseShared() { pthread_rwlock_unlock(&m); }
};
inline thread_local u32 locks_taken = 0; // by this thread
struct xrSRWLockGuard
{
	xrSRWLock* lock;
	bool shared;
	xrSRWLockGuard(xrSRWLock& l, bool s = false) : xrSRWLockGuard(&l, s) {}
	xrSRWLockGuard(xrSRWLock* l, bool s = false) : lock(l), shared(s) { ++locks_taken; if (s) l->AcquireShared(); else l->AcquireExclusive(); }
	~xrSRWLockGuard() { if (shared) lock->ReleaseShared(); else lock->ReleaseExclusive(); }
};
struct CStatTimer { void Begin() {} void End() {} };
struct cpu_id { u32 feature; };
namespace CPU { static cpu_id ID = {1}; }
#define _CPU_FEATURE_SSE 1

inline u8 _BitScanForward(unsigned long* n, u32 m) { if (m) *n = __builtin_ctz(m); return m != 0; }
inline u8 _BitScanReverse(unsigned long* n, u32 m) { if (m) *n = 31 - __builtin_clz(m); return m != 0; }

inline double now_us() { return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
