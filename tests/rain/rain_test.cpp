// Rain over a level of the game, seen by somebody who stands and looks around, walks or runs, in the open and between
// houses: rays per frame and which of them were needed, and where the drops are.
//   rain_test LEVEL.cform LEVEL.ai OUT [FRAMES] [ONLY THIS WEATHER]
#define private public
#include "stdafx.h"
#include "Rain.h"
#undef private
#undef g_pGameLevel
#undef CObject
#undef Device
#define protected public
#include "xr_collide_form.h"
#undef protected
#include <fstream>
#include "../xrCDB/people.h"
#define Device the_rain_device

device the_device; IGameLevel* g_pGameLevel; materials GMLib;
static IRender the_render; IRender* Render = &the_render;
static Fmatrix one() { Fmatrix m; m.identity(); return m; }
XRCORE_API Fmatrix Fidentity = one();
xrXRC::xrXRC() {}
xrXRC::~xrXRC() {}
void CDB::COLLIDER::frustum_query(const CDB::MODEL*, const CFrustum&) {}
int CObjectSpace::GetNearest(xr_vector<ISpatialShared>&, xr_vector<CObject*>&, const Fvector&, float, CObject*) { return 0; }
CObjectSpace::CObjectSpace() {}
CObjectSpace::~CObjectSpace() {}

CRandom Random; rain_device the_rain_device; static rain_level level_; rain_level* the_rain_level = &level_; static game_persistent persistent; game_persistent* g_pGamePersistent = &persistent;
xr_atomic_u32 current_items; float r_rain_exp = 1, r_rain_k = 99;
extern int ps_rain_wrap __attribute__((weak)); // not there before the change
Fvector4 ps_ssfx_rain_1 = {1.7f, .06f, 1.f, 2.f}, ps_ssfx_rain_drops_setup = {5000, 15, 0, 0}; // GAMMA: axr_options.ltx

typedef std::vector<char> bytes;
static bytes read_file(const char* name)
{
	std::ifstream f(name, std::ios::binary);
	bytes b((std::istreambuf_iterator<char>(f)), {});
	if (b.empty()) { printf("cannot read %s\n", name); exit(2); }
	return b;
}

// Every ray of the rain comes through here
static CEffect_Rain* rain;
struct cast { u32 item; bool born; };
static std::vector<cast> casts; static bool counting = true;
BOOL rain_space::RayPick(const Fvector& s, const Fvector& d, float range, collide::rq_target tgt, collide::rq_result& R, CObject* ignore)
{
	if (counting)
	{
		const size_t at = (const char*)&d - (const char*)&rain->items.front();
		const u32 n = u32(at / sizeof(CEffect_Rain::Item));
		static std::vector<Fvector> last; if (last.size() < rain->items.size()) last.resize(rain->items.size(), Fvector().set(0, 0, 0));
		casts.push_back({n, !!memcmp(&last[n], &d, 12)}); // a moved drop keeps its direction
		last[n] = d;
	}
	return ::g_pGameLevel->ObjectSpace.RayPick(s, d, range, tgt, R, ignore);
}
static const bool one_by_one = getenv("ONE_BY_ONE"); // the plain ray instead: must give the same
BOOL rain_space::RayPickAmong(const Fvector& s, const Fvector& d, float range, collide::rq_target tgt, collide::rq_result& R, CObject* ignore, const spatial_ray_answers& objects, u32 ray)
{
	if (one_by_one)
		return RayPick(s, d, range, tgt, R, ignore);
	RayPick(s, d, 0.f, collide::rqtNone, R, ignore); // to be counted
	return ::g_pGameLevel->ObjectSpace.RayPickAmong(s, d, range, tgt, R, ignore, objects, ray);
}

int main(int argc, char** argv)
{
	if (getenv("WRAP")) ps_rain_wrap = 1;
	_mm_setcsr(_mm_getcsr() | 0x8040); // as in the engine's threads
	bytes cform = read_file(argv[1]), ai = read_file(argv[2]);
	g_pGameLevel = new IGameLevel;
	u32 h[3]; memcpy(h, cform.data(), 12);
	Fvector* verts = (Fvector*)(cform.data() + 36); CDB::TRI* tris = (CDB::TRI*)(verts + h[1]);
	g_pGameLevel->ObjectSpace.GetStaticModel()->build(verts, h[1], tris, h[2]);
	g_SpatialSpace = new ISpatial_DB;
	Fbox bounds; bounds.set(-1, -1, -1, 1, 1, 1); g_SpatialSpace->initialize(bounds);

	u32 vc; memcpy(&vc, ai.data() + 4, 4); float cell, size_y; memcpy(&cell, ai.data() + 8, 4); memcpy(&size_y, ai.data() + 12, 4);
	Fbox bb; memcpy(&bb, ai.data() + 16, 24);
	const u32 row = u32((bb.max.z - bb.min.z) / cell + 1.5f);
	std::map<std::pair<int, int>, float> ground; std::vector<Fvector> nodes;
	for (u32 v = 0; v < vc; ++v)
	{
		const u8* p = (const u8*)ai.data() + 56 + v * 23 + 18; const u32 xz = p[0] | p[1] << 8 | p[2] << 16; const u32 y = p[3] | p[4] << 8;
		nodes.push_back(Fvector().set(xz / row * cell + bb.min.x, y / 65535.f * size_y + bb.min.y, xz % row * cell + bb.min.z));
		ground[{int(std::floor(nodes.back().x)), int(std::floor(nodes.back().z))}] = nodes.back().y;
	}
	auto from_sky = [&](const Fvector& p, const Fvector& d) // is there a roof over p, against the direction d?
	{
		Fvector s; s.mad(p, d, -60); collide::rq_result R;
		return ::g_pGameLevel->ObjectSpace.RayPick(s, d, 59.9f, collide::rqtStatic, R, (CObject*)nullptr) != 0;
	};
	// The place with the fewest and one with many roofs within 19 m
	rng r(5); Fvector places[2]; float least = 2, most = -1; const Fvector down = {0.001f, -1, 0};
	for (u32 i = 0; i < 400; ++i)
	{
		const Fvector p = nodes[r() % nodes.size()]; u32 roofs = 0, all = 0;
		if (from_sky(Fvector().set(p.x, p.y + 1.7f, p.z), down)) continue;
		for (int x = -18; x <= 18; x += 3) for (int z = -18; z <= 18; z += 3)
		{
			auto g = ground.find({int(std::floor(p.x)) + x, int(std::floor(p.z)) + z}); if (g == ground.end()) continue;
			++all; roofs += from_sky(Fvector().set(p.x + x, g->second + 1.7f, p.z + z), down);
		}
		if (all < 130) continue;
		const float share = float(roofs) / all;
		if (share < least) { least = share; places[0] = p; }
		if (share > most && share < .5f) { most = share; places[1] = p; }
	}
	printf("roofs within 18 m: open %.0f %%, houses %.0f %%\n", least * 100, most * 100);

	// 200 people and 160 things within 40 m of each place
	CCF_Skeleton::wait_for_bones(true); GMLib.all.resize(17000);
	person* const objects = new person[720]; std::vector<person*> all;
	if (!getenv("NOBODY")) for (u32 n = 0; n < 720; ++n)
	{
		person* o = &objects[n]; const Fvector& p = places[n / 360]; o->kind = n % 360 < 200 ? 0 : 1; o->alive = !o->kind; o->yaw = real(r, -3, 3);
		do o->base = nodes[r() % nodes.size()]; while (o->base.distance_to_sqr(p) > 40 * 40);
		if (o->kind) o->thing(r, real(r, .1f, .8f)); else o->body(r);
		o->spatial_create(g_SpatialSpace, o, STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE | STYPE_RENDERABLE | STYPE_REACTTOSOUND); o->place(0, n);
		o->collidable.model = new CCF_Skeleton(o); o->spatial_register(); all.push_back(o);
	}

	FILE* out = fopen(argv[3], "wb");
	weather w; persistent.env.CurrentEnv = &w;
	static const struct { const char* name; float density, wind; } weathers[] = {{"night      ", .95f, 0}, {"w_foggy2   ", .5f, 275}, {"w_rain3    ", .55f, 530}, {"w_rain1    ", 1, 650}, {"w_storm1   ", 1, 900}};
	static const struct { const char* name; float speed, turn; } moves[] = {{"stands", 0, .5f}, {"runs  ", 5, .33f}};
	const float radius_list[] = {12.5f, 15, 25};
	for (float radius : radius_list) for (auto& wt : weathers) for (int place = 0; place < 2; ++place) for (auto& mv : moves)
	{
		if (argc > 5 && !strstr(wt.name, argv[5])) continue;
		if (radius != 15 && (place || &wt != &weathers[3])) continue; // the other sizes in one weather only
		ps_ssfx_rain_drops_setup.y = radius; persistent.ssfx_rain = radius != 12.5f;
		w.rain_density = wt.density; w.wind_velocity = wt.wind; w.wind_direction = 1;
		Random.seed(1); srand(1); rain = new CEffect_Rain;
		const float dt = 1 / 45.f; Fvector eye = places[place]; float yaw = 0; the_rain_device.dwTimeGlobal = 100000; the_rain_device.fTimeGlobal = 100;
		const u32 warm = 100, frames = argc > 4 ? atoi(argv[4]) : 400;
		double n_born = 0, n_moved = 0, n_vain = 0, n_items = 0, spent = 0, n_far = 0;
		std::vector<double> ring(40, 0), low(40, 0); double under = 0, tested = 0; std::vector<double> splash(40, 0); double side[4] = {};
		for (u32 f = 0; f < warm + frames; ++f)
		{
			the_rain_device.dwTimeDelta = 22; the_rain_device.dwTimeGlobal += 22; the_rain_device.fTimeDelta = dt; the_rain_device.fTimeGlobal += dt; ++the_rain_device.dwFrame;
			yaw += mv.turn * dt; the_rain_device.vCameraDirection.setHP(yaw, 0);
			eye.mad(the_rain_device.vCameraDirection, mv.speed * dt);
			auto g = ground.find({int(std::floor(eye.x)), int(std::floor(eye.z))}); if (g != ground.end()) eye.y = g->second;
			the_rain_device.vCameraPosition.set(eye.x, eye.y + 1.7f, eye.z);
			casts.clear();
			++the_device.dwFrame; if (!all.empty()) for (u32 n = place * 360; n < place * 360 + 200; ++n) { all[n]->place(f, n); all[n]->spatial_move(); }
			// Splashes: count what is about to hit
			if (f >= warm) for (auto& i : rain->items) if (i.dwTime_Hit < the_rain_device.dwTimeGlobal) { const float d = std::hypot(i.Phit.x - eye.x, i.Phit.z - eye.z); splash[std::min(39, int(d))] += 1; }
			const double t0 = now_us(); rain->UpdateItems(); const double t1 = now_us();
			if (f < warm) continue;
			spent += t1 - t0; n_items += rain->items.size();
			for (size_t i = 0; i < casts.size(); ++i)
			{
				const cast& c = casts[i];
				if (c.born) { ++n_born; n_vain += i + 1 < casts.size() && casts[i + 1].item == c.item; }
				else ++n_moved;
			}
			counting = false;
			for (u32 n = 0; n < rain->items.size(); ++n)
			{
				auto& i = rain->items[n]; const Fvector& e = the_rain_device.vCameraPosition; const float d = std::hypot(i.P.x - e.x, i.P.z - e.z); const int at = std::min(39, int(d));
				n_far += d > 18.75f;
				ring[at] += 1; if (i.P.y - e.y < 5 && i.P.y > e.y - 5) low[at] += 1;
				const float to_wind = -((i.P.x - e.x) * -std::sin(-w.wind_direction) + (i.P.z - e.z) * std::cos(-w.wind_direction)); side[to_wind > 0 ? (i.P.y > e.y + 8 ? 0 : 1) : (i.P.y > e.y + 8 ? 2 : 3)] += 1;
				if (n % 10 == f % 10 && f % 4 == 0) { ++tested; under += from_sky(i.P, i.D); }
			}
			counting = true;
			fwrite(rain->items.data(), sizeof(rain->items[0]), rain->items.size(), out);
		}
		const double F = frames;
		printf("%s radius %4.1f %s %s: %4.0f drops, %4.0f rays a frame = %4.0f new + %4.0f moved; in vain (moved at once) %4.0f; %.2f a fall; %4.0f us\n", wt.name, radius, place ? "houses" : "open  ", mv.name, n_items / F, (n_born + n_moved) / F, n_born / F, n_moved / F, n_vain / F, (n_born + n_moved) / n_born, spent / F);
		if (getenv("LOOK"))
		{
			printf("   drops per m2 by distance (2 m):"); for (int i = 0; i < 26; i += 2) printf(" %5.2f", (ring[i] + ring[i + 1]) / F / (PI * ((i + 2) * (i + 2) - i * i)));
			printf("\n   the same, at -5 to +5 m       :"); for (int i = 0; i < 26; i += 2) printf(" %5.2f", (low[i] + low[i + 1]) / F / (PI * ((i + 2) * (i + 2) - i * i)));
			printf("\n   splashes a frame              :"); double all = 0; for (int i = 0; i < 26; i += 2) { printf(" %5.2f", (splash[i] + splash[i + 1]) / F); all += splash[i] + splash[i + 1]; }
			printf(" = %.1f\n   to the wind high %.0f low %.0f, away high %.0f low %.0f; beyond 18.75 m %.1f; under a roof %.2f %%\n", all / F, side[0] / F, side[1] / F, side[2] / F, side[3] / F, n_far / F, 100 * under / tested);
		}
		rain->items.clear();
	}
	fclose(out);
	return 0;
}
