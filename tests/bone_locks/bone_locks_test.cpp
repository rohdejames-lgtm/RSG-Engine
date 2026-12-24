// mt_bones_no_wait: the bones task and four views at the same bodies. Every view gets them in its own order with the pose
// of this frame, each pose is worked out once, and skeletons with a track callback are asked as often as by the code before
#include <cstdint>
struct IKinematics; static int id_of(const IKinematics*);
#include "stand_in.h"
#include "renderable.inc"
static BOOL mt_calc_bones = 1; static xr_vector<SpatialSnapshot> spatialsSnapshot;
#ifdef OLD
int mt_bones_no_wait = 0;
#endif
static void bones_task()
{
#include "bones.inc"
}
struct View : IDSGraphManager
{
	std::vector<IRenderable*> seen; struct VisibleObject { IRenderable* renderable; bool bind; }; std::vector<VisibleObject> lstVisible; bool i_mask[1] = {true}; IRenderable* current = nullptr;
	struct Dbg { int dynamic_rendered = 0, dynamic_rendered_opt = 0, dynamic_rendered_noopt = 0; } counted, *dbg = &counted; bool opt_bucket = true; int objects = 0;
	struct CDSGraphManager { enum { fl_normal }; }; IDSGraphManager* dcast_IPortalTraverser() { return this; }
	void set_Object(IRenderable* r = nullptr) { if (r) { current = r; ++objects; } else current = nullptr; }
	void capture()
	{
#ifndef OLD
#include "capture_begin.inc"
#endif
		for (IRenderable* renderable : seen) for (int once = 0; once < 1; ++once)
		{
			const bool bind = true;
#include "capture_middle.inc"
		}
#ifndef OLD
#include "capture_end.inc"
#endif
	}
};
static std::vector<IKinematics> skeletons(240), spare(240);
static int id_of(const IKinematics* k) { return k >= &spare[0] && k < &spare[0] + spare.size() ? int(k - &spare[0]) + 5000 : int(k - &skeletons[0]); }
int main(int argc, char** argv)
{
	const bool time = argc > 1; IUpdateTracksCallback callback; std::mt19937 g(1);
	std::vector<IRenderVisual> visuals(240); std::vector<IRenderable> bodies(240);
	for (int i = 0; i < 240; ++i) { visuals[i].k = i % 17 == 3 ? nullptr : &skeletons[i]; skeletons[i].moves = i % 5 != 0; if (i % 23 == 1) skeletons[i].callback = &callback; bodies[i].renderable.visual = i % 31 == 7 ? nullptr : &visuals[i]; bodies[i].id = i; }
	work = time ? 60000 : 300; double all[2] = {}; uint64_t stood[2] = {}; const int frames = time ? 40 : 60;
#ifdef OLD
	const int switches = 1;
#else
	const int switches = 2;
#endif
	for (int mode : {1, 2}) for (int no_wait = 0; no_wait < switches; ++no_wait)
	{
		mt_calc_bones = mode; mt_bones_no_wait = no_wait; double ms = 0; waited = 0;
		for (int f = 0; f < frames; ++f)
		{
			++Device.dwTimeGlobal; for (auto& s : skeletons) s.computed = s.asked = s.tracks = 0;
			spatialsSnapshot.clear(); std::vector<int> order; for (int i = 0; i < 240; ++i) order.push_back(i); std::shuffle(order.begin(), order.end(), g);
			for (int i : order) if (bodies[i].renderable.visual && visuals[i].k) spatialsSnapshot.push_back({{&bodies[i]}, &bodies[i], visuals[i].k});
			View views[4]; for (int v = 0; v < 4; ++v) for (int i = 0; i < 240; ++i) if ((i * 7 + v) % 5) views[v].seen.push_back(&bodies[i]); // the views walk alike, as the spatial database gives it
			std::thread::id task; auto t0 = std::chrono::steady_clock::now(); double main_ms = 0;
			{
				std::vector<std::thread> t; t.emplace_back([&] { task = std::this_thread::get_id(); bones_task(); });
				for (int v = 1; v < 4; ++v) t.emplace_back([&, v] { views[v].capture(); });
				views[0].capture(); main_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); for (auto& x : t) x.join();
			}
			ms += main_ms;
			for (auto& v : views)
			{
				CHECK(v.drawn.size() == v.seen.size() && v.lstVisible.empty() && v.objects == int(v.seen.size()) && v.counted.dynamic_rendered_opt == v.objects && !v.current);
				for (size_t i = 0; i < v.seen.size(); ++i) { const int id = v.seen[i]->id; CHECK(v.drawn[i].first == id); CHECK(v.drawn[i].second == (!bodies[id].renderable.visual ? -2 : !visuals[id].k ? -1 : id * 1000 + int(Device.dwTimeGlobal))); }
			}
			for (auto& s : spatialsSnapshot)
			{
				const IKinematics& k = skeletons[s.pRenderable->id]; CHECK(k.computed == 1);
				if (k.callback && k.moves) { int seen = 1; for (auto& v : views) seen += std::count(v.seen.begin(), v.seen.end(), s.pRenderable); CHECK(k.tracks == seen); }
				else CHECK(k.tracks == k.moves);
			}
		}
		std::printf("mt_calc_bones %d, mt_bones_no_wait %d: ok", mode, no_wait);
		if (time) std::printf(", first view done after %.2f ms, all threads stood %.2f ms a frame", ms / frames, waited / 1000. / frames);
		std::printf("\n");
	}
}
