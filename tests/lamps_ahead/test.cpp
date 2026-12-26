#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <immintrin.h>
#include <memory>
#include <random>
#include <thread>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
#define VERIFY(x) CHECK(x)
#define PROF_EVENT(...)
#define PROF_TAG(...)
#define PROF_CAT(...)
#define PROF_THREAD(...)
#define USE_DX11
typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
#define xr_vector std::vector
#include "render_context_defs.h"
struct Fvector
{
	float x, y, z;
	Fvector& sub(const Fvector& a, const Fvector& b) { x = a.x - b.x; y = a.y - b.y; z = a.z - b.z; return *this; }
	float dotproduct(const Fvector& o) const { return x * o.x + y * o.y + z * o.z; }
	float magnitude() const { return std::sqrt(dotproduct(*this)); }
};
#include "lamp_view.inc"

// The engine around the line of lamps. A list knows its context and its number there
static std::thread::id render_thread;
static u32 GetCurrentThreadId() { return u32(std::hash<std::thread::id>()(std::this_thread::get_id())); }
static void Msg(const char*, ...) {}
namespace CPU { static u64 qpc_freq = 1; static u64 QPC() { return 0; } }
namespace frame_log { static bool on = false; }
struct CHW { static constexpr u32 IMM_CTX_ID = RenderContext::DeferredContextCount; };
struct List { u32 context, number; std::vector<int> lamps; };
static std::vector<int> played; static std::vector<u32> last_number(CHW::IMM_CTX_ID); static std::vector<u32> numbers(CHW::IMM_CTX_ID); static int lists_alive;
struct CBackend
{
	struct S { u32 calls = 0; } stat; u32 context_id = CHW::IMM_CTX_ID; std::vector<int> draws; std::thread::id user;
	struct Recording { List* list = nullptr; S stat; };
	void draw(int lamp) { CHECK(context_id < CHW::IMM_CTX_ID); draws.push_back(lamp); ++stat.calls; }
	void take_recording(Recording& r)
	{
		CHECK(!r.list && context_id < CHW::IMM_CTX_ID);
		r.stat = stat; if (stat.calls) r.list = new List{context_id, ++numbers[context_id], draws};
		draws.clear(); stat = {}; context_id = CHW::IMM_CTX_ID;
	}
	static void play_recording(Recording& r)
	{
		CHECK(std::this_thread::get_id() == render_thread);
		if (!r.list) return;
		CHECK(r.list->number == last_number[r.list->context] + 1); last_number[r.list->context] = r.list->number; // the order of recording
		played.insert(played.end(), r.list->lamps.begin(), r.list->lamps.end()); delete r.list; r.list = nullptr;
	}
};
struct CDSGraphManager { struct Casters { int lamp; }; CBackend cmd_list; u32 first_object = 0; bool dirty = false; std::atomic<int> users{0}; void clear_scene() { dirty = false; first_object = 0; } };
struct CDSGraphManagerPool
{
	enum GraphContextID : u32 { ContextImmediate, ContextSunCascade0, ContextSunCascade1, ContextSunCascade2, ContextAuxiliary, ContextLamp0,
		ContextLampLast = ContextLamp0 + RenderContext::DeferredContextCount - RenderContext::DetailContext - 1, ContextCount };
	static constexpr u32 WorkerContextCount = 4;
	CDSGraphManager c[ContextCount]; bool taken[ContextCount] = {};
	void allocate_shadow_context(GraphContextID i, u32, u32, const bool (&)[7], u32) { CHECK(!taken[i]); taken[i] = true; c[i].cmd_list.context_id = i - 1; }
	CDSGraphManager& get_context(GraphContextID i) { CHECK(taken[i]); return c[i]; }
	void release_context(GraphContextID i) { CHECK(taken[i] && c[i].cmd_list.context_id == CHW::IMM_CTX_ID && !c[i].dirty); taken[i] = false; }
};
static int g_threads = 8; static std::atomic<int> g_running{0};
struct xr_task_group // at most g_threads tasks at a time, the others not before wait()
{
	std::vector<std::thread> threads; std::vector<std::function<void()>> late;
	template <class F> void run(const F& f) { if (g_running.load() >= g_threads - 1) { late.push_back(f); return; } ++g_running; threads.emplace_back([f] { f(); --g_running; }); }
	void wait() { for (auto& f : late) f(); late.clear(); for (auto& t : threads) t.join(); threads.clear(); }
};
enum { STYPE_RENDERABLE = 1, STYPE_RENDERABLESHADOW = 2 };
struct light { struct { u16 smap_ID; } vis; int id; bool cold, empty, grass; };
struct CRender { static constexpr u32 PHASE_SMAP = 1; CDSGraphManagerPool DSGraphPool; xr_task_group lamp_tasks[RenderContext::LampTaskCount]; };
#include "r4_lamps_ahead.h"

static void line()
{
	std::mt19937 g(1); auto whole = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(g); };
	CRender r; size_t total = 0, elsewhere_total = 0;
	for (int round = 0; round < 3000; ++round)
	{
		g_threads = whole(1, 12);
		std::vector<light> lights(whole(2, 60)); u16 atlas = 0; int id = 0;
		for (light& l : lights) { l = {{atlas}, ++id, !whole(0, 9), !whole(0, 5), !whole(0, 9)}; if (!whole(0, 2)) ++atlas; }
		std::vector<LampsAhead::Lamp> lamps; for (light& l : lights) lamps.push_back({&l});
		std::atomic<int> elsewhere{0};
		const auto draw = [&](LampsAhead::Lamp& lamp, CDSGraphManagerPool::GraphContextID graph, bool ahead)
		{
			auto& c = r.DSGraphPool.get_context(graph); CHECK(c.users.fetch_add(1) == 0 && !c.dirty); c.dirty = true;
			volatile int work = 0; for (int i = lamp.source->id * 37 % 900; i > 0; --i) work = work + i;
			const bool can = !lamp.source->cold || !ahead;
			// What the recorder collected for a late lamp reaches the render thread, once
			if (!can) { CHECK(!lamp.casters); lamp.casters.reset(new CDSGraphManager::Casters{lamp.source->id}); }
			if (!ahead) { CHECK(lamp.casters && lamp.casters->lamp == lamp.source->id); lamp.casters.reset(); }
			if (!ahead) CHECK(std::this_thread::get_id() == render_thread);
			if (can && !lamp.source->empty) c.cmd_list.draw(lamp.source->id);
			lamp.casts = can && !lamp.source->empty; lamp.grass_left = can && ahead && lamp.source->grass && lamp.casts;
			elsewhere += std::this_thread::get_id() != render_thread; c.users.fetch_sub(1);
			return can;
		};
		const auto grass = [](light* l, CDSGraphManager& c) { c.cmd_list.draw(-l->id); };
		{
			LampsAhead ahead(r, lamps); ahead.start(draw);
			for (u32 first = 0, count; first < lamps.size(); first += count)
			{
				for (count = 1; first + count < lamps.size() && lights[first + count].vis.smap_ID == lights[first].vis.smap_ID; ++count) {}
				played.clear(); ahead.play(first, count, draw, grass);
				std::vector<int> want;
				for (u32 i = first; i < first + count; ++i)
				{
					CHECK(lamps[i].casts == !lights[i].empty);
					if (lights[i].empty) continue;
					want.push_back(lights[i].id); if (lights[i].grass && !lights[i].cold) want.push_back(-lights[i].id);
				}
				std::sort(want.begin(), want.end()); std::sort(played.begin(), played.end()); CHECK(want == played); total += want.size();
			}
			ahead.finish();
		}
		elsewhere_total += elsewhere;
	}
	std::printf("line: %zu shadow maps in their atlas, lists in the order of their context, %zu lamps on other threads\n", total, elsewhere_total);
	CHECK(elsewhere_total);
}

static void view()
{
	std::mt19937 g(2); std::uniform_real_distribution<float> u(-1.f, 1.f); auto pos = [&] { return u(g) * .5f + .5f; };
	size_t out = 0, all = 0, needless = 0;
	auto unit = [&] { Fvector v; do v = {u(g), u(g), u(g)}; while (v.magnitude() > 1.f || v.magnitude() < .1f); const float m = v.magnitude(); return Fvector{v.x / m, v.y / m, v.z / m}; };
	for (int round = 0; round < 200000; ++round)
	{
		// Camera in the origin of its own axes: right, up, forward
		const Fvector f = unit(); Fvector a = unit(); const float p = a.dotproduct(f); a = {a.x - f.x * p, a.y - f.y * p, a.z - f.z * p};
		const float m = a.magnitude(); if (m < .1f) continue; a = {a.x / m, a.y / m, a.z / m};
		const Fvector b = {f.y * a.z - f.z * a.y, f.z * a.x - f.x * a.z, f.x * a.y - f.y * a.x}, eye = {u(g) * 50, u(g) * 50, u(g) * 50};
		LampView v; v.on = true; const float ha = .3f + pos() * .6f, hb = .2f + pos() * .5f;
		auto side = [&](const Fvector& s, float h, float sign) { const float c = std::cos(h), n = std::sin(h); return Fvector{s.x * c * sign - f.x * n, s.y * c * sign - f.y * n, s.z * c * sign - f.z * n}; };
		v.n[0] = side(a, ha, 1); v.n[1] = side(a, ha, -1); v.n[2] = side(b, hb, 1); v.n[3] = side(b, hb, -1); v.n[4] = {-f.x, -f.y, -f.z};
		for (u32 i = 0; i < 5; ++i) v.d[i] = -v.n[i].dotproduct(eye);
		const float range = 5 + pos() * 30, R = .3f + pos() * 3;
		v.light = {eye.x + u(g) * 40, eye.y + u(g) * 40, eye.z + u(g) * 40}; v.reach = 2 * range;
		const Fvector P = {v.light.x + u(g) * range, v.light.y + u(g) * range, v.light.z + u(g) * range};
		++all;
		const bool outside = v.outside(P, R); out += outside; bool seen = false;
		for (int k = 0; k < 60 && !(seen && !outside); ++k)
		{
			const Fvector d = unit(); const float r = R * pos(); const Fvector s = {P.x + d.x * r - v.light.x, P.y + d.y * r - v.light.y, P.z + d.z * r - v.light.z};
			const float end = std::max(1.f, v.reach / s.magnitude()), t = k % 3 == 0 ? 1.f : k % 3 == 1 ? end : 1.f + pos() * (end - 1.f);
			const Fvector q = {v.light.x + s.x * t, v.light.y + s.y * t, v.light.z + s.z * t}; bool inside = true;
			for (u32 i = 0; i < 5; ++i) inside &= v.n[i].dotproduct(q) + v.d[i] <= .99f; // a metre around the view
			seen |= inside;
		}
		CHECK(!(outside && seen)); needless += !outside && !seen;
	}
	std::printf("view: %zu of %zu casters left out, no point of their shadows in the view; %zu more had none either\n", out, all, needless);
	CHECK(out > all / 10);
}
int main() { render_thread = std::this_thread::get_id(); line(); view(); }
