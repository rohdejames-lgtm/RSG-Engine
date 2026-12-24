// Compares the shared grass buffer with the per-pass copies it replaces, blade by
// blade. With a level.details file as argument it uses that level's real grass and
// prints counts and CPU times (terrain height and occlusion are not modelled).
#include "stubs.h"
#include "DetailInstances.h"
#include <chrono>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); if (++failures > 10) exit(1); } } while (0)

// --- the code before the change ------------------------------------------------
struct OldItem // CDetailManager::SlotItem
{
	Fvector hpb; float scale_calculated; Fvector pos; float c_hemi, c_sun, distance;
	Fvector position, normal; float alpha, alpha_target, scale; u8 vis_ID;
};
struct OldVisible { DetailInstance data; float distance; };
struct OldRange { u32 model, first, count; };
struct Pass { bool shadow, local; float fade; Fvector light; float range_sqr; };

struct OldFrame
{
	xr_vector<OldVisible> instances;
	xr_vector<OldRange> models[3];
};

static u32 old_pass(const OldFrame& f, u32 variant, const Pass& pass, DetailInstance* storage, xr_vector<u32>* counts)
{
	u32 total = 0;
	for (const OldRange& m : f.models[variant])
	{
		u32 n = 0;
		for (u32 i = m.first; i < m.first + m.count; ++i)
		{
			const OldVisible& in = f.instances[i];
			float s = 1.f;
			if (pass.local)
			{
				if (pass.light.distance_to_sqr(in.data.pos) >= pass.range_sqr) continue;
				s -= in.data.pos.distance_to_xz_sqr(pass.light) * 0.005f;
			}
			else if (pass.shadow && in.distance > pass.fade)
				s -= (in.distance - pass.fade) * 0.005f;
			if (s <= 0.f) continue;
			DetailInstance d = in.data;
			d.scale *= s;
			storage[total++] = d;
			++n;
		}
		if (counts) counts->push_back(n);
	}
	return total;
}

// --- a frame of grass ----------------------------------------------------------
struct Part { u32 model; xr_vector<OldItem*> items; xr_vector<const OldItem*> r_items[3]; DetailSlotInstances packed[3]; };
struct Slot { Fvector center; float dist; xr_vector<Part> parts; };
static xr_vector<Slot> slots;
static u32 model_count;

static u32 rnd_state = 1;
static u32 rnd() { rnd_state = rnd_state * 1664525u + 1013904223u; return rnd_state >> 8; }
static float rndf(float a, float b) { return a + (b - a) * float(rnd() & 0xffff) / 65535.f; }

static DetailInstance pack(const OldItem& i)
{ return {i.hpb, i.scale_calculated, i.pos, i.c_hemi, {i.normal.x, i.normal.y, i.normal.z, 1.f}}; }

static void refresh(Slot& s, float R_pix, float cheap)
{
	for (Part& p : s.parts)
	{
		for (int v = 0; v < 3; ++v) { p.r_items[v].clear(); p.packed[v].reset(s.dist); }
		for (OldItem* i : p.items)
		{
			if (i->scale_calculated <= 0) continue;
			const float ssa = i->scale_calculated * i->scale_calculated * R_pix / s.dist;
			const u32 v = ssa > cheap ? i->vis_ID : 0;
			i->distance = s.dist;
			p.r_items[v].push_back(i);
			p.packed[v].add(pack(*i));
		}
	}
}

static void old_frame(OldFrame& f, xr_vector<xr_vector<const xr_vector<const OldItem*>*>>* vis)
{
	f.instances.clear_not_free();
	for (u32 v = 0; v < 3; ++v)
	{
		f.models[v].clear_not_free();
		for (u32 m = 0; m < model_count; ++m)
		{
			if (vis[v][m].empty()) continue;
			const u32 first = f.instances.size();
			for (auto* list : vis[v][m])
				for (const OldItem* c : *list)
				{
					OldItem* i = const_cast<OldItem*>(c);
					const float diff = fabsf(i->alpha - i->alpha_target); // alpha fade kept by the old loop
					if (diff <= 0.016f) i->alpha = i->alpha_target; else i->alpha += 0.016f;
					f.instances.push_back({pack(*i), i->distance});
				}
			f.models[v].push_back({m, first, f.instances.size() - first});
		}
	}
}

struct NewFrame { DetailSlotRefs lists[3][64]; xr_vector<DetailModelRange> models[3]; };

static void list_slots(NewFrame& f, xr_vector<xr_vector<const xr_vector<const OldItem*>*>>* vis)
{
	for (u32 v = 0; v < 3; ++v)
	{
		for (u32 m = 0; m < model_count; ++m) { f.lists[v][m].clear_not_free(); vis[v][m].clear_not_free(); }
		for (Slot& s : slots) for (Part& p : s.parts)
		{
			if (!p.r_items[v].empty()) vis[v][p.model].push_back(&p.r_items[v]);
			const auto& k = p.packed[v];
			if (!k.items.empty()) f.lists[v][p.model].push_back({k.items.data(), k.items.size(), k.distance, k.min, k.max});
		}
		f.models[v].clear_not_free();
		for (u32 m = 0; m < model_count; ++m)
		{
			u32 n = 0; for (auto& r : f.lists[v][m]) n += r.count;
			if (n) f.models[v].push_back({m, n, &f.lists[v][m], 0, 0, 0, 0});
		}
	}
}

static u32 layout(NewFrame& f, bool sun, float fade)
{
	u32 end = 0;
	for (auto& models : f.models) for (auto& m : models) end = detail_layout(m, detail_align(end), sun, fade);
	return end;
}

static u32 light_pass(const NewFrame& f, u32 v, const Pass& p, DetailInstance* out, u64* skipped = nullptr)
{
	u32 n = 0;
	for (const auto& m : f.models[v]) for (const auto& s : *m.slots)
	{
		if (detail_slot_unlit(s, p.light, p.range_sqr)) { if (skipped) *skipped += s.count; continue; }
		for (u32 i = 0; i < s.count; ++i)
		{
			const float k = detail_light_scale(s.items[i].pos, p.light, p.range_sqr);
			if (k <= 0.f) continue;
			DetailInstance d = s.items[i]; d.scale *= k; out[n++] = d;
		}
	}
	return n;
}

static bool less(const DetailInstance& a, const DetailInstance& b) { return memcmp(&a, &b, 48) < 0; }
static bool same_set(xr_vector<DetailInstance> a, xr_vector<DetailInstance> b)
{
	if (a.size() != b.size()) return false;
	std::sort(a.begin(), a.end(), less); std::sort(b.begin(), b.end(), less);
	return a.empty() || !memcmp(a.data(), b.data(), a.size() * 48);
}

static double ms(std::chrono::steady_clock::time_point a) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); }
template <class F> double best_ms(F f) { xr_vector<double> t; for (int i = 0; i < 25; ++i) { auto a = std::chrono::steady_clock::now(); f(); t.push_back(ms(a)); } std::sort(t.begin(), t.end()); return t[12]; }

static void compare(float fade, bool print)
{
	static OldFrame of; static NewFrame nf;
	static xr_vector<xr_vector<const xr_vector<const OldItem*>*>> vis[3];
	for (auto& v : vis) v.resize(model_count);
	list_slots(nf, vis);
	old_frame(of, vis);
	const u32 total = of.instances.size();
	xr_vector<DetailInstance> a(total + 1), b;

	for (int sun = 0; sun < 2; ++sun)
	{
		const u32 end = layout(nf, sun, fade);
		DetailInstance poison; memset((void*)&poison, 0xCD, 48);
		b.assign(end + 1, poison);
		u32 used = 0;
		for (auto& models : nf.models) for (auto& m : models)
		{
			CHECK(m.first % DetailViewStep == 0 && m.sun_faded_first % DetailViewStep == 0);
			CHECK(m.first >= used); used = m.first + _max(m.count, m.sun_faded_count ? m.sun_faded_first - m.first + m.sun_faded_count : 0u);
			detail_fill(b.data(), m, sun, fade);
		}
		CHECK(used <= end); CHECK(!memcmp(&b[end], &poison, 48));
		for (u32 v = 0; v < 3; ++v)
		{
			xr_vector<u32> counts; old_pass(of, v, {false, false, 99999.f, {}, 0}, a.data(), &counts);
			CHECK(counts.size() == nf.models[v].size());
			u32 at = 0;
			for (u32 i = 0; i < counts.size(); ++i)
			{
				const auto& m = nf.models[v][i];
				CHECK(counts[i] == m.count);
				if (!sun) CHECK(!memcmp(&a[at], &b[m.first], m.count * 48)); // same blades, same order
				else CHECK(same_set({a.begin() + at, a.begin() + at + m.count}, {b.begin() + m.first, b.begin() + m.first + m.count}));
				at += counts[i];
			}
			if (!sun) continue;
			counts.clear(); old_pass(of, v, {true, false, fade, {}, 0}, a.data(), &counts); at = 0;
			for (u32 i = 0; i < counts.size(); ++i)
			{
				const auto& m = nf.models[v][i];
				xr_vector<DetailInstance> s(b.begin() + m.first, b.begin() + m.first + m.sun_count);
				s.insert(s.end(), b.begin() + m.sun_faded_first, b.begin() + m.sun_faded_first + m.sun_faded_count);
				CHECK(same_set({a.begin() + at, a.begin() + at + counts[i]}, s));
				at += counts[i];
			}
		}
	}
	u64 skipped = 0, lit = 0, tests = 0;
	xr_vector<DetailInstance> c(total + 1);
	for (int l = 0; l < 40; ++l)
	{
		const Slot& s = slots[rnd() % slots.size()];
		Pass p{true, true, -1.f, {s.center.x + rndf(-9, 9), s.center.y + rndf(-1, 8), s.center.z + rndf(-9, 9)}, 0};
		const float r = rndf(1, 40); p.range_sqr = r * r;
		for (u32 v = 0; v < 3; ++v)
		{
			const u32 n = old_pass(of, v, p, a.data(), nullptr), k = light_pass(nf, v, p, c.data(), &skipped);
			CHECK(n == k && !memcmp(a.data(), c.data(), n * 48)); lit += n;
		}
		tests += total;
	}
	if (!print) return;

	u32 ranges = 0, refs = 0, faded = 0, near_n = 0;
	const u32 end = layout(nf, true, fade);
	for (auto& models : nf.models) for (auto& m : models) { ++ranges; refs += m.slots->size(); faded += m.sun_faded_count; near_n += m.sun_count; }
	b.resize(end + 1);
	printf("blades %u, slot lists %u, model ranges (draws per pass) %u, upload %.2f MB; sun draws %u + %u shrunk copies\n",
		total, refs, ranges, total * 48 / 1048576., near_n, faded);
	const double told = best_ms([&] { old_frame(of, vis); });
	const double tpass = best_ms([&] { for (u32 v = 0; v < 3; ++v) old_pass(of, v, {false, false, 99999.f, {}, 0}, a.data(), nullptr); });
	const double tsun = best_ms([&] { for (u32 v = 0; v < 3; ++v) old_pass(of, v, {true, false, fade, {}, 0}, a.data(), nullptr); });
	const double tfill = best_ms([&] { layout(nf, false, 0); for (auto& ms_ : nf.models) for (auto& m : ms_) detail_fill(b.data(), m, false, 0); });
	const double tfillsun = best_ms([&] { layout(nf, true, fade); for (auto& ms_ : nf.models) for (auto& m : ms_) detail_fill(b.data(), m, true, fade); });
	const Pass lp{true, true, -1.f, slots[slots.size() / 2].center, 400.f};
	const double tl0 = best_ms([&] { for (u32 v = 0; v < 3; ++v) old_pass(of, v, lp, a.data(), nullptr); });
	const double tl1 = best_ms([&] { for (u32 v = 0; v < 3; ++v) light_pass(nf, v, lp, c.data()); });
	const double tref = best_ms([&] { for (u32 i = 0; i < slots.size(); i += 22) refresh(slots[i], 1e9f, 0.f); });
	printf("before: gather %.3f ms + copy per pass: main %.3f, each sun cascade %.3f, a light %.3f\n", told, tpass, tsun, tl0);
	printf("after:  one fill %.3f ms without / %.3f with sun shadows; main and cascades copy nothing; a light %.3f; refresh of 1/22 of the slots (old + new lists) %.3f\n",
		tfill, tfillsun, tl1, tref);
	printf("lights: %.1f%% of blade tests skipped, %.2f%% of blades lit\n", 100. * skipped / tests, 100. * lit / tests);
}

static xr_vector<OldItem*> pool;
static OldItem* new_item()
{
	// Freed and reused pool cells: neighbours in a slot are not neighbours in memory for long.
	if (pool.empty()) { auto* b = (OldItem*)calloc(4096, sizeof(OldItem)); for (int i = 4095; i >= 0; --i) pool.push_back(b + i); }
	OldItem* i = pool.back(); pool.pop_back(); return i;
}

static void random_scene(u32 n)
{
	slots.clear(); model_count = 1 + rnd() % 8;
	for (u32 i = 0; i < n; ++i)
	{
		Slot s; s.center.set(rndf(-100, 100), rndf(-5, 5), rndf(-100, 100));
		s.dist = i % 7 ? s.center.x * s.center.x + s.center.z * s.center.z : 4043.0f; // some exactly at the fade start
		const u32 parts = rnd() % 5;
		for (u32 p = 0; p < parts; ++p)
		{
			Part q; q.model = rnd() % model_count;
			for (u32 k = rnd() % 20; k; --k)
			{
				OldItem* it = new_item();
				*it = {{rndf(0, 6), rndf(-1, 1), rndf(-1, 1)}, rndf(-.1f, 1), {s.center.x + rndf(-1, 1), s.center.y, s.center.z + rndf(-1, 1)},
					rndf(-1, 1), 0, 0, s.center, {0, 1, 0}, 0, 1, 1, u8(rnd() % 3)};
				q.items.push_back(it);
			}
			s.parts.push_back(q);
		}
		refresh(s, rndf(0, 1) < .5f ? 1e9f : 0.f, 1.f);
		slots.push_back(s);
	}
	if (slots.empty()) slots.push_back({});
}

// --- real level data -------------------------------------------------------------
struct Rng { s32 h; s32 i() { h = s32(u32(h) * 214013u + 2531011u); return (h >> 16) & 0x7fff; } s32 i(s32 m) { return i() % m; }
	float f(float a, float b) { return a + (b - a) * float(i()) / 32767.f; } };

static float lerp4(const float* b, u32 x, u32 y, u32 n)
{
	const float fx = float(x) / n, fy = float(y) / n, ix = 1 - fx, iy = 1 - fy;
	return (iy * (b[0] * ix + b[1] * fx) + fy * (b[2] * ix + b[3] * fx) + ix * (b[0] * iy + b[2] * fy) + fx * (b[1] * iy + b[3] * fy)) / 2;
}

static int real_level(const char* file, int radius, float density, float height, u32 w, u32 h, float fov)
{
	FILE* f = fopen(file, "rb"); if (!f) return 1;
	fseek(f, 0, SEEK_END); xr_vector<u8> d(ftell(f)); rewind(f); if (fread(d.data(), 1, d.size(), f) != d.size()) return 1; fclose(f);
	auto chunk = [&](u32 b, u32 e, u32 id, u32& s, u32& n) { while (b + 8 <= e) { u32 t[2]; memcpy(t, &d[b], 8); if ((t[0] & 0x7fffffff) == id) { s = b + 8; n = t[1]; return true; } b += 8 + t[1]; } return false; };
	u32 s = 0, n = 0, hd[6]; if (!chunk(0, d.size(), 0, s, n)) return 1; memcpy(hd, &d[s], 24);
	const int ox = int(hd[2]), oz = int(hd[3]), sx = hd[4], sz = hd[5]; model_count = hd[1];
	if (hd[0] != 3 || model_count > 64) return 1;
	struct M { float r2, lo, hi; bool still; }; xr_vector<M> models;
	u32 ms_ = 0, mn = 0; chunk(0, d.size(), 1, ms_, mn);
	for (u32 m = 0; m < model_count; ++m)
	{
		chunk(ms_, ms_ + mn, m, s, n); u32 p = s; for (int k = 0; k < 2; ++k) { while (d[p]) ++p; ++p; }
		u32 fl, nv; float lo, hi; memcpy(&fl, &d[p], 4); memcpy(&lo, &d[p + 4], 4); memcpy(&hi, &d[p + 8], 4); memcpy(&nv, &d[p + 12], 4); p += 20;
		Fvector a{1e9f, 1e9f, 1e9f}, b{-1e9f, -1e9f, -1e9f};
		for (u32 v = 0; v < nv; ++v) { Fvector q; memcpy(&q, &d[p + v * 20], 12); a.min(q); b.max(q); }
		models.push_back({a.distance_to_sqr(b) / 4, lo, hi, (fl & 1) != 0});
	}
	u32 ds = 0; chunk(0, d.size(), 2, ds, n);
	int magic[4][4] = {{0, 14, 3, 13}, {11, 5, 8, 6}, {12, 2, 15, 1}, {7, 9, 4, 10}}, dither[16][16]; const float mf = 254.f / 16;
	for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) for (int k = 0; k < 4; k++) for (int l = 0; l < 4; l++) dither[4 * k + i][4 * l + j] = int(.5 + magic[i][j] * mf + magic[k][l] / 16. * mf);

	const int half = radius / 4 * 2; const float fade = 2.f * half - .5f, fade2 = fade * fade;
	const float discard = 49.f / (float(w * h) * (90.f / fov) * (90.f / fov) * (1e-5f + 1.f)); // r__ssa_discard 7, LOD 1
	const u32 dsz = u32(ceilf(2.f / density));
	// Look along the grid from the window with the most grass slots.
	int bx = 0, bz = 0; long best = -1;
	for (int z = half; z < sz - half; z += half / 2) for (int x = half; x < sx - half; x += half / 2)
	{
		long c = 0; for (int j = -half; j <= half; j += 3) for (int i = -half; i <= half; i += 3) { u32 id[2]; memcpy(id, &d[ds + 16 * ((z + j) * sx + x + i)], 8); c += (((id[0] >> 20) & 63) != 63); }
		if (c > best) { best = c; bx = x; bz = z; }
	}
	slots.clear(); u32 window = 0;
	const float th = tanf(fov * 3.14159265f / 360) * w / h, ex = float((bx - ox) * 2), ez = float((bz - oz) * 2);
	for (int j = -half; j <= half; ++j) for (int i = -half; i <= half; ++i)
	{
		const int gx = bx + i, gz = bz + j; if (gx < 0 || gz < 0 || gx >= sx || gz >= sz) continue;
		u32 q[2]; const u8* sp = &d[ds + 16 * (gz * sx + gx)]; memcpy(q, sp, 8);
		const u32 id[4] = {(q[0] >> 20) & 63, (q[0] >> 26) & 63, q[1] & 63, (q[1] >> 6) & 63};
		if (id[0] == 63 && id[1] == 63 && id[2] == 63 && id[3] == 63) continue;
		++window;
		Slot sl; const float wx = float((gx - ox) * 2), wz = float((gz - oz) * 2);
		sl.center.set(wx + 1, 0, wz + 1);
		const float rx = sl.center.x - ex, rz = sl.center.z - ez; sl.dist = rx * rx + rz * rz;
		if (sl.dist > fade2 || rz < -1.5f || fabsf(rx) > rz * th + 1.5f * sqrtf(1 + th * th)) continue; // outside the view
		float pal[4][4]; for (int k = 0; k < 4; ++k) { u16 v; memcpy(&v, sp + 8 + 2 * k, 2); for (int c = 0; c < 4; ++c) pal[k][c] = 255.f * ((v >> (4 * c)) & 15) / 15.f; }
		Part parts[4]; for (int k = 0; k < 4; ++k) parts[k].model = id[k];
		Rng r{s32(0x12071980 ^ (u32(gx) * 7919u + u32(gz) * 104729u))};
		const float alpha = sl.dist < 1 ? 0 : (sl.dist - 1) / (fade2 - 1);
		for (u32 z = 0; z <= dsz; ++z) for (u32 x = 0; x <= dsz; ++x)
		{
			const u32 ax = r.i(16), az = r.i(16); int sel[4], ns = 0; const u32 cx = _min(x, dsz - 1), cz = _min(z, dsz - 1);
			for (int k = 0; k < 4; ++k) if (id[k] != 63 && int(floorf(lerp4(pal[k], cx, cz, dsz) + .5f)) > dither[(cx + ax) % 16][(cz + az) % 16]) sel[ns++] = k;
			if (!ns) continue;
			const int k = sel[r.i(ns)]; const M& m = models[id[k]];
			OldItem* it = new_item(); memset((void*)it, 0, sizeof *it);
			it->pos.set(wx + 2.f * x / dsz + r.f(-density / 1.7f, density / 1.7f), 0, wz + 2.f * z / dsz + r.f(-density / 1.7f, density / 1.7f));
			it->hpb.set(r.f(0, 6.28f), 0, 0); it->normal.set(0, 1, 0); it->c_hemi = .5f; it->alpha_target = 1;
			it->vis_ID = m.still ? 0 : (r.i(3) == 0 ? 2 : 1);
			float sc = r.f(m.lo * .5f, m.hi * .9f) * height * (1 - alpha); const float ssa = sc * sc * m.r2 / sl.dist;
			if (ssa < discard || (ssa < 4 * discard && r.f(0, 1) > powf((ssa - discard) / (3 * discard), .5f))) sc = 0; // not drawn
			if (ssa <= 16 * discard) it->vis_ID = 0;
			it->scale_calculated = sc; parts[k].items.push_back(it);
		}
		for (auto& p : parts) if (!p.items.empty()) sl.parts.push_back(p);
		refresh(sl, 1e9f, 0.f);
		slots.push_back(sl);
	}
	const char* name = strstr(file, "level_"); 
	printf("%s: radius %d density %.2f %ux%u: %u models, %u grass slots in the window, %u in view\n", name ? name : file, radius, density, w, h, model_count, window, slots.size());
	if (slots.empty()) return 0;
	compare(fade2 * .35f, true);
	return 0;
}

int main(int argc, char** argv)
{
	if (argc > 1)
	{
		// GRASS="radius density height"; without it G.A.M.M.A.'s settings.
		int radius = 110; float density = .25f, height = .5f;
		if (const char* e = getenv("GRASS")) sscanf(e, "%d %f %f", &radius, &density, &height);
		for (int i = 1; i < argc; ++i)
			if (real_level(argv[i], radius, density, height, 1920, 1080, 55)) { printf("cannot read %s\n", argv[i]); ++failures; }
	}
	else
		for (int i = 0; i < 60; ++i) { random_scene(i < 3 ? i : 20 + rnd() % 900); compare(4043.0f, false); }
	printf(failures ? "%d checks FAILED\n" : "all checks passed\n", failures);
	return failures != 0;
}
