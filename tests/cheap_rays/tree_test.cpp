// The tree of moving objects (src/xrCDB/ISpatial*.cpp): q_ray and q_rays against q_ray before the change.
//   tree_test RAYS THREADS          every ray three ways, in scenes that change between the rays
//   tree_test RAYS THREADS threads  searches while other threads move, add and remove objects, for ThreadSanitizer
//   tree_test time [THREADS]        cost of a ray
#include "stand_in.h"
class CFrustum; class CObject; class CPHObject; class CGlow; class IRender_Light; class ICollidable; class IRender_Sector; class IRenderable;
namespace Feel { class Sound; }
struct IRender { IRender_Sector* detectSector(const Fvector&) { return nullptr; } } the_render, *Render = &the_render;
#include "ISpatial.h"
#include "ISpatial.cpp"
#include "ISpatial_q_ray.cpp"
#include "old_q_ray.inc"

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

typedef std::mt19937 rng;
static float real(rng& r, float a, float b) { return a + (b - a) * float(r() & 0xffffff) / float(0xffffff); }

struct thing : ISpatialOwner
{
	thing(ISpatial_DB* db, u32 type, const Fvector& p, float r) { spatial_create(db, this, type); SpatialComponent->spatial.sphere.P = p; SpatialComponent->spatial.sphere.R = r; }
	Fsphere& sphere() { return SpatialComponent->spatial.sphere; }
};

static const u32 obstacle = STYPE_COLLIDEABLE | STYPE_OBSTACLE;
static const u32 seen_masks[2] = {obstacle, STYPE_VISIBLEFORAI};

struct scene
{
	ISpatial_DB db;
	std::vector<std::unique_ptr<thing>> all;
	Fvector middle;
	float size;

	static u32 some_type(rng& r)
	{
		static const u32 types[] = {STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE | STYPE_RENDERABLE | STYPE_REACTTOSOUND, STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE, obstacle | STYPE_RENDERABLE,
			STYPE_COLLIDEABLE, STYPE_RENDERABLE, STYPE_COLLIDEABLE | STYPE_SHAPE, obstacle | STYPE_VISIBLEFORAI, STYPE_LIGHTSOURCE};
		return types[r() % 8];
	}
	Fvector some_place(rng& r) const
	{
		if (r() % 200 == 0) return Fvector().set(real(r, -2500, 2500), real(r, -200, 200), real(r, -2500, 2500)); // may be outside of the tree
		return Fvector().set(middle.x + real(r, -size, size), middle.y + real(r, -3, 6), middle.z + real(r, -size, size));
	}
	static float some_radius(rng& r) { return r() % 20 ? real(r, .05f, 1.6f) : r() % 3 ? real(r, 0, 40) : 0; }

	// at: the middle of a scene on a large level, whose box gives a tree of 4096 m; late: the level is loaded when
	// the objects are already there, as at a level change
	scene(rng& r, u32 count, float _size, const Fvector* at = nullptr, bool late = false) : size(_size)
	{
		Fbox box; box.set(-1, -1, -1, 1, 1, 1);
		Fbox large; large.set(-2700, -100, -2700, 2700, 300, 2700);
		db.initialize(at && !late ? large : box);
		middle.set(real(r, -800, 800), real(r, -30, 30), real(r, -800, 800));
		if (r() % 3 == 0) middle.set(0, 0, 0); // on the planes of the tree
		if (at) middle = *at;
		while (all.size() < count) add(r);
		if (at && late) db.initialize(large);
		CHECK(db.m_bounds == (at ? 4096.f : 1024.f));
	}
	~scene() { for (auto& t : all) t->spatial_unregister(); }
	void add(rng& r)
	{
		all.emplace_back(new thing(&db, some_type(r), some_place(r), some_radius(r)));
		all.back()->spatial_register();
	}
	// What a frame does to the objects
	void change(rng& r)
	{
		for (auto& t : all)
		{
			const u32 what = r() % 100;
			if (what < 60) { t->sphere().P.add(Fvector().set(real(r, -.2f, .2f), 0, real(r, -.2f, .2f))); t->spatial_move(); }
			else if (what < 62) { t->sphere().P = some_place(r); t->spatial_move(); }
			else if (what < 64) t->sphere().P.add(Fvector().set(real(r, -20, 20), 0, real(r, -20, 20))); // Move comes later
			else if (what < 65) { t->spatial_unregister(); t->SpatialComponent->spatial.type = some_type(r); t->sphere().R = some_radius(r); t->spatial_register(); }
		}
		for (u32 i = 0; i < 3; ++i)
		{
			const u32 k = r() % all.size();
			all[k]->spatial_unregister(); all[k].swap(all.back()); all.pop_back();
			add(r);
		}
	}
	// A ray to an object, to a place near it, or anywhere; some along the axes and on the planes of the tree
	void ray(rng& r, const Fvector& from, spatial_ray& q, bool near_start)
	{
		q.start = from;
		if (near_start) q.start.add(Fvector().set(real(r, -.3f, .3f), real(r, -.3f, .3f), real(r, -.3f, .3f)));
		thing& t = *all[r() % all.size()];
		Fvector to = t.sphere().P;
		const u32 kind = r() % 16;
		if (kind < 8) to.add(Fvector().set(real(r, -1, 1), real(r, -1, 1), real(r, -1, 1)).mul(t.sphere().R));
		else if (kind < 11) to = some_place(r);
		else if (kind == 11) { const int a = r() % 3; to = q.start; to[a] += real(r, -60, 60); }
		else if (kind == 12) { q.start.set(16.f * int(r() % 9) - 64, 8.f * int(r() % 3), 16.f * int(r() % 9) - 64); to = q.start; to[r() % 3] += 16.f * (int(r() % 9) - 4); }
		else if (kind == 13) { Fvector side; side.sub(to, q.start); side.crossproduct(side, Fvector().set(0, 1, 0)); side.normalize_safe(); to.mad(side, t.sphere().R * real(r, .99999f, 1.00001f)); } // along its rim
		q.dir.sub(to, q.start);
		q.range = q.dir.magnitude();
		if (q.range < .001f) { q.dir.set(0, -1, 0); q.range = 2; } else q.dir.div(q.range);
		if (r() % 10 == 0) q.range *= real(r, .2f, 3);
		q.wants = r() % 4 ? 3 : 1 + r() % 3;
		q.skip = kind < 8 && r() % 2 ? t.SpatialComponent.get() : nullptr;
		q.skip_for = r() % 4;
	}
};

struct totals { u64 rays = 0, found = 0, groups = 0, wrong = 0, odd = 0; };

static bool same_lists(const xr_vector<ISpatialShared>& a, const xr_vector<ISpatialShared>& b)
{
	bool same = a.size() == b.size();
	for (u32 n = 0; same && n < a.size(); ++n) same = a[n] == b[n];
	return same;
}

// What callers should not send, but scripts can (level.ray_pick, ray_pick:set_direction): directions of any length up to 5, none
// at all, ranges of 0, below 0 and very long ones, and numbers that are none. q_ray must answer as before. Only from
// about 1e18 m on the squares in the test of a sphere overflowed, and objects far from the ray were answers too: there
// it may give fewer
static void odd_rays(scene& s, rng& r, totals& sum)
{
	xr_vector<ISpatialShared> old_list, new_list;
	static const float lengths[] = {0, 1e-30f, 1e-3f, .1f, .5f, .9f, .999f, 1.001f, 1.1f, 2, 5};
	static const float ranges[] = {0, -0.f, -1, -50, 1e-20f, 1e-3f, 5, 60, 3000, 1e5f, 1e9f, NAN, 1e18f, 1e25f, FLT_MAX, INFINITY};
	for (u32 i = 0; i < 40; ++i)
	{
		spatial_ray q;
		s.ray(r, r() % 4 ? s.some_place(r) : s.all[r() % s.all.size()]->sphere().P, q, false);
		const u32 kind = r() % 8;
		if (kind < 4) q.dir.mul(lengths[r() % 11]);
		if (kind > 2) q.range = ranges[r() % 15];
		if (kind == 7) q.dir[r() % 3] = r() % 2 ? NAN : INFINITY;
		if (r() % 4 == 0) q.dir[r() % 3] = -0.f;
		for (u32 flag = 0; flag < 4; ++flag)
		{
			old_q_ray(s.db, old_list, flag, seen_masks[i % 2], q.start, q.dir, q.range);
			s.db.q_ray(new_list, flag, seen_masks[i % 2], q.start, q.dir, q.range);
			bool same = same_lists(old_list, new_list);
			if (!same && q.range > 1e17f && !flag)
			{
				size_t n = 0; // the same without some
				for (const ISpatialShared& o : old_list) n += n < new_list.size() && new_list[n] == o;
				same = n == new_list.size();
			}
			if (!same && !(q.range > 1e17f && flag))
			{
				++sum.wrong;
				if (++sum.odd < 6) printf("dir %g %g %g range %g, flags %u: %u objects instead of %u\n", q.dir.x, q.dir.y, q.dir.z, q.range, flag, new_list.size(), old_list.size());
			}
		}
	}
}

// Every object of the scene against the ray, with the full test of the walker. All objects have called Move
static bool same_as_list(scene& s, const spatial_ray& q, u32 mask, const xr_vector<ISpatialShared>& found)
{
	std::vector<ISpatial*> expected, got;
	for (auto& t : s.all)
	{
		const auto& sp = t->SpatialComponent->spatial;
		if (mask != (sp.type & mask)) continue;
		int quantity; float afT[2];
		const Fsphere::ERP_Result result = sp.sphere.intersect(q.start, q.dir, q.range, quantity, afT);
		if (result == Fsphere::rpOriginInside || ((result == Fsphere::rpOriginOutside) && (afT[0] < q.range))) expected.push_back(t->SpatialComponent.get());
	}
	for (auto& S : found) got.push_back(S.get());
	std::sort(expected.begin(), expected.end()); std::sort(got.begin(), got.end());
	return expected == got;
}

static void compare(scene& s, rng& r, u32 rays, totals& sum, bool with_list = false)
{
	xr_vector<ISpatialShared> old_list, new_list;
	spatial_ray_answers answers;
	std::vector<spatial_ray> group;
	while (sum.rays < rays)
	{
		group.resize(1 + r() % (r() % 3 ? 60 : 5));
		const Fvector from = s.some_place(r);
		for (spatial_ray& q : group) s.ray(r, from, q, r() % 2);
		const ISpatial* skip_all = r() % 2 ? s.all[r() % s.all.size()]->SpatialComponent.get() : nullptr;
		s.db.q_rays(answers, seen_masks, group.data(), u32(group.size()), skip_all);
		++sum.groups;
		odd_rays(s, r, sum);
		for (u32 i = 0; i < group.size(); ++i)
			for (u32 k = 0; k < 2; ++k)
			{
				const spatial_ray& q = group[i];
				const u32 mask = seen_masks[k];
				old_q_ray(s.db, old_list, 0, mask, q.start, q.dir, q.range);
				s.db.q_ray(new_list, 0, mask, q.start, q.dir, q.range);
				bool same = old_list.size() == new_list.size();
				for (u32 n = 0; same && n < old_list.size(); ++n) same = old_list[n] == new_list[n];
				if (with_list) same &= same_as_list(s, q, mask, new_list);
				sum.wrong += !same;

				std::vector<ISpatial*> expected, got;
				if (q.wants & (1u << k))
					for (const ISpatialShared& o : old_list) if (o.get() != skip_all && !(o.get() == q.skip && (q.skip_for & (1u << k)))) expected.push_back(o.get());
				answers.each(i, k, [&](ISpatial* o) { got.push_back(o); return true; });
				sum.wrong += expected != got;
				++sum.rays;
				sum.found += old_list.size();

				if (r() % 8 == 0)
					for (u32 flag : {u32(ISpatial_DB::O_ONLYFIRST), u32(ISpatial_DB::O_ONLYNEAREST), u32(ISpatial_DB::O_ONLYFIRST | ISpatial_DB::O_ONLYNEAREST)})
					{
						old_q_ray(s.db, old_list, flag, mask, q.start, q.dir, q.range);
						s.db.q_ray(new_list, flag, mask, q.start, q.dir, q.range);
						same = old_list.size() == new_list.size();
						for (u32 n = 0; same && n < old_list.size(); ++n) same = old_list[n] == new_list[n];
						sum.wrong += !same;
					}
			}
	}
}

int time_test(int argc, char** argv);

int main(int argc, char** argv)
{
	if (argc > 1 && !strcmp(argv[1], "time")) return time_test(argc, argv);
	const u32 rays = atoi(argv[1]), threads = atoi(argv[2]);
	const bool free_run = argc > 3;
	totals sum;
	if (!free_run)
	{
		std::mutex m;
		std::vector<std::thread> pool;
		for (u32 t = 0; t < threads; ++t)
			pool.emplace_back([&, t]
			{
				rng r(11 + t);
				totals mine;
				const u32 share = rays / threads;
				while (mine.rays < share)
				{
					static const float sizes[] = {8, 25, 50, 50, 200};
					scene s(r, 20 + r() % 700, sizes[r() % 5]);
					for (u32 frame = 0; frame < 12 && mine.rays < share; ++frame) { compare(s, r, std::min<u64>(share, mine.rays + 4000), mine); s.change(r); }
				}
				std::lock_guard<std::mutex> g(m);
				sum.rays += mine.rays; sum.found += mine.found; sum.groups += mine.groups; sum.wrong += mine.wrong;
			});
		for (auto& t : pool) t.join();
		printf("%llu rays in %llu groups, %u threads, %.1f objects a ray: %llu differences\n", (unsigned long long)sum.rays, (unsigned long long)sum.groups, threads, double(sum.found) / sum.rays, (unsigned long long)sum.wrong);
		// Large levels: scenes 1.5, 2.2 and 2.5 km from the middle, also against the plain list of all objects
		rng r(77); totals far; static const float km[] = {1500, 2200, 2500};
		for (u32 n = 0; n < 36; ++n)
		{
			Fvector at; at.set(n % 2 ? km[n % 3] : -km[n % 3], real(r, -20, 60), (n / 2) % 2 ? km[(n / 3) % 3] : -40.f);
			scene s(r, 20 + r() % 700, n % 4 ? 50.f : 200.f, &at, n % 5 == 0);
			for (u32 frame = 0; frame < 6; ++frame, s.change(r)) { for (auto& t : s.all) t->spatial_move(); compare(s, r, far.rays + 1500, far, true); }
			if (n % 5 == 0) { Fbox box; box.set(-1, -1, -1, 1, 1, 1); s.db.initialize(box); CHECK(s.db.m_bounds == 1024.f); compare(s, r, far.rays + 500, far); }
		}
		printf("large level: %llu rays, %.1f objects a ray: %llu differences\n", (unsigned long long)far.rays, double(far.found) / far.rays, (unsigned long long)far.wrong);
		CHECK(far.found);
		return sum.wrong != 0 || far.wrong != 0;
	}

	// One scene, half of the threads search, the other half changes it. Spheres are written under the lock here: the
	// engine writes them without it, which is as it was, and would hide everything else
	rng r(5);
	scene s(r, 400, 50);
	std::atomic<bool> end{false};
	std::atomic<u64> traced{0}, moved{0};
	std::vector<std::thread> pool;
	for (u32 t = 0; t < threads / 2; ++t)
		pool.emplace_back([&, t]
		{
			rng q(100 + t);
			std::vector<std::unique_ptr<thing>> own;
			while (!end)
			{
				if (own.size() < 60) { own.emplace_back(new thing(&s.db, scene::some_type(q), s.some_place(q), scene::some_radius(q))); own.back()->spatial_register(); continue; }
				const u32 k = q() % own.size();
				if (q() % 10 == 0) { own[k]->spatial_unregister(); own[k].swap(own.back()); own.pop_back(); continue; }
				{ xrSRWLockGuard g(&s.db.db_lock, false); own[k]->sphere().P.add(Fvector().set(real(q, -3, 3), 0, real(q, -3, 3))); }
				own[k]->spatial_move(); ++moved;
			}
			for (auto& o : own) o->spatial_unregister();
		});
	std::vector<std::thread> searching;
	for (u32 t = 0; t < threads - threads / 2; ++t)
		searching.emplace_back([&, t]
		{
			rng q(200 + t);
			spatial_ray_answers answers; xr_vector<ISpatialShared> list; std::vector<spatial_ray> group(40);
			for (u32 n = 0; n < rays / group.size() / threads * 2; ++n)
			{
				const Fvector from = s.some_place(q);
				for (spatial_ray& g : group) { g.start = from; Fvector to = s.some_place(q); g.dir.sub(to, from); g.range = g.dir.magnitude(); g.dir.div(g.range); g.wants = 3; g.skip = nullptr; g.skip_for = 0; }
				s.db.q_rays(answers, seen_masks, group.data(), u32(group.size()), nullptr);
				u32 alive = 0;
				for (u32 i = 0; i < group.size(); ++i) answers.each(i, 1, [&](ISpatial* o) { alive += o->intrusive_ref_count() > 0; return true; }); // still there after the lock is gone
				s.db.q_ray(list, 0, STYPE_VISIBLEFORAI, from, group[0].dir, group[0].range);
				traced += group.size() + 1;
			}
		});
	for (auto& t : searching) t.join();
	end = true;
	for (auto& t : pool) t.join();
	printf("%llu rays while %llu moves were made, %u threads\n", (unsigned long long)traced, (unsigned long long)moved, threads);
	return 0;
}

// 200 people in a fight on 100 by 100 m with their things, dropped weapons and scenery about them. In every frame one
// thread moves all of them (so the others find their data in its cache, as in the game), then the others trace: each
// of 100 people looks at up to 40 others
int time_test(int argc, char** argv)
{
	const u32 threads = argc > 2 ? atoi(argv[2]) : 8, frames = 150;
	rng r(3);
	Fbox box; box.set(-1, -1, -1, 1, 1, 1);
	ISpatial_DB db; db.initialize(box);
	std::vector<std::unique_ptr<thing>> all; std::vector<std::unique_ptr<char[]>> gaps;
	auto put = [&](u32 type, float reach, float radius)
	{
		gaps.emplace_back(new char[200 + r() % 3000]); // the engine's objects lie apart
		all.emplace_back(new thing(&db, type, Fvector().set(137 + real(r, -reach, reach), real(r, 0, 2), -211 + real(r, -reach, reach)), radius));
	};
	for (u32 i = 0; i < 200; ++i) put(STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE | STYPE_RENDERABLE | STYPE_REACTTOSOUND, 50, 1.1f);
	for (u32 i = 0; i < 150; ++i) put(STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE | STYPE_RENDERABLE, 50, .4f);
	for (u32 i = 0; i < 60; ++i) put(obstacle | STYPE_RENDERABLE, 100, 1.5f);
	for (u32 i = 0; i < 250; ++i) put(STYPE_RENDERABLE | STYPE_COLLIDEABLE, 100, .7f);
	for (u32 i = 0; i < 100; ++i) put(STYPE_COLLIDEABLE | STYPE_SHAPE, 200, real(r, 1, 20));
	std::vector<Fvector> base; for (auto& t : all) { t->spatial_register(); base.push_back(t->sphere().P); }

	static const char* names[] = {"q_ray before", "q_ray now", "q_rays now"};
	double spent[3] = {}; std::vector<double> per_frame[3]; u64 rays = 0, found[3] = {}, locks[3] = {};
	for (u32 frame = 0; frame < frames; ++frame)
		for (u32 way = 0; way < 3; ++way)
		{
			std::thread([&] { rng m(frame); for (size_t i = 0; i < all.size(); ++i) { all[i]->sphere().P.add(base[i], Fvector().set(real(m, -1, 1), 0, real(m, -1, 1))); all[i]->spatial_move(); } }).join();
			std::atomic<u32> next{0}, ready{0}; std::mutex m; std::vector<std::thread> pool;
			for (u32 t = 0; t < threads; ++t)
				pool.emplace_back([&]
				{
					xr_vector<ISpatialShared> list; spatial_ray_answers answers; std::vector<spatial_ray> group; double mine = 0; u64 mine_rays = 0, mine_found = 0;
					++ready; while (ready < threads) _mm_pause();
					const u32 locks_before = locks_taken;
					for (u32 n; (n = next++) < 100;)
					{
						rng q(frame * 1000 + n);
						const u32 me = q() % 200; Fvector from = all[me]->sphere().P; from.y += .7f;
						const Fvector look = Fvector().set(real(q, -1, 1), 0, real(q, -1, 1));
						group.clear();
						for (u32 i = 0; i < 200 && group.size() < 40; ++i)
						{
							spatial_ray g; g.start = from; g.dir.sub(all[i]->sphere().P, from); if (i == me || g.dir.dotproduct(look) < 0) continue;
							g.dir.add(Fvector().set(real(q, -.3f, .3f), real(q, -.7f, .7f), real(q, -.3f, .3f))); g.range = g.dir.magnitude(); g.dir.div(g.range); g.wants = 3; g.skip = all[i]->SpatialComponent.get(); g.skip_for = 3;
							group.push_back(g);
						}
						const double t0 = now_us();
						if (way == 2)
						{
							db.q_rays(answers, seen_masks, group.data(), u32(group.size()), all[me]->SpatialComponent.get());
							for (u32 i = 0; i < group.size(); ++i) for (u32 k = 0; k < 2; ++k) answers.each(i, k, [&](ISpatial* o) { mine_found += o != nullptr; return true; });
						}
						else
							for (const spatial_ray& g : group)
								for (u32 mask : seen_masks)
								{
									if (way) db.q_ray(list, 0, mask, g.start, g.dir, g.range); else old_q_ray(db, list, 0, mask, g.start, g.dir, g.range);
									for (const ISpatialShared& o : list) mine_found += o.get() != all[me]->SpatialComponent.get() && o.get() != g.skip;
								}
						if (way == 2) answers.clear(); else list.clear();
						mine += now_us() - t0; mine_rays += group.size();
					}
					std::lock_guard<std::mutex> g(m);
					spent[way] += mine; found[way] += mine_found; locks[way] += locks_taken - locks_before; if (!way) rays += mine_rays;
				});
			for (auto& t : pool) t.join();
			per_frame[way].push_back(spent[way]); spent[way] = 0;
		}
	// Middle of all frames: other programs run too
	for (u32 way = 0; way < 3; ++way) { std::sort(per_frame[way].begin(), per_frame[way].end()); spent[way] = per_frame[way][frames / 2] * frames; }
	printf("%zu objects, %u nodes, %u threads, %.1f rays a look, %.2f objects a ray\n", all.size(), db.stat_nodes, threads, double(rays) / frames / 100, double(found[0]) / rays);
	for (u32 way = 0; way < 3; ++way)
		printf("%-13s %7.3f us a ray (both searches), %6.2f ms for 1000 rays, %.2f locks a ray\n", names[way], spent[way] / rays, spent[way] / rays, double(locks[way]) / rays);
	for (auto& t : all) t->spatial_unregister();
	return !(found[0] == found[1] && found[0] == found[2]);
}
