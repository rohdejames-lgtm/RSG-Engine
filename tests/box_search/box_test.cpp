// ISpatial_DB::q_box, q_sphere and q_sphere_objects against the search before the change
//   box_test SEARCHES   random boxes in scenes that change
//   box_test time       cost of a search
#include "stand_in.h"
class CObject { public: u32 number = 0; };
class CFrustum; class CPHObject; class CGlow; class IRender_Light; class ICollidable; class IRender_Sector; class IRenderable;
namespace Feel { class Sound; }
struct IRender { IRender_Sector* detectSector(const Fvector&) { return nullptr; } } the_render, *Render = &the_render;
#include "ISpatial.h"
#include "ISpatial.cpp"
#include "ISpatial_q_box.cpp"
#include "old_q_box.inc"

typedef std::mt19937 rng;
static float real(rng& r, float a, float b) { return a + (b - a) * float(r() & 0xffffff) / float(0xffffff); }

struct thing : ISpatialOwner, CObject
{
	bool object;
	thing(ISpatial_DB* db, u32 type, const Fvector& p, float r, bool o) : object(o) { spatial_create(db, this, type); sphere().P = p; sphere().R = r; }
	Fsphere& sphere() { return SpatialComponent->spatial.sphere; }
	CObject* dcast_CObject() override { return object ? this : nullptr; }
};
static const u32 types[] = {STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE | STYPE_RENDERABLE | STYPE_REACTTOSOUND, STYPE_COLLIDEABLE, STYPE_RENDERABLE, STYPE_LIGHTSOURCE};

struct scene
{
	ISpatial_DB db;
	std::vector<std::unique_ptr<thing>> all;
	Fvector middle; float size;
	scene(rng& r, u32 count, float _size, float half) : size(_size)
	{
		Fbox box; box.set(-1, -1, -1, 1, 1, 1); db.initialize(box);
		db.m_bounds = half; // still empty
		middle.set(real(r, -half, half), real(r, -30, 30), real(r, -half, half));
		if (r() % 3 == 0) middle.set(0, 0, 0);
		while (all.size() < count) add(r);
	}
	~scene() { for (auto& t : all) t->spatial_unregister(); }
	Fvector place(rng& r) const
	{
		if (r() % 100 == 0) return Fvector().set(real(r, -5000, 5000), real(r, -200, 200), real(r, -5000, 5000));
		Fvector p; p.set(middle.x + real(r, -size, size), middle.y + real(r, -3, 6), middle.z + real(r, -size, size));
		if (r() % 4 == 0) p.set(floorf(p.x / 8) * 8, floorf(p.y / 8) * 8, floorf(p.z / 8) * 8); // on the borders of the nodes
		return p;
	}
	static float radius(rng& r) { return r() % 20 ? real(r, .05f, 1.6f) : r() % 3 ? real(r, 0, 60) : 0; }
	void add(rng& r) { all.emplace_back(new thing(&db, types[r() % 4], place(r), radius(r), r() % 4 != 0)); all.back()->spatial_register(); }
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
		const float none = std::numeric_limits<float>::quiet_NaN();
		if (r() % 8 == 0) all[r() % all.size()]->sphere().P.x = none; // a fault in the game must give the same answer too
	}
};

// CObjectSpace::GetNearest before the change
static void old_nearest(ISpatial_DB& db, xr_vector<CObject*>& R, u32 mask, const Fvector& at, float range, const CObject* ignore)
{
	xr_vector<ISpatialShared> list; Fsphere Q; Q.set(at, range); Fvector B; B.set(range, range, range);
	R.clear(); old_q_box(db, list, 0, mask, at, B);
	for (auto& S : list)
	{
		CObject* O = S->dcast_CObject();
		if (O && O != ignore && Q.intersect(S->spatial.sphere)) R.push_back(O);
	}
}

struct totals { u64 searches = 0, found = 0, empty = 0, wrong = 0; };
static void compare(scene& s, rng& r, totals& sum)
{
	Fvector at = s.place(r), size; const u32 kind = r() % 8;
	if (kind == 0) size.set(0, 0, 0);
	else if (kind == 1) size.set(real(r, 0, 300), real(r, 0, 300), real(r, 0, 300));
	else if (kind == 2) { size.set(8, 16, 24); at.set(floorf(at.x / 8) * 8, floorf(at.y / 8) * 8, floorf(at.z / 8) * 8); }
	else if (kind == 3) { const Fsphere& S = s.all[r() % s.all.size()]->sphere(); const float d = real(r, 0, 20); at = S.P; at.x += d; size.set(d - S.R, 1, 1); } // touches a sphere, or turned inside out
	else size.set(real(r, 0, 20), real(r, 0, 6), real(r, 0, 20));
	const u32 mask = r() % 3 ? u32(STYPE_COLLIDEABLE) : r() % 2 ? u32(STYPE_RENDERABLE | STYPE_LIGHTSOURCE) : u32(-1);
	const u32 options = r() % 4 ? 0 : u32(ISpatial_DB::O_ONLYFIRST);
	xr_vector<ISpatialShared> before, now; now.push_back(s.all[0]->SpatialComponent); // must be cleared
	old_q_box(s.db, before, options, mask, at, size);
	s.db.q_box(now, options, mask, at, size);
	bool same = before.size() == now.size();
	for (u32 i = 0; same && i < before.size(); ++i) same = before[i] == now[i];

	xr_vector<CObject*> near_before, near_now; near_now.push_back(nullptr);
	const CObject* ignore = r() % 2 ? s.all[r() % s.all.size()].get() : nullptr;
	old_nearest(s.db, near_before, mask, at, size.x, ignore);
	s.db.q_sphere_objects(near_now, mask, at, size.x, ignore);
	same &= near_before.size() == near_now.size() && std::equal(near_before.begin(), near_before.end(), near_now.begin());
	++sum.searches; sum.found += before.size(); sum.empty += before.empty(); sum.wrong += !same;
}

static int time_test()
{
	rng r(3); scene s(r, 0, 50, 1024); s.middle.set(137, 0, -211); std::vector<std::unique_ptr<char[]>> gaps;
	auto put = [&](u32 type, float reach, float radius) { gaps.emplace_back(new char[200 + r() % 3000]); s.all.emplace_back(new thing(&s.db, type, Fvector().set(137 + real(r, -reach, reach), real(r, 0, 2), -211 + real(r, -reach, reach)), radius, true)); s.all.back()->spatial_register(); };
	for (u32 i = 0; i < 200; ++i) put(types[0], 50, 1.1f);
	for (u32 i = 0; i < 150; ++i) put(types[1], 50, .4f);
	for (u32 i = 0; i < 2500; ++i) put(types[2], 400, real(r, .3f, 3)); // the level's things
	std::vector<char> other(64 << 20); volatile char sink = 0;
	enum { before, now, ways };
	for (float range : {2.f, 10.f, 150.f}) for (u32 cold = 0; cold < 2; ++cold)
	{
		std::vector<double> took[ways]; u64 found[ways] = {}; xr_vector<CObject*> list;
		for (u32 n = 0; n < (cold ? 200u : 3000u); ++n)
		{
			const Fvector at = s.all[r() % 200]->sphere().P;
			for (u32 i = 0; i < ways; ++i)
			{
				const u32 way = (i + n) % ways;
				if (cold) for (size_t k = 0; k < other.size(); k += 64) sink = sink + other[k];
				const double t0 = now_us();
				if (way == before) old_nearest(s.db, list, STYPE_COLLIDEABLE, at, range, nullptr); else s.db.q_sphere_objects(list, STYPE_COLLIDEABLE, at, range, nullptr);
				took[way].push_back(now_us() - t0); found[way] += list.size();
			}
		}
		for (auto& t : took) std::sort(t.begin(), t.end());
		printf("%5.0f m, cache %s: %7.2f us before, %7.2f now (medians), %.1f objects\n", range, cold ? "cold" : "warm", took[before][took[before].size() / 2], took[now][took[now].size() / 2], double(found[now]) / took[now].size());
		if (found[before] != found[now]) return 1;
	}
	return 0;
}

int main(int, char** argv)
{
	if (const char* fast = getenv("FAST")) g_fast_box = atoi(fast);
	if (!strcmp(argv[1], "time")) return time_test();
	const u64 searches = atoi(argv[1]); rng r(21); totals sum;
	while (sum.searches < searches)
	{
		static const float sizes[] = {8, 25, 50, 200, 900}, halves[] = {1024, 2048, 4096};
		scene s(r, 20 + r() % 700, sizes[r() % 5], halves[r() % 3]);
		for (u32 frame = 0; frame < 12; ++frame, s.change(r)) for (u32 i = 0; i < 200; ++i) compare(s, r, sum);
	}
	{
		ISpatial_DB none; xr_vector<ISpatialShared> list(1); xr_vector<CObject*> objects(1); const Fvector at = {0, 0, 0}, size = {1, 1, 1};
		none.q_box(list, 0, u32(-1), at, size); none.q_sphere_objects(objects, u32(-1), at, 1, nullptr);
		sum.wrong += list.size() != 1 || objects.size() != 0; // no tree: the first leaves its list alone, as before, GetNearest cleared it
	}
	printf("%llu searches, %.1f objects each, %llu empty: %llu differences\n", (unsigned long long)sum.searches, double(sum.found) / sum.searches, (unsigned long long)sum.empty, (unsigned long long)sum.wrong);
	if (!sum.found || sum.wrong || sum.empty > sum.searches * 3 / 4) { puts("box_search: FAILED"); return 1; }
	puts("box_search: passed");
	return 0;
}
