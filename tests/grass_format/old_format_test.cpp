// Feeds the same random grass to the engine of 16 December 2026 (its loops, copied from
// dfff52bb: DetailManager.cpp UpdateVisibleM, dx10DetailManager_VS.cpp hw_Render_dump,
// DetailManager_VS.cpp hw_Load_Geom) and to today's code for old shaders, and compares
// every draw: number of blades and all constants, bit for bit.
#include "stubs.h"
#include "DetailInstances.h"

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); if (++failures > 10) exit(1); } } while (0)

static u32 state = 7;
static u32 rnd() { state = state * 1664525u + 1013904223u; return state >> 8; }
static float rndf(float a, float b) { return a + (b - a) * float(rnd() & 0xffff) / 65535.f; }

// --- 16 December -------------------------------------------------------------------
struct Fmatrix
{
	float _11, _12, _13, _21, _22, _23, _31, _32, _33, _41, _42, _43;
};
struct OldItem
{
	float scale; Fmatrix mRotY, mRotY_calculated; u32 vis_ID; float c_hemi, c_sun, distance;
	Fvector position, normal; float alpha, alpha_target;
};
struct Draw
{
	xr_vector<Fvector4> array, exdata;
	bool operator==(const Draw& o) const
	{
		return array.size() == o.array.size() && exdata.size() == o.exdata.size() && !array.empty() &&
			!memcmp(array.data(), o.array.data(), array.size() * 16) &&
			(exdata.empty() || !memcmp(exdata.data(), o.exdata.data(), exdata.size() * 16));
	}
};
using OldVisible = xr_vector<xr_vector<OldItem*>*>;

struct Pass { bool shadow, local; float fade; Fvector light; float range; };

static xr_vector<Draw> december(OldVisible& vis, const Pass& pass)
{
	xr_vector<Draw> draws;
	Fvector4 c_storage[61 * 4], c_ExData[61];
	const u32 hw_BatchSize = 61;
	u32 dwBatch = 0;
	const auto flush = [&]
	{
		Draw d;
		d.array.assign(c_storage, c_storage + dwBatch * 4);
		d.exdata.assign(c_ExData, c_ExData + dwBatch);
		draws.push_back(d);
		dwBatch = 0;
	};
	const float fade_distance = pass.local ? -1.f : pass.fade;
	for (auto* items : vis)
		for (OldItem* I : *items)
		{
			OldItem& Instance = *I;
			if (pass.shadow && pass.local && pass.light.distance_to_sqr(Instance.position) >= pass.range * pass.range)
				continue;
			const u32 base = dwBatch * 4;
			float scale = 1.f;
			if (fade_distance <= -1)
				scale *= 1.0f - Instance.position.distance_to_xz_sqr(pass.light) * 0.005f;
			else if (Instance.distance > fade_distance)
				scale *= 1.0f - fabsf(Instance.distance - fade_distance) * 0.005f;
			if (scale <= 0 || Instance.alpha <= 0)
				break;
			Fmatrix& M = Instance.mRotY_calculated;
			c_storage[base + 0] = {M._11 * scale, M._21 * scale, M._31 * scale, M._41};
			c_storage[base + 1] = {M._12 * scale, M._22 * scale, M._32 * scale, M._42};
			c_storage[base + 2] = {M._13 * scale, M._23 * scale, M._33 * scale, M._43};
			const float h = Instance.c_hemi, s = Instance.c_sun;
			c_storage[base + 3] = {s, s, s, h};
			c_ExData[dwBatch] = {Instance.normal.x, Instance.normal.y, Instance.normal.z, Instance.alpha};
			if (++dwBatch == hw_BatchSize)
				flush();
		}
	if (dwBatch)
		flush();
	return draws;
}

// GoToValue of the old engine, once per frame instead of once per pass.
static void december_fade(OldVisible& vis, float dt)
{
	for (auto* items : vis)
		for (OldItem* i : *items)
		{
			const float diff = fabsf(i->alpha - i->alpha_target);
			if (diff - dt <= 0) i->alpha = i->alpha_target;
			else i->alpha += i->alpha < i->alpha_target ? dt : -dt;
		}
}

static short QC(float v)
{
	int t = iFloor(v * float(16384));
	if (t < -32768) t = -32768;
	if (t > 32767) t = 32767;
	return short(t & 0xffff);
}

// --- today ---------------------------------------------------------------------------
static xr_vector<Draw> today(const DetailSlotRefs& slots, u32 variant, u32 batch, bool has_exdata, const Pass& pass)
{
	xr_vector<Draw> draws;
	DetailOldInstance storage[61];
	Fvector4 extra[61];
	bool begun = false;
	detail_old_draw(slots, variant, batch,
		[&](const DetailSlotRef& slot)
		{
			if (pass.local)
				return detail_old_light_scale(*slot.old, pass.light, pass.range * pass.range);
			return pass.shadow ? detail_sun_scale(slot.distance, pass.fade) : 1.f;
		},
		[&](DetailOldInstance*& array, Fvector4*& exdata)
		{
			CHECK(!begun);
			begun = true;
			array = storage;
			exdata = has_exdata ? extra : nullptr;
			return true;
		},
		[&](u32 count)
		{
			CHECK(begun && count && count <= batch);
			begun = false;
			Draw d;
			d.array.assign(&storage[0].row[0], &storage[0].row[0] + count * 4);
			if (has_exdata)
				d.exdata.assign(extra, extra + count);
			draws.push_back(d);
		});
	CHECK(!begun);
	return draws;
}

struct Slot
{
	Fvector center; float distance = 0; bool hidden = false;
	xr_vector<OldItem> items; xr_vector<OldItem*> r_items[3];
	DetailOldPart part;
};

static void refresh(Slot& s)
{
	s.distance = rndf(1, 4400);
	for (auto& r : s.r_items) r.clear();
	s.part.reset(s.center, s.distance);
	bool hidden = s.hidden;
	for (u32 n = 0; n < s.items.size(); ++n)
	{
		OldItem& Item = s.items[n];
		if (rnd() % 5 == 0) { Item.alpha_target = 0; continue; } // too small to be drawn
		const float scale = Item.scale * rndf(0.01f, 1);
		const u32 vis_id = rnd() % 4 ? Item.vis_ID : 0;
		Fmatrix& M = Item.mRotY_calculated;
		M = Item.mRotY;
		M._11 *= scale; M._21 *= scale; M._31 *= scale;
		M._12 *= scale; M._22 *= scale; M._32 *= scale;
		M._13 *= scale; M._23 *= scale; M._33 *= scale;
		s.r_items[vis_id].push_back(&Item);
		if (s.hidden) { Item.alpha = 0; s.hidden = false; }
		Item.alpha_target = 1;
		Item.distance = s.distance;
		Item.position = s.center;

		// UpdateVisibleM today
		if (hidden) { s.part.blades[n].alpha = 0; hidden = false; }
		s.part.add(vis_id, n, scale);
	}
}

int main()
{
	u32 draws = 0, blades = 0, shrunk = 0, fading = 0;
	for (int round = 0; round < 60; ++round)
	{
		xr_vector<Slot> slots(rnd() % 200);
		for (Slot& s : slots)
		{
			s.center.set(rndf(-60, 60), rndf(-5, 5), rndf(-60, 60));
			for (u32 n = rnd() % (round % 3 ? 30 : 200); n; --n)
			{
				OldItem i{};
				float* m = &i.mRotY._11;
				for (int k = 0; k < 9; ++k) m[k] = rndf(-1, 1);
				i.mRotY._41 = s.center.x + rndf(-1, 1); i.mRotY._42 = s.center.y; i.mRotY._43 = s.center.z + rndf(-1, 1);
				i.scale = rndf(.1f, 1.5f); i.vis_ID = rnd() % 3;
				i.c_hemi = float(rnd() & 15) / 15.f; i.c_sun = float(rnd() & 15) / 15.f;
				i.normal.set(rndf(-1, 1), rndf(0, 1), rndf(-1, 1));
				s.items.push_back(i);
				const Fmatrix& M = i.mRotY; // cache_Decompress today
				s.part.blades.push_back({{M._11, M._12, M._13}, {M._21, M._22, M._23}, {M._31, M._32, M._33},
					{M._41, M._42, M._43}, i.c_sun, i.c_hemi, i.normal, 0.f});
			}
		}
		for (Slot& s : slots) refresh(s);

		for (int frame = 0; frame < 90; ++frame)
		{
			for (Slot& s : slots)
			{
				if (rnd() % 400 == 0) s.hidden = true;
				if (rnd() % 20 == 0) refresh(s);
			}
			const float dt = rndf(.005f, .04f);
			for (u32 v = 0; v < 3; ++v)
			{
				OldVisible vis; DetailSlotRefs refs;
				for (Slot& s : slots)
				{
					if (rnd() % 8 == 0) continue; // out of view: its fade stands still
					if (!s.r_items[v].empty()) vis.push_back(&s.r_items[v]);
					const u32 count = s.part.packed[v].items.size();
					if (count) refs.push_back({nullptr, count, s.part.distance, {}, {}, &s.part});
				}
				december_fade(vis, dt);
				for (const DetailSlotRef& r : refs) r.old->fade(v, dt);

				const Fvector light = slots.empty() ? Fvector{0, 0, 0} : slots[rnd() % slots.size()].center;
				const Pass passes[] = {{false, false, 99999.f, {}, 0}, {true, false, 1500.f, {}, 0},
					{true, true, -1.f, {light.x + rndf(-4, 4), light.y + 2, light.z}, rndf(3, 25)}};
				for (const Pass& p : passes)
				{
					const xr_vector<Draw> a = december(vis, p), b = today(refs, v, 61, true, p);
					CHECK(a.size() == b.size());
					for (u32 n = 0; n < _min(a.size(), b.size()); ++n)
					{
						CHECK(a[n] == b[n]);
						++draws; blades += a[n].exdata.size(); shrunk += p.shadow ? a[n].exdata.size() : 0;
						for (const Fvector4& e : a[n].exdata) fading += e.w < 1;
					}
				}
				// Smaller arrays and shaders without exdata: the same blades in the same order.
				const u32 batch = 1 + rnd() % 61;
				Draw all_a, all_b;
				for (const Draw& d : december(vis, passes[0])) all_a.array.insert(all_a.array.end(), d.array.begin(), d.array.end());
				for (const Draw& d : today(refs, v, batch, false, passes[0]))
				{
					CHECK(d.exdata.empty());
					all_b.array.insert(all_b.array.end(), d.array.begin(), d.array.end());
				}
				CHECK((all_a.array.empty() && all_b.array.empty()) || all_a == all_b);
			}
		}
	}
	CHECK(draws > 1000 && shrunk > 1000 && fading > 1000);

	for (int n = 0; n < 100000; ++n)
	{
		const Fvector p{rndf(-1, 1), rndf(-1, 3), rndf(-1, 1)};
		const float u = rndf(-3, 3), v = rndf(-3, 3), height = rndf(.1f, 3);
		const u32 blade = rnd() % 61;
		struct { float x, y, z; short u, v, t, mid; } old = {p.x, p.y, p.z, QC(u), QC(v), QC(p.y / height), short(blade * 4)};
		const DetailOldVertex now = detail_old_vertex(p, u, v, height, blade);
		CHECK(sizeof(old) == sizeof(now) && !memcmp(&old, &now, sizeof(now)));
	}
	printf("%u draws with %u blades equal (%u blades in shadow passes, %u fading in)\n", draws, blades, shrunk, fading);
	printf(failures ? "%d checks FAILED\n" : "all checks passed\n", failures);
	return failures != 0;
}
