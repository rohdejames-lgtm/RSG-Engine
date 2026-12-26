// The few engine types the files of src/xrSound use, for a build with g++
#pragma once
#include <atomic>
#include <algorithm>
#include <cassert>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#define IC inline
#define ICF inline
#define XRSOUND_EXPORTS
#define __stdcall
#define TRUE 1
#define FALSE 0
#define VERIFY(x) assert(x)
#define VERIFY2(x, t) assert(x)
#define R_ASSERT(x) do { if (!(x)) { fprintf(stderr, "R_ASSERT %s:%d %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)
#define R_ASSERT2(x, t) R_ASSERT(x)
#define R_ASSERT3(x, t, u) R_ASSERT(x)
#define FATAL(x) do { fprintf(stderr, "FATAL %s\n", x); abort(); } while (0)
#define PROF_EVENT(...)
// Measuring only: src/xrCore/rare_costs.h, frame_loads.h
namespace rare_costs { enum kind { sound_first_use }; const bool on = false; inline void add(...) {} }
namespace frame_loads { enum kind { sound }; struct scope { scope(kind, const char*) {} ~scope() {} }; }
#define PROF_CAT(...)
#define PROF_TAG(...)
#define DEFINE_VECTOR(T, N, I) typedef xr_vector<T> N; typedef typename N::iterator I;
#define EPS_S 0.0000001f
#define EPS_L 0.001f
#define flt_max FLT_MAX

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
typedef int64_t s64; typedef uint64_t u64;
typedef int BOOL; typedef const char* LPCSTR; typedef char* LPSTR; typedef u8* LPBYTE; typedef void* HANDLE;
typedef char string256[256]; typedef char string_path[520];

template <class T> struct xr_vector : std::vector<T>
{
	using std::vector<T>::vector;
	void clear_not_free() { this->clear(); }
};
template <class K, class V> using xr_map = std::map<K, V>;
template <class K, class V> using xr_unordered_map = std::unordered_map<K, V>;
typedef std::string xr_string;
struct xr_token { LPCSTR name; int id; };

template <class T, class... A> T* xr_new(A&&... a) { return new T(std::forward<A>(a)...); }
template <class T> void xr_delete(T*& p) { delete p; p = nullptr; }
template <class T> T* xr_alloc(size_t n) { return (T*)malloc(n * sizeof(T)); }
inline void* xr_malloc(size_t n) { return malloc(n); }
template <class T> void xr_free(T*& p) { free(p); p = nullptr; }
template <class T> T _min(T a, T b) { return a < b ? a : b; }
template <class T> T _max(T a, T b) { return a > b ? a : b; }
inline size_t _max(unsigned long a, int b) { return b < 0 ? 0 : size_t(b); }
inline float _abs(float x) { return fabsf(x); }
template <class T> void clamp(T& v, T a, T b) { v = v < a ? a : v > b ? b : v; }
inline int iFloor(float x) { return int(floorf(x)); }
inline bool _valid(float x) { return std::isfinite(x); }
inline bool fis_zero(float x, float e = EPS_S) { return fabsf(x) < e; }
inline bool fsimilar(float a, float b, float e = EPS_L) { return fabsf(a - b) < e; }
template <class A, class B> std::pair<A, B> mk_pair(const A& a, const B& b) { return {a, b}; }
inline char* strext(char* s) { return strrchr(s, '.'); }
inline void xr_strcpy(char* d, LPCSTR s) { strcpy(d, s); }
inline void strlwr(char* s) { for (; *s; ++s) *s = char(tolower(*s)); }
inline void strconcat(int, char* d, LPCSTR a, LPCSTR b) { sprintf(d, "%s%s", a, b); }
inline void Msg(LPCSTR, ...) {}
inline void Log(LPCSTR, LPCSTR) {}
#include "virtual_memory.h"
#define CopyMemory memcpy
#define ZeroMemory(p, n) memset(p, 0, n)

// Random gives its middle value, so that a run with other calls in between stays comparable
struct CRandom
{
	void seed(s32) {}
	s32 randI() { return 7; }
	float randF(float a, float b) { return (a + b) / 2; }
};
inline CRandom Random;

struct Fvector
{
	float x, y, z;
	Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	Fvector& set(const Fvector& v) { return *this = v; }
	Fvector& add(const Fvector& v) { x += v.x; y += v.y; z += v.z; return *this; }
	Fvector& sub(const Fvector& a, const Fvector& b) { return set(a.x - b.x, a.y - b.y, a.z - b.z); }
	Fvector& mul(float f) { return set(x * f, y * f, z * f); }
	Fvector& div(float f) { return mul(1 / f); }
	float magnitude() const { return sqrtf(x * x + y * y + z * z); }
	float distance_to(const Fvector& v) const { return Fvector().sub(*this, v).magnitude(); }
	bool similar(const Fvector& v) const { return distance_to(v) < EPS_L; }
	float dotproduct(const Fvector& v) const { return x * v.x + y * v.y + z * v.z; }
	Fvector& mknormal(const Fvector&, const Fvector&, const Fvector&) { return set(0, 1, 0); }
	Fvector& random_dir(CRandom& = ::Random) { return set(0, 1, 0); }
};
typedef Fvector Fvector3;
struct Fvector2 { float x, y; float operator[](int i) const { return i ? y : x; } };
inline bool _valid(const Fvector& v) { return _valid(v.x) && _valid(v.y) && _valid(v.z); }
struct Flags32 { u32 flags; };

struct shared_str
{
	std::string s;
	shared_str(LPCSTR p = nullptr) : s(p ? p : "") {}
	u32 size() const { return u32(s.size()); }
	LPCSTR c_str() const { return s.c_str(); }
	LPCSTR operator*() const { return c_str(); }
};

struct xrCriticalSection
{
	std::recursive_mutex m;
	void Enter() { m.lock(); }
	void Leave() { m.unlock(); }
};
struct xrCriticalSectionGuard
{
	xrCriticalSection* cs;
	xrCriticalSectionGuard(xrCriticalSection* c) : cs(c) { cs->Enter(); }
	~xrCriticalSectionGuard() { cs->Leave(); }
};

// A few threads take jobs from one queue; slow makes them late at random
struct Pool
{
	std::mutex m; std::condition_variable cv; std::deque<std::function<void()>> jobs; std::vector<std::thread> threads;
	bool quit = false; std::atomic<bool> slow{false};
	Pool()
	{
		for (int i = 0; i < 3; ++i) threads.emplace_back([this, i] {
			unsigned seed = i;
			for (;;)
			{
				std::unique_lock<std::mutex> l(m);
				cv.wait(l, [&] { return quit || !jobs.empty(); });
				if (jobs.empty()) return;
				auto job = std::move(jobs.front()); jobs.pop_front();
				l.unlock();
				if (slow && rand_r(&seed) % 4 == 0) std::this_thread::sleep_for(std::chrono::microseconds(rand_r(&seed) % 700));
				job();
			}
		});
	}
	~Pool() { { std::lock_guard<std::mutex> l(m); quit = true; } cv.notify_all(); for (auto& t : threads) t.join(); }
	void push(std::function<void()> f) { { std::lock_guard<std::mutex> l(m); jobs.push_back(std::move(f)); } cv.notify_one(); }
};
inline Pool pool;
struct xr_task_group
{
	std::atomic<int> open{0};
	template <class F> void run(const F& f) { ++open; pool.push([this, f] { f(); --open; }); }
	void wait() { while (open) std::this_thread::yield(); }
	~xr_task_group() { R_ASSERT(!open); }
};

#include "xr_resource_stub.h"

inline std::atomic<u64> g_clock_us{0}; // the game's clock, moved by the test
struct CTimer { void Start() {} float GetElapsed_sec() const { return float(double(g_clock_us.load()) / 1e6); } };
namespace CPU
{
	const u64 qpc_freq = 1000000;
	inline u64 QPC() { return g_clock_us; }
}

struct IReader
{
	std::string data; size_t pos = 0; const char* mem = nullptr; int size = 0;
	IReader(std::string d) : data(std::move(d)), mem(data.data()), size(int(data.size())) {}
	IReader(void* p, int n, int = 0) : mem((char*)p), size(n) {}
	int length() const { return size; }
	int elapsed() const { return size - int(pos); }
	int tell() const { return int(pos); }
	void seek(int p) { pos = p; }
	void advance(int p) { pos += p; }
	void r(void* p, int n) { memcpy(p, mem + pos, n); pos += n; }
	u32 r_u32() { u32 v = 0; r(&v, 4); return v; }
	float r_float() { float v = 0; r(&v, 4); return v; }
	bool find_chunk(u32) { return false; }
	IReader* open_chunk(u32) { return nullptr; }
	bool eof() { return elapsed() <= 0; }
	void close() { delete this; }
	void* pointer() { return (void*)(mem + pos); }
	void r_stringZ(char*, int) {}
};
struct IWriter {};

inline thread_local bool t_game = false; // the thread that plays the game's part
struct Files
{
	std::map<std::string, std::string> files;
	std::atomic<int> opened_by_game{0}, opened_by_others{0}, open{0};
	IReader* r_open(LPCSTR n)
	{
		++(t_game ? opened_by_game : opened_by_others);
		auto it = files.find(n);
		if (it == files.end()) return nullptr;
		++open;
		return new IReader(it->second);
	}
	void r_close(IReader*& r) { --open; delete r; r = nullptr; }
	bool exist(LPCSTR, LPCSTR) { return true; }
	bool exist(LPCSTR) { return true; }
	bool exist(char*, LPCSTR, LPCSTR) { return false; }
	void update_path(char*, LPCSTR, LPCSTR) {}
};
inline Files FS;
struct ECoreParams { enum { prefetch_sounds, nosound }; };
struct { struct { bool test(int) { return false; } } ParamsData; bool isDebug() { return false; } } inline Core;
struct
{
	void mem_fill(void* p, int v, size_t n) { memset(p, v, n); }
	void mem_fill32(void* p, u32 v, size_t n) { std::fill_n((u32*)p, n, v); }
	void mem_copy(void* d, const void* s, size_t n) { memcpy(d, s, n); }
} inline Memory;

struct WAVEFORMATEX { u16 wFormatTag, nChannels; u32 nSamplesPerSec, nAvgBytesPerSec; u16 nBlockAlign, wBitsPerSample, cbSize; };
#define WAVE_FORMAT_PCM 1

struct hdrCFORM { u32 vertcount, facecount; };
namespace CDB
{
	struct TRI { u32 verts[3]; u32 dummy; };
	struct RESULT { int id; u32 dummy; };
	struct MODEL { TRI* get_tris() { return nullptr; } Fvector* get_verts() { return nullptr; } void build(Fvector*, int, TRI*, int) {} };
	enum { OPT_CULL, OPT_ONLYFIRST, OPT_ONLYNEAREST };
	struct COLLIDER
	{
		void ray_options(int) {} void ray_query(MODEL*, const Fvector&, const Fvector&, float) {}
		int r_count() { return 0; } RESULT* r_begin() { return nullptr; }
	};
	struct Collector
	{
		void add_face_packed_D(Fvector, Fvector, Fvector, u32, float) {}
		Fvector* getV() { return nullptr; } TRI* getT() { return nullptr; } int getVS() { return 0; } int getTS() { return 0; }
	};
	struct GridCollector : Collector { GridCollector(float) {} void add_face_packed_D(Fvector, Fvector, Fvector, u32) {} };
	inline bool TestRayTri(const Fvector&, const Fvector&, Fvector*, float&, float&, float&, bool) { return false; }
}
enum { SOUND_TYPE_WORLD_AMBIENT = 77 };
class CNotificationClient {};
inline LPCSTR SNDENV = "";

#include <vorbis/codec.h>
#include <vorbis/vorbisfile.h>
#include "sound.h"
