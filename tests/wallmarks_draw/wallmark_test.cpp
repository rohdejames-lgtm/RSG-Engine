#include "stdafx.h"
#include "WallmarksEngine.h"

float r_ssaDISCARD = .00001f, ps_r__WallmarkTTL = 50, ps_r__WallmarkSHIFT = 0, ps_r__WallmarkSHIFT_V = 0;
int ps_r2_mt_wallmarks = 0, ps_r2_mt_wallmarks_parts = 0, ps_r2_wallmarks_direct = 0, ps_r2_wallmarks_indexed = 0, ps_r2_wallmarks_seen_bodies = 1;
int ps_r2_wallmarks_when_due = 1;
int ps_r2_body_marks_wait = 0; // the draws are compared with the old code: set where it is tested
static bool g_throws = true, g_switching = false;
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
				const u32 faces = rnd(40) ? 1 + rnd(60) : rnd(2) ? 20000 : 30000; // more corners than 16 bits hold
				const int body = rnd(3), throws = rnd(8) ? -1 : g_throws ? rnd(int(faces)) : (rnd(int(faces)), -1); const float x = float(rnd(100) - 50); const ref_shader shader(&shaders[rnd(Shaders)]);
				last = intrusive_ptr<CSkeletonWallmark>(new CSkeletonWallmark(&bodies[body], shader, faces, throws, {{x, 0, 0}, 1.f}, Device.fTimeGlobal, 3.f));
				engine.AddSkeletonWallmark(last);
			}
			if (!still && f % 7 == 3) last->m_Replaced = true; // a new mark at the same place
			if (!still) bodies[f % 3].at = float(rnd(60) - 30); // seen or not, it moves on
			if (f % 20 == 19) engine.RemoveSkeletonWallmarksFromObject(&bodies[rnd(3)]);
			draws.clear();
#ifndef OLD
			if (g_switching) { ps_r2_wallmarks_indexed = f / 3 % 2; ps_r2_wallmarks_direct = f % 5 != 4; }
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

#ifndef OLD
// All triangles of a frame, whatever draws they are in: the parts cut the draws elsewhere
static std::vector<Draw> joined(const std::vector<Draw>& draws)
{
	std::vector<Draw> all;
	for (const Draw& d : draws)
		if (!all.empty() && all.back().shader == d.shader && all.back().cull == d.cull) all.back().bytes += d.bytes; else all.push_back(d);
	return all;
}

// r2_mt_wallmarks_parts, r2_wallmarks_direct and r2_wallmarks_indexed: the same triangles in the same order
static void parts_and_indices()
{
	g_throws = false;
	const auto plain = play(false, false, false);
	size_t bytes[2] = {};
	for (int mode = 0; mode < 4; ++mode)
		for (bool late : {false, true})
		{
			ps_r2_mt_wallmarks_parts = 1; ps_r2_wallmarks_direct = mode > 0; ps_r2_wallmarks_indexed = mode == 2; g_switching = mode == 3;
			RCache.read_bytes = 0;
			const auto now = play(true, late, false);
			for (size_t f = 0; f < plain.size(); ++f)
				CHECK(joined(plain[f].draws) == joined(now[f].draws) && plain[f].s == now[f].s && plain[f].d == now[f].d && plain[f].t == now[f].t);
			if (mode == 1 || mode == 2) bytes[mode - 1] = RCache.read_bytes;
			CHECK(!g_buffers);
		}
	CHECK(bytes[1] < bytes[0]);
	g_throws = true;
	for (g_switching = false; ; g_switching = true) { ps_r2_wallmarks_direct = ps_r2_wallmarks_indexed = 1; play(true, false, true); if (g_switching) break; }
	CHECK(!g_buffers);
	g_switching = false; ps_r2_mt_wallmarks_parts = ps_r2_wallmarks_direct = ps_r2_wallmarks_indexed = 0;
	printf("in parts, direct and indexed: same triangles, %zu MB read instead of %zu\n", bytes[1] >> 20, bytes[0] >> 20);
}
#endif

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
		body.seen = false; if (seen() != !ps_r2_wallmarks_seen_bodies) return false;
		body.seen = true;
		mark->m_Replaced = true; if (seen()) return false;
		CHECK(mark.p.use_count() == 2); engine.UpdateWallmarks(); CHECK(mark.p.use_count() == 1);
	}
	CHECK(!shader.refs);
	return true;
}

// r2_body_marks_wait: a mark on a body whose time is over goes within half a second, with 0 in the same frame, and
// at once when the clock went back
static void body_marks_wait()
{
	ps_r2_mt_wallmarks = 0; render_thread = std::this_thread::get_id(); Device.vCameraPosition.set(0, 2, 0);
	Shader shader; shader.id = 1;
	for (int wait = 0; wait < 2; ++wait)
	{
		ps_r2_body_marks_wait = wait;
		Device.fTimeGlobal = 100.f;
		CWallmarksEngine engine; CKinematics body;
		intrusive_ptr<CSkeletonWallmark> mark(new CSkeletonWallmark(&body, ref_shader(&shader), 2, -1, {{0, 0, 0}, 1.f}, 100.f, 3.f));
		engine.AddSkeletonWallmark(mark);
		float left_at = -1;
		int looks_after = 0;
		for (int f = 0; f < 600 && left_at < 0; ++f)
		{
			Device.fTimeGlobal = 100.f + f * .01f;
			engine.UpdateWallmarks();
			if (mark.p.use_count() == 1) left_at = Device.fTimeGlobal;
			else if (Device.fTimeGlobal > 103.f) ++looks_after;
		}
		CHECK(left_at > 103.f && left_at < (wait ? 103.52f : 103.015f));
		CHECK(wait ? looks_after > 0 || left_at < 103.02f : looks_after == 0);
		// a replaced one goes the same way, and is not drawn meanwhile
		intrusive_ptr<CSkeletonWallmark> second(new CSkeletonWallmark(&body, ref_shader(&shader), 2, -1, {{0, 0, 0}, 1.f}, Device.fTimeGlobal, 3.f));
		engine.AddSkeletonWallmark(second);
		second->m_Replaced = true;
		draws.clear(); engine.Render(); CHECK(draws.empty());
		const float from = Device.fTimeGlobal;
		for (int f = 1; f < 60 && second.p.use_count() == 2; ++f) { Device.fTimeGlobal = from + f * .01f; engine.UpdateWallmarks(); }
		CHECK(second.p.use_count() == 1 && Device.fTimeGlobal < from + (wait ? .52f : .015f));
		// the clock went back (a new game): no wait for the old time
		intrusive_ptr<CSkeletonWallmark> third(new CSkeletonWallmark(&body, ref_shader(&shader), 2, -1, {{0, 0, 0}, 1.f}, 0.f, 3.f));
		engine.UpdateWallmarks(); // the next look is half a second from here
		engine.AddSkeletonWallmark(third);
		Device.fTimeGlobal = 5.f;
		engine.UpdateWallmarks();
		CHECK(third.p.use_count() == 1);
	}
	CHECK(!shader.refs);
	ps_r2_body_marks_wait = 0;
	Device.fTimeGlobal = 0;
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
#ifndef OLD // not there for the old code, which has returned above
	body_marks_wait();
	parts_and_indices();
#endif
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
