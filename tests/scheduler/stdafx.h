// Stand-ins for the engine, just enough to compile the real xrSheduler.cpp anywhere.
// Time is simulated: it only moves when a test object "works", so results are deterministic.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#define ENGINE_API
#define IC inline
#define TRUE 1
#define FALSE 0
#define VERIFY(...)
#define VERIFY2(...)
#define R_ASSERT(x) do { if (!(x)) { printf("R_ASSERT %s\n", #x); std::abort(); } } while (0)
#define PROF_EVENT(...)
#define PROF_CAT(x)
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t; using BOOL = int; using LPCSTR = const char*;
template <class T> using xr_vector = std::vector<T>;
template <class K, class V> using xr_unordered_flat_map = std::unordered_map<K, V>;
template <class T> T _max(T a, T b) { return a > b ? a : b; }
template <class T> T _min(T a, T b) { return a < b ? a : b; }
template <class T> void clamp(T& v, T lo, T hi) { v = v < lo ? lo : v > hi ? hi : v; }
template <class T> T clampr(T v, T lo, T hi) { clamp(v, lo, hi); return v; }
inline int iFloor(float x) { return int(std::floor(x)); }
inline int iCeil(float x) { return int(std::ceil(x)); }
struct shared_str { std::string s; shared_str(const char* c = "") : s(c) {} const char* c_str() const { return s.c_str(); } };
struct xrSRWLock {};
struct xrSRWLockGuard { xrSRWLockGuard(xrSRWLock&) {} };
struct xrSpinWait { void operator()() { std::abort(); } };
inline u64 g_now_us = 1000000;
namespace CPU { inline u64 qpc_freq = 1000000; inline u64 QPC() { return g_now_us; } inline u32 pool_threads = 4; }
struct stat_timer { void Begin() {} void End() {} };
struct CStats { stat_timer Sheduler; float fShedulerLoad = 0; };
struct CRenderDevice { u32 dwTimeGlobal = 1000, dwPrecacheFrame = 0, dwFrame = 1; CStats stats; CStats* Statistic = &stats; };
inline CRenderDevice Device;
inline int g_log_lines = 0;
inline void Msg(const char* f, ...) { char b[2048]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); ++g_log_lines; }
