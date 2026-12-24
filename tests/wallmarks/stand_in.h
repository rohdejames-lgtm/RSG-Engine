// What the cut out functions need of the engine. The mathematics are the engine's own headers.
#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
#define __forceinline inline
#define IC inline
#define ICF inline
#define VERIFY(x)
#define VERIFY2(x, y)
#define PROF_EVENT(...)
#define USE_DX11
#define DEFINE_VECTOR(T, N, I) typedef std::vector<T> N; typedef N::iterator I;
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef int BOOL;
typedef const char* LPCSTR;
#define TRUE 1
#define FALSE 0
#include "math_part.h"

#define xr_vector std::vector
DEFINE_VECTOR(u16, U16Vec, U16It);

template <class T> struct intrusive_ptr : std::shared_ptr<T>
{
	intrusive_ptr() {}
	intrusive_ptr(std::nullptr_t) {}
	intrusive_ptr(T* p) : std::shared_ptr<T>(p) {}
};
template <class T, class... A> T* xr_new(A&&... a) { return new T(std::forward<A>(a)...); }
typedef int ref_shader;

template <class T> struct ref_smem
{
	std::vector<T> data;
	T* operator*() const { return data.empty() ? 0 : const_cast<T*>(data.data()); }
	T& operator[](size_t i) { return data[i]; }
};
// Only the members the functions use, with the names of bone.h
struct vertBoned1W { Fvector P; u32 matrix; };
struct vertBoned2W { u16 matrix0, matrix1; Fvector P; float w; };
struct vertBoned3W { u16 m[3]; Fvector P; float w[2]; void get_pos(Fvector& p) const { p.set(P); } };
struct vertBoned4W { u16 m[4]; Fvector P; float w[3]; void get_pos(Fvector& p) const { p.set(P); } };

struct SBoneShape { enum { sfNoPickable = 1 }; struct { int flag; bool is(int f) const { return (flag & f) != 0; } } flags; };
struct CBoneData
{
	DEFINE_VECTOR(u16, FacesVec, FacesVecIt);
	std::vector<FacesVec> child_faces;
	Fobb obb;
	SBoneShape shape;
	bool visible;
};
struct CBoneInstance { Fmatrix mTransform, mRenderTransform; };
struct IKinematics { struct pick_result { Fvector normal; float dist; Fvector tri[3]; }; };

struct xrCriticalSection : std::recursive_mutex {};
struct xrCriticalSectionGuard : std::lock_guard<std::recursive_mutex>
{
	xrCriticalSectionGuard(xrCriticalSection& cs) : std::lock_guard<std::recursive_mutex>(cs) {}
};
static xrCriticalSection wallmarks_cs;

static struct { float fTimeGlobal = 3.f; u32 dwFrame = 0; } RDEVICE;
inline u32 color_rgba(u32 r, u32 g, u32 b, u32 a) { return a << 24 | r << 16 | g << 8 | b; }
namespace FVF { struct LIT { Fvector p; u32 color; Fvector2 t; }; }
// What lies in front of the plane z = 0 is seen
static struct { struct { bool testSphere_dirty(const Fvector& p, float r) const { return p.z > -r; } } ViewBase; } the_render, *Render = &the_render;
// CWallmarksEngine: keeps what it is given
static struct
{
	void* Wallmarks = &wallmarks_cs;
	std::vector<std::pair<void*, std::shared_ptr<void>>> given;
	template <class Mark> void add_SkeletonWallmark(intrusive_ptr<Mark> m) { given.push_back({m->parent, m}); }
	void remove_SkeletonWallmarksFromObject(void* model) { given.erase(std::remove_if(given.begin(), given.end(), [=](auto& g) { return g.first == model; }), given.end()); }
} RImplementation;
static float ps_r__WallmarkTTL = 50.f;

static u32 GetCurrentThreadId() { static std::atomic<u32> last{0}; static thread_local u32 id = ++last; return id; }
namespace CPU { static unsigned threads = 1; static unsigned ParallelThreads(unsigned most) { return std::min(most, threads); } }
template <class Body> static void xr_parallel_for(size_t from, size_t to, Body body)
{
	std::vector<std::thread> pool;
	for (size_t i = from + 1; i < to; ++i) pool.emplace_back([&body, i] { body(i); });
	body(from);
	for (std::thread& t : pool) t.join();
}

#include "cl_intersect.h"
#include "npc_act_core.h"
#include "SkinnedVertexCache.h"
