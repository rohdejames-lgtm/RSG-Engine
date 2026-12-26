// The renderer as far as r4_scene.h and the lamp part of lights_render.cpp need it. A backend writes down what is drawn
// and with which light; what a packet without an object gets is what the packet before it had, as in the engine.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
#define VERIFY(x) CHECK(x)
#define PROF_EVENT(...)
#define PROF_TAG(...)
#define PROF_CAT(...)
#define PROF_THREAD(...)
#define PIX_EVENT_CTX(...)
#define USE_DX11
#define R_R1 1
#define R_R2 2
#define R_R4 4
#define RENDER 4
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
#define xr_vector std::vector
inline u32 GetCurrentThreadId() { static std::atomic<u32> n{0}; thread_local u32 id = ++n; return id; }
#include "render_context_defs.h"
#include "ClaimedJobs.h"

// Tasks: at most g_threads at a time, or not before wait() (no worker was free)
inline int g_threads = 8; inline std::atomic<int> g_running{0};
struct xr_task_group
{
	std::vector<std::thread> threads; std::vector<std::function<void()>> late;
	template <class F> void run(const F& f)
	{
		if (g_running.load() >= g_threads - 1) { late.push_back(f); return; }
		++g_running; threads.emplace_back([f] { f(); --g_running; });
	}
	void wait() { for (auto& f : late) f(); late.clear(); for (auto& t : threads) t.join(); threads.clear(); }
	~xr_task_group() { CHECK(threads.empty() && late.empty()); }
};

struct Fmatrix { int id = -1; }; inline Fmatrix Fidentity;
enum { MT_NORMAL, MT_PROGRESSIVE, MT_TREE_ST, MT_TREE_PM, MT_SKELETON_GEOMDEF_ST, MT_SKELETON_GEOMDEF_PM, MT_PARTICLE_EFFECT };
struct Ros { int light; };
struct IRenderable { Ros* ros; Ros* renderable_ROS() { return ros; } };
struct Skeleton { std::mutex UCalc_Mutex; u32 frame = 0; int palette = 0; };
struct CBackend;
struct dxRender_Visual { u32 Type; int id; bool software = false; Skeleton* body = nullptr; };
struct CSkeletonX_ST : dxRender_Visual { bool uses_software_skinning() const { return software; } };
struct CSkeletonX_PM : dxRender_Visual { bool uses_software_skinning() const { return software; } };
struct CTexture { bool ready = true; bool can_bind_async() const { return ready; } };
struct Slot { CTexture* t; CTexture* _get() const { return t; } };
typedef std::map<int, Slot> STextureList;

struct Draw { int visual, light, targets; bool operator==(const Draw& o) const { return visual == o.visual && light == o.light && targets == o.targets; } };
struct CBackend
{
	struct { Fmatrix m_w, m_v, m_p, m_w_prev, m_v_prev, m_p_prev; } xforms;
	struct S { u32 calls = 0, constant_maps = 0; u64 constant_bytes = 0; } stat;
	u32 context_id = 99; int light = 0, targets = 0; std::thread::id user;
	std::vector<Draw> draws; inline static std::vector<Draw> screen; // what the immediate context has got, in order
	void set_xform_world(const Fmatrix&) {} void set_xform_view(const Fmatrix&) {} void set_xform_project(const Fmatrix&) {}
	void set_xform_world_prev(const Fmatrix&) {} void set_xform_view_prev(const Fmatrix&) {} void set_xform_project_prev(const Fmatrix&) {}
	void Invalidate() { light = 0; targets = 0; }
	void draw(int visual) { CHECK(!finished); Draw d{visual, light, targets}; if (context_id == 99) screen.push_back(d); else draws.push_back(d); ++stat.calls; stat.constant_maps += 2; stat.constant_bytes += 100; }
	bool finished = false; // closed by the thread that recorded it: nothing may be drawn or set any more
	void finish_recording() { CHECK(!finished && context_id != 99); finished = true; ++finished_lists; Invalidate(); } inline static std::atomic<u32> finished_lists{0};
	void submit() { finished = false; screen.insert(screen.end(), draws.begin(), draws.end()); draws.clear(); stat = {}; Invalidate(); }
	void discard() { CHECK(draws.empty()); Invalidate(); }
};

namespace R_dsgraph
{
	struct Item { IRenderable* pObject; dxRender_Visual* pVisual; };
	struct RenderPacket { u64 key; Item item; STextureList* pTextures; bool operator<(const RenderPacket& o) const { return key < o.key; } };
	typedef std::vector<RenderPacket> RenderQueue;
}
enum { SHADER_PASSES_MAX = 2 };
typedef std::array<std::array<R_dsgraph::RenderQueue, SHADER_PASSES_MAX>, 2> Queues;
