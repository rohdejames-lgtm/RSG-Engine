// r2_mt_lamp_casters with r2_mt_calculate_lights, whatever r2_mt_render_dynamic is: the lamp part of lights_render.cpp, cut out by run.sh, must record the same
// draws into the same place of the atlas, and leave to the render thread what belongs to it
#include "stand_in.h"
static std::thread::id render_thread; static std::atomic<size_t> elsewhere{0}; // draws recorded by a task
struct CObject; struct CSector {};
struct Rect { int id; };
struct Sorted { std::vector<int> Sorted; };
struct Graphs { Queues mapStaticPasses, mapDynamicPasses; struct Sorted mapStaticSorted, mapDynamicSorted; template <bool> void clear_static() { mapStaticPasses = {}; } };
struct CDSGraphManager
{
	Graphs RGraph; CBackend cmd_list; int phase = 0; struct { bool culled = false; } lamp_view; void r_dsgraph_render_lamp_static() { r_dsgraph_render_static(0, false); } struct light* current = nullptr;
	int get_phase() { return phase; }
	void traverse(CSector*, int, int, struct light*); void r_dsgraph_capture_static(); void r_dsgraph_capture_dynamic(CObject*);
	bool can_record_async() const { for (auto* qs : {&RGraph.mapStaticPasses, &RGraph.mapDynamicPasses}) for (auto& a : *qs) for (auto& q : a) for (auto& p : q) if (p.item.pVisual->software || !p.pTextures->at(0).t->ready) return false; return true; }
	void all(Queues& q, u32 pr, bool clear) { for (auto& p : q[pr]) { std::stable_sort(p.begin(), p.end()); for (auto& x : p) { if (x.item.pVisual->software || !x.pTextures->at(0).t->ready) CHECK(std::this_thread::get_id() == render_thread); cmd_list.draw(x.item.pVisual->id); elsewhere += std::this_thread::get_id() != render_thread; } if (clear) p.clear(); } }
	void r_dsgraph_render_static(u32 pr, bool clear) { all(RGraph.mapStaticPasses, pr, clear); }
	void r_dsgraph_render_dynamic(u32 pr, bool clear) { all(RGraph.mapDynamicPasses, pr, clear); }
	void r_dsgraph_render_sorted() { for (int v : RGraph.mapDynamicSorted.Sorted) cmd_list.draw(v); }
	void clear_scene() { RGraph = {}; }
};
struct light
{
	struct { u32 size = 0, posX = 0, posY = 0; int frustum = 0; light* combine = nullptr; bool transluent = false; int view = 0, project = 0; } X_S; struct { decltype(X_S) S; } X;
	struct { struct { int sector = 0; } spatial; } comp, *SpatialComponent = &comp; int position = 0; std::vector<CObject*> decor_object; CObject* ignore_object = nullptr;
	u32 m_moving_frames = 0; CDSGraphManager GMLight; struct { bool bShadow = true, bVolumetric = false; } flags; bool grass = false; Graphs stat, dyn; int id = 0;
};
struct CObject { bool gone = false; int id = 0; std::vector<R_dsgraph::RenderPacket> parts; bool getDestroy() { return gone; } void renderable_Render_safed(CDSGraphManager* g) { for (auto& p : parts) g->RGraph.mapDynamicPasses[0][0].push_back(p); } };
void CDSGraphManager::traverse(CSector*, int, int, light* L) { current = L; }
void CDSGraphManager::r_dsgraph_capture_static() { RGraph.mapStaticPasses = current->stat.mapStaticPasses; }
void CDSGraphManager::r_dsgraph_capture_dynamic(CObject*) { RGraph.mapDynamicPasses = current->dyn.mapDynamicPasses; RGraph.mapDynamicSorted = current->dyn.mapDynamicSorted; }
#undef VERIFY
#define VERIFY(x)
static constexpr u32 StaticCacheWarmupFrames = 32; enum { R2FLAG_VOLUMETRIC_LIGHTS };
static struct { bool test(int) { return true; } } ps_r2_ls_flags; static bool check_grass_shadow(light* L, int) { return L->grass; }
struct CDSGraphManagerPool { enum GraphContextID : u32 { First }; static constexpr u32 WorkerContextCount = 4; CDSGraphManager c[4]; CDSGraphManager& get_context(GraphContextID i) { return c[i]; } };
int ps_r2_mt_calculate_lights = 1, ps_r2_mt_render_dynamic = 0, ps_r2_mt_lamp_casters = 0;
struct DetailsStub { bool dtSlots = true; void Render(CBackend& c, int, float, light* L, void*) { CHECK(std::this_thread::get_id() == render_thread); c.draw(-1000 - L->id); } };
struct CRender
{
	struct { bool mt_calculate = true, mt_render = true; } o; struct { u32 s_merged = 0, s_finalclip = 0; } stats; CDSGraphManagerPool DSGraphPool; int ViewBase = 0; DetailsStub d, *Details = &d;
	struct T { void phase_smap_spot(CBackend& c, light* L) { c.targets = L->id; } void phase_smap_spot_tsh(CBackend& c, light* L) { CHECK(std::this_thread::get_id() == render_thread); c.targets = 1000 + L->id; } } t, *Target = &t;
	std::vector<light*> render(std::vector<light*> source, u32 batch_size);
};
#define set_xform_view(x) set_xform_view(Fidentity)
#define set_xform_project(x) set_xform_project(Fidentity)
#include "structs.inc"
static void begin_lamp_view(decltype(CDSGraphManager::lamp_view)&, const light&, int) {}
std::vector<light*> CRender::render(std::vector<light*> source, u32 batch_size)
{
	static std::vector<light*> L_spot_s; L_spot_s.clear();
#include "lamps.inc"
	while (!source.empty())
	{
		light* L = source.back(); source.pop_back();
		lights_queue[lights_count] = {L, CDSGraphManagerPool::GraphContextID(lights_count), false, L->id % 4 == 0};
		if (++lights_count == batch_size) flush_lights();
	}
	flush_lights();
	return L_spot_s;
}
struct Result { std::map<int, std::vector<int>> drawn; std::vector<int> lit; u32 merged, clipped; std::vector<bool> translucent; bool operator==(const Result& r) const { return drawn == r.drawn && lit == r.lit && merged == r.merged && clipped == r.clipped && translucent == r.translucent; } };
static Result play(unsigned seed)
{
	std::mt19937 g(seed); auto whole = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(g); };
	std::vector<std::unique_ptr<dxRender_Visual>> visuals; CTexture warm, cold; cold.ready = false; STextureList ok, late; ok[0] = {&warm}; late[0] = {&cold}; int id = 0;
	auto packet = [&](int rare) { visuals.emplace_back(new dxRender_Visual{MT_NORMAL, id++, whole(0, rare) == 0}); return R_dsgraph::RenderPacket{u64(whole(0, 20)), {nullptr, visuals.back().get()}, whole(0, rare) ? &ok : &late}; };
	std::vector<std::unique_ptr<light>> lamps; std::vector<light*> source; CObject decor; for (int i = 0; i < 5; ++i) decor.parts.push_back(packet(1000));
	for (int i = 0, n = whole(1, 14); i < n; ++i)
	{
		lamps.emplace_back(new light); light& L = *lamps.back(); L.id = i + 1; L.X.S.combine = &L; source.push_back(&L); L.grass = !whole(0, 7); L.flags.bVolumetric = !whole(0, 3); L.m_moving_frames = whole(0, 1) ? 40 : 3;
		if (whole(0, 4)) for (int k = whole(0, 30); k; --k) L.stat.mapStaticPasses[0][0].push_back(packet(400));
		if (whole(0, 4)) for (int k = whole(0, 30); k; --k) L.dyn.mapDynamicPasses[0][whole(0, 5) == 0].push_back(packet(200));
		if (!whole(0, 7)) L.dyn.mapDynamicPasses[1][0].push_back(packet(400)); if (!whole(0, 7)) L.dyn.mapDynamicSorted.Sorted.push_back(id++);
		if (L.m_moving_frames == 40) L.GMLight.RGraph.mapStaticPasses = L.stat.mapStaticPasses; if (!whole(0, 7)) L.decor_object.push_back(&decor);
	}
	CRender r; for (u32 i = 0; i < 4; ++i) r.DSGraphPool.c[i].cmd_list.context_id = i;
	Result out; for (light* L : r.render(source, 4)) out.lit.push_back(L->id);
	for (auto& c : r.DSGraphPool.c) for (const Draw& d : c.cmd_list.draws) out.drawn[d.targets].push_back(d.visual);
	out.merged = r.stats.s_merged; out.clipped = r.stats.s_finalclip; for (auto& L : lamps) out.translucent.push_back(L->X.S.transluent);
	return out;
}
int main(int argc, char**)
{
	render_thread = std::this_thread::get_id();
	if (argc > 1) { size_t h = 0, n = 0; for (unsigned s = 0; s < 200; ++s) { Result r = play(s); for (auto& [lamp, v] : r.drawn) for (int x : v) h = h * 1000003 + lamp * 31 + x, ++n; for (int l : r.lit) h = h * 31 + l; h = h * 31 + r.merged * 7 + r.clipped; for (bool b : r.translucent) h = h * 2 + b; } std::printf("%zu draws, hash %zx\n", n, h); return 0; }
	size_t draws = 0, ahead_draws = 0;
	for (unsigned s = 0; s < 200; ++s)
	{
		ps_r2_mt_calculate_lights = 0; ps_r2_mt_render_dynamic = 0; const Result one = play(s);
		ps_r2_mt_calculate_lights = 1;
		for (int ahead : {0, 1, 2, 3}) for (int threads : {1, 2, 8}) { ps_r2_mt_render_dynamic = ahead & 1; ps_r2_mt_lamp_casters = ahead >> 1; g_threads = threads; elsewhere = 0; CHECK(play(s) == one); CHECK(ahead >= 2 || !elsewhere); ahead_draws += threads == 8 ? elsewhere.load() : 0; }
		ps_r2_mt_lamp_casters = 0;
		for (auto& l : one.drawn) draws += l.second.size();
	}
	CHECK(ahead_draws > draws / 4); std::printf("lamps: %zu shadow draws the same, %zu of them recorded in the tasks of the lamps\n", draws, ahead_draws);
}
