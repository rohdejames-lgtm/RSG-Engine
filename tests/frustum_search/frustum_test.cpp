// ISpatial_DB::q_frustum and q_frustum_objects against q_frustum before the change
//   frustum_test SEARCHES THREADS          random frustums in scenes that change
//   frustum_test SEARCHES THREADS threads  searches while other threads move, add and remove objects, for ThreadSanitizer
//   frustum_test time                      cost of a search
#include "stand_in.h"
class CObject { public: u32 number = 0; };
class CPHObject; class CGlow; class IRender_Light; class ICollidable; class IRender_Sector; class IRenderable;
namespace Feel { class Sound; }
struct IRender { IRender_Sector* detectSector(const Fvector&) { return nullptr; } } the_render, *Render = &the_render;
#include "ISpatial.h"
#include "ISpatial.cpp"
#include "Frustum.h"
#include "Frustum.cpp"
#include "ISpatial_q_frustum.cpp"
#include "old_q_frustum.inc"

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
typedef std::mt19937 rng;
static float real(rng& r, float a, float b) { return a + (b - a) * float(r() & 0xffffff) / float(0xffffff); }

struct thing : ISpatialOwner, CObject
{
	bool object;
	thing(ISpatial_DB* db, u32 type, const Fvector& p, float r, bool o) : object(o) { spatial_create(db, this, type); sphere().P = p; sphere().R = r; }
	Fsphere& sphere() { return SpatialComponent->spatial.sphere; }
	CObject* dcast_CObject() override { return object ? this : nullptr; }
};

static const u32 types[] = {STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE | STYPE_RENDERABLE | STYPE_REACTTOSOUND, STYPE_VISIBLEFORAI, STYPE_RENDERABLE, STYPE_COLLIDEABLE | STYPE_OBSTACLE, STYPE_LIGHTSOURCE};

struct scene
{
	ISpatial_DB db;
	std::vector<std::unique_ptr<thing>> all;
	Fvector middle; float size;
	// at: the middle of a scene on a large level, whose box gives a tree of 4096 m; late: the level is loaded when
	// the objects are already there, as at a level change
	scene(rng& r, u32 count, float _size, const Fvector* at = nullptr, bool late = false) : size(_size)
	{
		Fbox box; box.set(-1, -1, -1, 1, 1, 1);
		Fbox large; large.set(-2700, -100, -2700, 2700, 300, 2700);
		db.initialize(at && !late ? large : box);
		middle.set(real(r, -900, 900), real(r, -30, 30), real(r, -900, 900));
		if (r() % 3 == 0) middle.set(0, 0, 0);
		if (at) middle = *at;
		while (all.size() < count) add(r);
		if (at && late) db.initialize(large);
		CHECK(db.m_bounds == (at ? 4096.f : 1024.f));
	}
	~scene() { for (auto& t : all) t->spatial_unregister(); }
	Fvector place(rng& r) const
	{
		if (r() % 100 == 0) return Fvector().set(real(r, -2500, 2500), real(r, -200, 200), real(r, -2500, 2500));
		return Fvector().set(middle.x + real(r, -size, size), middle.y + real(r, -3, 6), middle.z + real(r, -size, size));
	}
	static float radius(rng& r) { return r() % 20 ? real(r, .05f, 1.6f) : r() % 3 ? real(r, 0, 60) : 0; }
	void add(rng& r) { all.emplace_back(new thing(&db, types[r() % 5], place(r), radius(r), r() % 4 != 0)); all.back()->spatial_register(); }
	void change(rng& r)
	{
		for (auto& t : all)
		{
			const u32 what = r() % 100;
			if (what < 60) { t->sphere().P.add(Fvector().set(real(r, -.2f, .2f), 0, real(r, -.2f, .2f))); t->spatial_move(); }
			else if (what < 62) { t->sphere().P = place(r); t->spatial_move(); }
			else if (what < 64) t->sphere().P.add(Fvector().set(real(r, -20, 20), 0, real(r, -20, 20))); // Move comes later
		}
		for (u32 i = 0; i < 3; ++i) { const u32 k = r() % all.size(); all[k]->spatial_unregister(); all[k].swap(all.back()); all.pop_back(); add(r); }
	}
};

static Fvector direction(rng& r) { Fvector d; do d.set(real(r, -1, 1), real(r, -1, 1), real(r, -1, 1)); while (d.magnitude() < .1f); return d.normalize(); }

// The view of an NPC: four sides and the far end, normals outwards
static void view(CFrustum& F, const Fvector& eye, Fvector look, float half_x, float half_y, float range, bool near_plane)
{
	look.normalize(); Fvector up = {0, 1, 0}, right; if (fabsf(look.y) > .99f) up.set(1, 0, 0);
	right.crossproduct(up, look).normalize(); up.crossproduct(look, right);
	F._clear();
	auto plane = [&](Fvector n, const Fvector& at) { Fplane P; n.normalize(); P.n = n; P.d = -n.dotproduct(at); F._add(P); };
	auto side = [&](const Fvector& a, float half) { Fvector n; n.mul(a, cosf(half)); n.mad(look, -sinf(half)); plane(n, eye); };
	Fvector left, down; left.invert(right); down.invert(up);
	side(left, half_x); side(right, half_x); side(up, half_y); side(down, half_y);
	if (near_plane) { Fvector n; n.invert(look); plane(n, eye); }
	Fvector end; end.mad(eye, look, range); plane(look, end);
}

static void some_frustum(CFrustum& F, scene& s, rng& r)
{
	const u32 kind = r() % 8;
	if (kind < 4) return view(F, s.place(r), kind ? Fvector().set(real(r, -1, 1), real(r, -.2f, .2f), real(r, -1, 1.01f)) : direction(r), real(r, .1f, 1.3f), real(r, .1f, 1.2f), real(r, 5, 300), r() & 1);
	F._clear();
	const u32 count = kind == 4 ? 0 : 1 + r() % FRUSTUM_MAXPLANES; // 0: everything
	for (u32 i = 0; i < count; ++i)
	{
		Fplane P; P.n = direction(r);
		if (kind == 5) { P.n.set(0, 0, 0); P.n[r() % 3] = r() & 1 ? 1.f : -1.f; if (r() & 1) P.n[r() % 3] = -0.f; if (P.n.magnitude() == 0) P.n.x = 1; } // on the planes of the tree
		Fvector at; at.add(s.place(r), Fvector().mul(P.n, real(r, 0, 80)));
		P.d = -P.n.dotproduct(at);
		if (kind == 5) P.d = floorf(P.d / 8) * 8;
		if (kind == 6) { const Fsphere& S = s.all[r() % s.all.size()]->sphere(); P.d = S.R - P.n.dotproduct(S.P); } // touches a sphere
		F._add(P);
	}
}

struct totals { u64 searches = 0, found = 0, empty = 0, wrong = 0; };
// Every object of the scene against the planes, as the walker tests one. All objects have called Move
static bool same_as_list(scene& s, const CFrustum& F, u32 mask, xr_vector<ISpatialShared> found)
{
	std::vector<ISpatial*> expected, got;
	for (auto& t : s.all)
	{
		const auto& sp = t->SpatialComponent->spatial; bool in = (sp.type & mask) != 0;
		for (int i = 0; in && i < F.p_count; ++i) { const Fplane& P = F.planes[i]; in = !((((P.n.x * sp.sphere.P.x + P.n.y * sp.sphere.P.y) + P.n.z * sp.sphere.P.z) + P.d) > sp.sphere.R); }
		if (in) expected.push_back(t->SpatialComponent.get());
	}
	for (auto& S : found) got.push_back(S.get());
	std::sort(expected.begin(), expected.end()); std::sort(got.begin(), got.end());
	return expected == got;
}

static void compare(scene& s, rng& r, totals& sum, bool with_list = false)
{
	CFrustum F; some_frustum(F, s, r);
	const u32 mask = r() % 3 ? u32(STYPE_VISIBLEFORAI) : r() % 2 ? u32(STYPE_RENDERABLE | STYPE_LIGHTSOURCE) : u32(-1);
	xr_vector<ISpatialShared> before, now; xr_vector<CObject*> objects;
	old_q_frustum(s.db, before, 0, mask, F);
	s.db.q_frustum(now, 0, mask, F);
	objects.push_back(nullptr); // must be cleared
	s.db.q_frustum_objects(objects, mask, F);
	bool same = before.size() == now.size(); std::vector<CObject*> expected;
	for (u32 i = 0; same && i < before.size(); ++i) same = before[i] == now[i];
	for (auto& S : before) if (CObject* o = S->dcast_CObject()) expected.push_back(o);
	same &= expected.size() == objects.size() && std::equal(expected.begin(), expected.end(), objects.begin());
	if (with_list) same &= same_as_list(s, F, mask, now);
	++sum.searches; sum.found += before.size(); sum.empty += before.empty(); sum.wrong += !same;
}

static int time_test()
{
	rng r(3); scene s(r, 0, 50); s.middle.set(137, 0, -211); std::vector<std::unique_ptr<char[]>> gaps;
	auto put = [&](u32 type, float reach, float radius) { gaps.emplace_back(new char[200 + r() % 3000]); s.all.emplace_back(new thing(&s.db, type, Fvector().set(137 + real(r, -reach, reach), real(r, 0, 2), -211 + real(r, -reach, reach)), radius, true)); s.all.back()->spatial_register(); };
	for (u32 i = 0; i < 160; ++i) put(types[0], 50, 1.1f);
	for (u32 i = 0; i < 150; ++i) put(types[0], 50, .4f);
	for (u32 i = 0; i < 2500; ++i) put(types[2 + r() % 2], 400, real(r, .3f, 3)); // the level's things
	std::vector<char> other(64 << 20); // what a thought reads in between
	enum { before, now, objects, ways }; std::vector<double> took[ways]; u64 found[ways] = {};
	xr_vector<ISpatialShared> list; xr_vector<CObject*> seen; volatile char sink = 0;
	for (u32 cold = 0; cold < 2; ++cold)
	{
		for (auto& t : took) t.clear();
		for (u32 n = 0; n < 3000; ++n)
		{
			CFrustum F; view(F, s.all[r() % 160]->sphere().P, Fvector().set(real(r, -1, 1), real(r, -.1f, .1f), real(r, -1, 1.01f)), .9f, .6f, 150, true);
			for (u32 i = 0; i < ways; ++i)
			{
				const u32 way = (i + n) % ways;
				if (cold) for (size_t k = 0; k < other.size(); k += 64) sink = sink + other[k];
				const double t0 = now_us(); size_t count = 0;
				if (way == objects) { s.db.q_frustum_objects(seen, STYPE_VISIBLEFORAI, F); count = seen.size(); }
				else
				{
					if (way == before) old_q_frustum(s.db, list, 0, STYPE_VISIBLEFORAI, F); else s.db.q_frustum(list, 0, STYPE_VISIBLEFORAI, F);
					for (auto& S : list) count += S->dcast_CObject() != nullptr;
				}
				took[way].push_back(now_us() - t0); found[way] += count;
			}
			if (cold && n == 300) break;
		}
		const char* names[] = {"q_frustum before", "q_frustum now", "q_frustum_objects"};
		for (u32 w = 0; w < ways; ++w) { std::sort(took[w].begin(), took[w].end()); printf("%s  %-18s %7.2f us a search (median), %.1f objects\n", cold ? "cache cold" : "cache warm", names[w], took[w][took[w].size() / 2], double(found[w]) / took[w].size()); found[w] = 0; }
	}
	return 0;
}

int main(int argc, char** argv)
{
	if (const char* fast = getenv("FAST")) g_fast_frustum = atoi(fast);
	if (!strcmp(argv[1], "time")) return time_test();
	const u32 searches = atoi(argv[1]), threads = atoi(argv[2]);
	std::vector<std::thread> pool; std::mutex m; totals sum;
	if (argc < 4)
	{
		for (u32 t = 0; t < threads; ++t) pool.emplace_back([&, t]
		{
			rng r(21 + t); totals mine;
			while (mine.searches < searches / threads)
			{
				static const float sizes[] = {8, 25, 50, 200, 900};
				scene s(r, 20 + r() % 700, sizes[r() % 5]);
				for (u32 frame = 0; frame < 12; ++frame, s.change(r)) for (u32 i = 0; i < 200; ++i) compare(s, r, mine);
			}
			std::lock_guard<std::mutex> g(m); sum.searches += mine.searches; sum.found += mine.found; sum.empty += mine.empty; sum.wrong += mine.wrong;
		});
		for (auto& t : pool) t.join();
		printf("%llu searches, %u threads, %.1f objects each, %llu empty: %llu differences\n", (unsigned long long)sum.searches, threads, double(sum.found) / sum.searches, (unsigned long long)sum.empty, (unsigned long long)sum.wrong);
		CHECK(sum.found && sum.empty < sum.searches / 2);
		// Large levels: scenes 1.5, 2.2 and 2.5 km from the middle, also against the plain list of all objects
		rng r(77); totals far; static const float km[] = {1500, 2200, 2500};
		for (u32 n = 0; n < 36; ++n)
		{
			Fvector at; at.set(n % 2 ? km[n % 3] : -km[n % 3], real(r, -20, 60), (n / 2) % 2 ? km[(n / 3) % 3] : -40.f);
			scene s(r, 20 + r() % 700, n % 4 ? 50.f : 200.f, &at, n % 5 == 0);
			for (u32 frame = 0; frame < 6; ++frame, s.change(r)) { for (auto& t : s.all) t->spatial_move(); for (u32 i = 0; i < 100; ++i) compare(s, r, far, true); }
			if (n % 5 == 0) { Fbox box; box.set(-1, -1, -1, 1, 1, 1); s.db.initialize(box); CHECK(s.db.m_bounds == 1024.f); for (u32 i = 0; i < 50; ++i) compare(s, r, far); }
		}
		printf("large level: %llu searches, %.1f objects each, %llu empty: %llu differences\n", (unsigned long long)far.searches, double(far.found) / far.searches, (unsigned long long)far.empty, (unsigned long long)far.wrong);
		CHECK(far.found && far.empty < far.searches);
		return sum.wrong != 0 || far.wrong != 0;
	}
	rng r(5); scene s(r, 400, 50); std::atomic<bool> end{false}; std::atomic<u64> moved{0}, done{0};
	for (u32 t = 0; t < threads / 2; ++t) pool.emplace_back([&, t]
	{
		rng q(100 + t); std::vector<std::unique_ptr<thing>> own;
		while (!end)
		{
			if (own.size() < 60) { own.emplace_back(new thing(&s.db, types[q() % 5], s.place(q), scene::radius(q), true)); own.back()->spatial_register(); continue; }
			const u32 k = q() % own.size();
			if (q() % 10 == 0) { own[k]->spatial_unregister(); own[k].swap(own.back()); own.pop_back(); continue; }
			{ xrSRWLockGuard g(&s.db.db_lock, false); own[k]->sphere().P.add(Fvector().set(real(q, -3, 3), 0, real(q, -3, 3))); } // without the lock in the engine, as before
			own[k]->spatial_move(); ++moved;
		}
		for (auto& o : own) o->spatial_unregister();
	});
	std::vector<std::thread> searching;
	for (u32 t = 0; t < threads - threads / 2; ++t) searching.emplace_back([&, t]
	{
		rng q(200 + t); xr_vector<ISpatialShared> list; xr_vector<CObject*> seen; u32 alive = 0;
		for (u32 n = 0; n < searches / threads * 2; ++n)
		{
			CFrustum F; view(F, s.place(q), direction(q), .9f, .6f, 100, true);
			s.db.q_frustum(list, 0, STYPE_VISIBLEFORAI, F);
			for (auto& S : list) alive += S->intrusive_ref_count() > 0;
			s.db.q_frustum_objects(seen, STYPE_VISIBLEFORAI, F); ++done;
		}
	});
	for (auto& t : searching) t.join(); end = true; for (auto& t : pool) t.join();
	printf("%llu searches while %llu moves were made, %u threads\n", (unsigned long long)done, (unsigned long long)moved, threads);
	return 0;
}
