// r2_mt_render_dynamic: the real r4_scene.h must send the same draws in the same order, with one and with several contexts
#include "stand_in.h"
struct CDSGraphManager
{
	struct { Queues mapStaticPasses, mapDynamicPasses; } RGraph;
	CBackend& cmd_list; std::set<dxRender_Visual*> m_static_seen; bool mask = false; std::vector<Draw> mask_draws;
	explicit CDSGraphManager(CBackend& c) : cmd_list(c) {}
	bool bus_mask_runs() const { return mask; } void r_dsgraph_bus_keep_xforms() {}
	static void sort_render_queue(R_dsgraph::RenderQueue& q) { std::sort(q.begin(), q.end()); }
	static void render_queue_range(CBackend& c, const R_dsgraph::RenderPacket* p, u32 n, u32, bool fixed)
	{
		for (u32 i = 0; i < n; ++i)
		{
			if (!fixed) if (IRenderable* o = p[i].item.pObject; o && o->renderable_ROS()) c.light = o->renderable_ROS()->light;
			if (Skeleton* s = p[i].item.pVisual->body) { std::lock_guard<std::mutex> g(s->UCalc_Mutex); if (s->frame != 1) { s->frame = 1; ++s->palette; } }
			for (volatile int spin = 0; spin < 200; spin = spin + 1) {}
			c.draw(p[i].item.pVisual->id);
		}
	}
	void all(Queues& q, u32 pr, bool fixed, bool clear) { for (auto& p : q[pr]) { if (p.empty()) continue; sort_render_queue(p); render_queue_range(cmd_list, p.data(), u32(p.size()), 0, fixed); if (clear) p.clear(); } }
	void r_dsgraph_render_static(u32 pr) { all(RGraph.mapStaticPasses, pr, true, true); }
	void r_dsgraph_render_dynamic(u32 pr, bool clear) { all(RGraph.mapDynamicPasses, pr, false, clear); }
};
struct CRender
{
	enum { PHASE_NORMAL }; struct { bool mt_render = true; } o;
	struct T { void bind_scene_targets(CBackend& c) { c.targets = 7; } } target, *Target = &target;
	CBackend immediate; CDSGraphManager GMBase{immediate};
	CBackend scene_static_cmd_lists[RenderContext::SceneStaticCount]; xr_task_group scene_static_tasks[RenderContext::SceneStaticCount];
#ifdef OLD
	CBackend scene_dynamic_cmd_list;
#else
	CBackend scene_dynamic_cmd_lists[RenderContext::SceneDynamicCount]; xr_task_group scene_dynamic_tasks[RenderContext::SceneDynamicCount - 1]; ClaimedJobs scene_dynamic_jobs;
#endif
	void rmNormal(CBackend&) {}
};
#include <chrono>
typedef const char* LPCSTR; static struct { u32 dwFrame = 0; } Device; namespace frame_log { static bool on = false; }
namespace CPU { static const u64 qpc_freq = 1000000000; static u64 QPC() { return std::chrono::steady_clock::now().time_since_epoch().count(); } }
struct Line { std::string way; double frames, pass, thread, record, longest, play, draws, lists, maps, kb; }; static std::vector<Line> lines;
static u32 no_list = 0; static void Msg(LPCSTR, u32 frames, u32 few, u32 soft, u32 other, u32 cold) { CHECK(frames && frames == few + soft + other + cold); no_list += frames; }
static void Msg(LPCSTR, LPCSTR way, u32 frames, double pass, double thread, double record, double longest, double play, double draws, double lists, double maps, double kb) { lines.push_back({way, double(frames), pass, thread, record, longest, play, draws, lists, maps, kb}); }
#include "r4_scene.h"
int ps_r2_mt_render_static = 1, ps_r2_mt_render_dynamic = 0, ps_r2_mt_finish_lists = 0;

static u32 lists; // command lists with moving things in the last frame
static std::vector<Draw> frame(unsigned seed)
{
	std::mt19937 g(seed); auto whole = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(g); };
	std::vector<std::unique_ptr<dxRender_Visual>> visuals; std::vector<std::unique_ptr<Skeleton>> bodies; std::vector<Ros> ros(300); std::vector<IRenderable> objects(300);
	STextureList textures[9]; CTexture warm, cold; cold.ready = false; for (int i = 0; i < 9; ++i) textures[i][0] = {i == 8 && seed % 5 == 0 ? &cold : &warm};
	CRender r; r.immediate.targets = 7; auto& graph = r.GMBase; graph.mask = seed % 3 == 0;
	int id = 0; auto visual = [&](u32 type) { visuals.emplace_back(new dxRender_Visual{type, id++}); return visuals.back().get(); };
	for (int n = whole(0, 5) ? whole(256, 3000) : whole(0, 255); n; --n) graph.RGraph.mapStaticPasses[0][0].push_back({u64(whole(0, 60)), {nullptr, visual(MT_NORMAL)}, &textures[whole(0, 7)]});
	for (int n = whole(0, 3) ? 0 : 40; n; --n) graph.RGraph.mapStaticPasses[0][1].push_back({u64(whole(0, 60)), {nullptr, visual(MT_NORMAL)}, &textures[0]});
	for (int o = 0, n = whole(0, 299); o < n; ++o)
	{
		ros[o].light = 1000 + o; objects[o].ros = whole(0, 5) ? &ros[o] : nullptr; bodies.emplace_back(new Skeleton);
		for (int part = whole(1, 6); part; --part)
		{
			auto* v = visual(whole(0, 1) ? MT_SKELETON_GEOMDEF_ST : MT_SKELETON_GEOMDEF_PM); v->body = bodies.back().get(); const u64 key = u64(whole(0, 400)); const int t = whole(0, 8);
			if (seed % 11 == 0 && o == 5) v->software = true;
			IRenderable* owner = whole(0, 9) ? &objects[o] : nullptr;
			graph.RGraph.mapDynamicPasses[0][0].push_back({key, {owner, v}, &textures[t]}); if (!whole(0, 7)) graph.RGraph.mapDynamicPasses[0][1].push_back({key, {owner, v}, &textures[t]});
		}
	}
	const Queues before = graph.RGraph.mapDynamicPasses; CBackend::screen.clear();
	MainScenePass(r).render();
	size_t left = 0, was = 0; for (int p = 0; p < 2; ++p) left += graph.RGraph.mapDynamicPasses[0][p].size(), was += before[0][p].size();
	CHECK(left == (graph.mask ? was : 0));
	for (auto& b : bodies) CHECK(b->palette == (b->frame ? 1 : 0));
#ifndef OLD
	lists = 0; for (int c = 0; c < int(RenderContext::SceneDynamicCount); ++c) lists += r.scene_dynamic_cmd_lists[c].context_id == RenderContext::SceneDynamicFirst + c;
#endif
	return CBackend::screen;
}
int main(int argc, char**)
{
	if (argc > 1) { size_t h = 0, n = 0; for (unsigned s = 0; s < 120; ++s) for (const Draw& d : frame(s)) h = h * 1000003 + d.visual * 31 + d.light * 7 + d.targets, ++n; std::printf("%zu draws, hash %zx\n", n, h); return 0; }
	size_t draws = 0, split = 0, alone = 0;
	for (unsigned s = 0; s < 120; ++s)
	{
		ps_r2_mt_render_dynamic = 0; g_threads = 8; const auto one = frame(s); CHECK(lists <= 1);
		ps_r2_mt_render_dynamic = 1;
		ps_r2_mt_render_dynamic = 2; CHECK(frame(s) == one && !lists); ps_r2_mt_render_dynamic = 1;
		for (int threads : {1, 2, 4, 8}) { g_threads = threads; CHECK(frame(s) == one); split += lists > 1; draws += one.size(); }
#ifndef OLD
		// lists closed by the workers; and without static meshes on workers
		const u32 closed = CBackend::finished_lists; CHECK(!closed || s); ps_r2_mt_finish_lists = 1;
		for (int way : {0, 1}) for (int apart : {0, 1}) for (int threads : {1, 8}) { ps_r2_mt_render_dynamic = way; ps_r2_mt_render_static = apart; g_threads = threads; CHECK(frame(s) == one); alone += lists > 1 && !apart; }
		ps_r2_mt_finish_lists = 0; ps_r2_mt_render_static = 1; g_threads = 8;
#endif
	}
#ifndef OLD
	// 3: the three ways in turn, the same bodies in each, and a line for each way in the log
	ps_r2_mt_render_dynamic = 3; frame_log::on = true; for (u32 f = 0; f < 2700; ++f) { Device.dwFrame = f; const unsigned s = 7 + f / 90 * 3; // every third frame draws the same scene
		 if (f % 3 == 0) { ps_r2_mt_render_dynamic = 2; frame_log::on = false; static std::vector<Draw> direct; direct = frame(s); ps_r2_mt_render_dynamic = 3; frame_log::on = true; CHECK(frame(s) == direct); } else frame(s); }
	CHECK(lines.size() >= 2 && lines.back().way == "no list"); double frames = 0; for (auto& l : lines) { frames += l.frames; CHECK(l.maps == 2 * l.draws && std::abs(l.kb - l.draws * 100 / 1024) < .1 && l.pass >= l.thread && l.longest <= l.record && (l.way == "no list") == (l.lists == 0)); CHECK(l.frames == 300 && l.draws == lines[&l - &lines[0] - (&l - &lines[0]) % 3].draws); }
	CHECK(frames >= 900); if (argc == 1) for (auto& l : lines) std::printf("  log, %s: %.0f frames, %.0f draws, %.1f lists\n", l.way.c_str(), l.frames, l.draws, l.lists);
#endif
#ifndef OLD
	CHECK(alone > 20 && CBackend::finished_lists > 500 && no_list); std::printf("%u lists closed where they were recorded, %zu frames in several lists without level meshes on workers\n", CBackend::finished_lists.load(), alone);
#endif
	CHECK(split > 100); std::printf("moving things in several lists in %zu of 480 frames: %zu draws in the same order with the same light\n", split, draws);
}
