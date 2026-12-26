#include "stand_in.h"
#include <xmmintrin.h>
static LPCSTR c_sbase = "s_base";
int ps_r2_bones_used_only = 1;
namespace before
{
#include "model.inc"
#include "old_buffer.h"
static shared_str s_bones_array_const("sbones_array"), s_bones_array_prev_const("sbones_array_prev");
#include "old_render.inc"
}
#undef dx10ConstantBuffer_impl_included
#define NOW
namespace now
{
#include "BonePalette.h"
#include "model.inc"
#include "new_buffer.h"
#include "new_render.inc"
#include "new_lookup.inc"
}
static std::mt19937 generator(3);
static float number(float a, float b) { return std::uniform_real_distribution<float>(a, b)(generator); }
static int whole(int a, int b) { return std::uniform_int_distribution<int>(a, b)(generator); }
static Fmatrix some_matrix()
{
	Fmatrix m; m.setHPB(number(-3.f, 3.f), number(-1.5f, 1.5f), number(-3.f, 3.f));
	m.c.set(number(-9.f, 9.f), number(-9.f, 9.f), number(-9.f, 9.f));
	if (!whole(0, 9)) { m.i.set(0, 0, 0); m.j.set(0, 0, 0); m.k.set(-0.f, 0, 0); } // a hidden bone
	return m;
}
static bool same(const Fmatrix& a, const Fmatrix& b) { return !memcmp(&a, &b, sizeof(a)); }

template <class Body, class Skin> struct Actor
{
	Body body; std::vector<Skin> parts;
	Actor(u16 bones, const std::vector<std::pair<int, u32>>& shape) : body(bones)
	{
		for (auto& [mode, n] : shape) { Skin s; s.Parent = &body; s.RenderMode = u16(mode); s.RMS_bonecount = n; parts.push_back(s); }
	}
};

int main(int argc, char** argv)
{
	const bool time = argc > 1;
	typedef Actor<before::CKinematics, before::CSkeletonX> Old; typedef Actor<now::CKinematics, now::CSkeletonX> New;
	std::vector<Old*> old_actors; std::vector<New*> new_actors; std::vector<bool> drawn;
	for (int i = 0; i < 12; ++i)
	{
		const u16 bones = u16(whole(1, 78)); std::vector<std::pair<int, u32>> shape;
		for (int p = whole(1, 5); p; --p) { const int mode = whole(0, 5); shape.push_back({mode, mode == 1 ? u32(whole(0, bones - 1)) : u32(whole(1, bones))}); }
		old_actors.push_back(new Old(bones, shape)); new_actors.push_back(new New(bones, shape)); drawn.push_back(false);
	}
	auto pose = [&](int i)
	{
		for (u16 b = 0; b < old_actors[i]->body.count; ++b)
			if (whole(0, 3)) old_actors[i]->body.bone_instances[b].mRenderTransform = new_actors[i]->body.bone_instances[b].mRenderTransform = some_matrix();
		new_actors[i]->body.pose_changed();
	};
	for (int i = 0; i < 12; ++i) for (u16 b = 0; b < old_actors[i]->body.count; ++b) old_actors[i]->body.bone_instances[b].mRenderTransform = new_actors[i]->body.bone_instances[b].mRenderTransform = some_matrix();
	size_t draws = 0, moved = 0;
	before::CBackend old_list; now::CBackend new_list; std::vector<Draw> a, b; old_list.log = &a; new_list.log = &b;
	std::vector<std::pair<before::Table*, now::Table*>> tables;
	for (int i = 0; i < 6; ++i) tables.push_back({new before::Table(i & 1, i & 2, i), new now::Table(i & 1, i & 2, i)});
	for (int frame = 1; frame <= 400 && !time; ++frame)
	{
		Device.dwFrame = frame; RImplementation.o.ssfx_motionvectors = frame > 60; // off in the first frames, as with a shader pack without it
		if (frame % 50 == 0) // a shader is gone and a new one may come to the same address
		{
			auto& t = tables[whole(0, 5)]; old_list.bind(nullptr); new_list.bind(nullptr); int k = whole(0, 7);
			delete t.first; delete t.second; t = {new before::Table(k & 1, k & 2, k), new now::Table(k & 1, k & 2, k)};
		}
		for (int i = 0; i < 12; ++i) if (whole(0, 4)) pose(i);
		for (int pass = 0; pass < 3; ++pass) for (int i = 0; i < 12; ++i)
		{
			if (whole(0, 3) == 0) continue; // out of view in this pass
			if (whole(0, 9) == 0) { pose(i); ++moved; } // the game thread moves a body while it is drawn
			const Fmatrix w = some_matrix(), v = some_matrix(), p = some_matrix();
			const bool first = !drawn[i] && RImplementation.o.ssfx_motionvectors; const auto& t = tables[whole(0, 5)];
			if (first) // what the old code read before it had written it: nobody can expect that back
			{
				before::CKinematics& B = old_actors[i]->body; B.Matrix_Temp = w;
				for (u16 n = 0; n < B.count; ++n) B.bone_instances[n].mRenderTransform_temp = B.bone_instances[n].mRenderTransform;
				drawn[i] = true;
			}
			for (size_t part = 0; part < old_actors[i]->parts.size(); ++part)
			{
				old_list.bind(t.first); new_list.bind(t.second);
				old_list.xforms = {w, v, p}; new_list.xforms = {w, v, p}; ref_geom g = whole(0, 99); const u32 n = whole(1, 999), at = whole(0, 999), count = whole(1, 999), phase = pass == 2 ? 0 : 1;
				old_actors[i]->parts[part]._Render(old_list, g, n, at, count, phase); new_actors[i]->parts[part]._Render(new_list, g, n, at, count, phase);
				CHECK((new_list.base_texture_constant() != nullptr) == (t.second->get("s_base") != nullptr) && (!new_list.base_texture_constant() || new_list.base_texture_constant() == t.second->get("s_base")));
			}
		}
		CHECK(a.size() == b.size());
		for (size_t i = 0; i < a.size(); ++i)
		{
			CHECK(a[i].constants == b[i].constants);
			CHECK(same(a[i].world, b[i].world) && a[i].geom == b[i].geom && a[i].first == b[i].first && a[i].count == b[i].count);
		}
		draws += a.size(); a.clear(); b.clear();
		CHECK(!memcmp(&old_list.stat, &new_list.stat, sizeof(old_list.stat)));
	}
	if (!time)
	{
		// two contexts draw one body while a third thread moves it: no half written rows, no race
		new_actors.push_back(new New(60, {{5, 60}, {2, 40}, {1, 7}})); now::CKinematics& B = new_actors.back()->body; std::atomic<bool> stop{false};
		for (u16 n = 0; n < 60; ++n) B.bone_instances[n].mRenderTransform.identity();
		auto draw = [&](u32 phase) { now::CBackend list; std::vector<Draw> log; list.log = &log; now::Table t(true, true, 2); list.bind(&t); ref_geom g = 1;
			list.xforms.m_w.identity(); list.xforms.m_v_prev.identity(); list.xforms.m_p_prev.identity();
			for (int i = 0; i < 3000; ++i) { log.clear(); for (auto& p : new_actors.back()->parts) p._Render(list, g, 1, 0, 1, phase);
				const float* r = (const float*)(log[0].constants.data() + 2 * 16 + 64); for (int n = 1; n < 60; ++n) CHECK(r[n * 12 + 3] == r[3]); } };
		std::thread mover([&] { float x = 0; while (!stop) { { xrCriticalSectionGuard g(&B.UCalc_Mutex); x += 1; for (u16 n = 0; n < 60; ++n) { B.bone_instances[n].mRenderTransform.c.x = x; B.pose_changed(); } } std::this_thread::yield(); } });
		std::thread one(draw, 0u), two(draw, 1u); one.join(); two.join(); stop = true; mover.join();
		std::printf("same constants, world and order in %zu draws; %zu times the body moved between passes; 3 threads: ok\n", draws, moved);
		return 0;
	}
	// 200 bodies of 47 bones and 4 parts, one shadow and one main pass. The caches are cold for each body, as in a frame
	std::vector<Old*> O; std::vector<New*> N; const std::vector<std::pair<int, u32>> shape = {{5, 47}, {4, 47}, {3, 47}, {2, 40}};
	for (int i = 0; i < 200; ++i) { O.push_back(new Old(47, shape)); N.push_back(new New(47, shape)); for (u16 n = 0; n < 47; ++n) O[i]->body.bone_instances[n].mRenderTransform = N[i]->body.bone_instances[n].mRenderTransform = some_matrix(); }
	RImplementation.o.ssfx_motionvectors = true; double best[2] = {1e9, 1e9}; old_list.log = nullptr; new_list.log = nullptr; const Fmatrix w = some_matrix();
	auto frame = [&](auto& list, auto& actors, auto* table, double& out)
	{
		for (auto* x : actors) x->body.pose_changed();
		list.bind(table); ref_geom g = 1; auto t0 = std::chrono::steady_clock::now();
		for (u32 phase : {1u, 0u}) for (auto* x : actors) for (auto& p : x->parts) { list.xforms = {w, w, w}; p._Render(list, g, 1, 0, 1, phase); }
		out = std::min(out, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
	};
	for (int i = 0; i < 300; ++i) { Device.dwFrame++; frame(old_list, O, tables[3].first, best[0]); frame(new_list, N, tables[3].second, best[1]); }
	std::printf("1600 draws, best frame: %.0f microseconds before, %.0f now (stand-in constant buffer, without its copy to the driver)\n", best[0], best[1]);
}
