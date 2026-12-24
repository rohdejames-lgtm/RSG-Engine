#include "stdafx.h"
#include "WallmarksEngine.h"

float r_ssaDISCARD = .00001f, ps_r__WallmarkTTL = 50, ps_r__WallmarkSHIFT = 0, ps_r__WallmarkSHIFT_V = 0;
int ps_r2_mt_wallmarks = 0;
static const int Shaders = 5;

struct Frame { std::vector<Draw> draws; u32 s, d, t; };

// still: nobody moves and no mark is replaced, which the code before this change could not cope with
static std::vector<Frame> play(bool on, bool late, bool other_thread, bool still = false)
{
	ps_r2_mt_wallmarks = on; g_late_tasks = late; render_thread = std::this_thread::get_id();
	Shader shaders[Shaders]; for (int i = 0; i < Shaders; ++i) shaders[i].id = i;
	std::vector<Frame> frames;
	{
		CWallmarksEngine engine; CKinematics bodies[3]; intrusive_ptr<CSkeletonWallmark> last; unsigned seed = 7;
		auto rnd = [&](int n) { return int(rand_r(&seed) % n); };
		auto& model = level.ObjectSpace.model;
		std::atomic<bool> stop{false}; std::thread adder;
		auto add = [&](unsigned& r) { CDB::TRI* t = &model.tris[rand_r(&r) % 4000]; engine.AddStaticWallmark(t, model.verts.data(), model.verts[t->verts[0]], ref_shader(&shaders[rand_r(&r) % Shaders]), .4f, 5.f, false, 0.f); };
		if (other_thread) adder = std::thread([&] { unsigned r = 99; while (!stop) { add(r); std::this_thread::yield(); } });
		for (int f = 0; f < 60; ++f)
		{
			Device.fTimeGlobal = f * .1f; Device.dwFrame = f; Device.vCameraPosition.set(float(f), 2, 0);
			if (!other_thread) engine.UpdateWallmarks(); // by contract not beside an adder
			for (int i = 0; i < 12; ++i) add(seed);
			// the dense patch at the end of the model: far more triangles than one lock of the stream takes
			if (f == 5) engine.AddStaticWallmark(&model.tris[4000], model.verts.data(), model.verts[model.tris[4000].verts[0]], ref_shader(&shaders[1]), 1.f, 100.f, false, 0.f);
			for (int i = 0; i < 4; ++i)
			{
				const u32 faces = rnd(40) ? 1 + rnd(60) : 20000;
				const int body = rnd(3), throws = rnd(8) ? -1 : rnd(int(faces)); const float x = float(rnd(100) - 50); const ref_shader shader(&shaders[rnd(Shaders)]);
				last = intrusive_ptr<CSkeletonWallmark>(new CSkeletonWallmark(&bodies[body], shader, faces, throws, {{x, 0, 0}, 1.f}, Device.fTimeGlobal, 3.f));
				engine.AddSkeletonWallmark(last);
			}
			if (!still && f % 7 == 3) last->m_Replaced = true; // a new mark at the same place
			if (!still) bodies[f % 3].at = float(rnd(60) - 30); // seen or not, it moves on
			if (f % 20 == 19) engine.RemoveSkeletonWallmarksFromObject(&bodies[rnd(3)]);
			draws.clear();
#ifndef OLD
			engine.StartGather();
#endif
			if (f % 3 == 0) std::this_thread::sleep_for(std::chrono::microseconds(500));
			engine.Render();
			frames.push_back({draws, statistic.RenderDUMP_WMS_Count, statistic.RenderDUMP_WMD_Count, statistic.RenderDUMP_WMT_Count});
		}
		stop = true; if (adder.joinable()) adder.join();
	}
	for (auto& s : shaders) CHECK(!s.refs);
	return frames;
}

// A mark whose body was out of view for a while, and one that a new mark has replaced
static bool moved_and_replaced()
{
	ps_r2_mt_wallmarks = 0; render_thread = std::this_thread::get_id(); Device.fTimeGlobal = 0; Device.vCameraPosition.set(0, 2, 0);
	Shader shader; shader.id = 1;
	{
		CWallmarksEngine engine; CKinematics body;
		intrusive_ptr<CSkeletonWallmark> mark(new CSkeletonWallmark(&body, ref_shader(&shader), 2, -1, {{0, 0, 0}, 1.f}, 0.f, 3.f));
		engine.AddSkeletonWallmark(mark);
		const auto seen = [&] { draws.clear(); engine.Render(); return draws.size() == 1; };
		CHECK(seen());
		body.at = -100; if (seen()) return false; // the frustum of the test ends at -40
		body.at = 5; if (!seen()) return false;
		mark->m_Replaced = true; if (seen()) return false;
		CHECK(mark.p.use_count() == 2); engine.UpdateWallmarks(); CHECK(mark.p.use_count() == 1);
	}
	CHECK(!shader.refs);
	return true;
}

int main(int argc, char** argv)
{
	auto& model = level.ObjectSpace.model;
	auto tri = [&](float x, float z) { u32 n = u32(model.verts.size()); model.verts.push_back({x, 0, z}); model.verts.push_back({x, 0, z + .1f}); model.verts.push_back({x + .1f, 0, z}); model.tris.push_back({{n, n + 1, n + 2}, 0}); };
	for (int i = 0; i < 4000; ++i) tri(float(i % 100 - 50), float(i / 100));
	for (int i = 0; i < 20000; ++i) tri(20 + (i % 150) * .01f, 200 + (i / 150) * .01f);

	if (argc > 1) // for run.sh to compare with the old file
	{
		size_t hash = 0, count = 0;
		for (const Frame& f : play(false, false, false, true)) for (const Draw& d : f.draws) { ++count; hash = hash * 31 + std::hash<std::string>()(d.bytes) + d.shader * 7 + d.cull; }
		printf("%zu draws, hash %zx\n", count, hash);
		return 0;
	}
	const bool repaired = moved_and_replaced();
#ifdef OLD
	printf(repaired ? "the old code keeps the mark of a moved body\n" : "the old code loses the mark of a moved body\n");
	return 0;
#endif
	CHECK(repaired);
	const auto off = play(false, false, false);
	size_t n = 0, vertices = 0, biggest = 0;
	for (bool late : {false, true})
	{
		const auto on = play(true, late, false);
		for (size_t f = 0; f < off.size(); ++f)
		{
			CHECK(off[f].draws == on[f].draws);
			CHECK(off[f].s == on[f].s && off[f].d == on[f].d && off[f].t == on[f].t);
			for (auto& d : on[f].draws) { ++n; vertices += d.bytes.size() / sizeof(FVF::LIT); biggest = std::max(biggest, d.bytes.size() / sizeof(FVF::LIT)); }
		}
	}
	CHECK(biggest == 1024 * 16 * 3);
	play(true, false, true);
	printf("same draws with the switch off and on: %zu draws, %zu vertices; marks added by another thread meanwhile: ok\n", n, vertices);
}
