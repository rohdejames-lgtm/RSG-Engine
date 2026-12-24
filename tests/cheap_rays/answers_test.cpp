// 200 people in a fight on a level of the game, with obstacles, things and glass between them: what everybody sees
// (Feel::Vision::o_trace), where the feet are put (ik_foot_collider::collide), and rays of all kinds
// (CObjectSpace::RayPick, RayTest, RayQuery). Every answer goes to a file, bit for bit, so that two builds of the
// engine's files can be compared.
//   answers_test LEVEL.cform LEVEL.ai gamemtl.xr OUT FRAMES THREADS SIGHT_RAYS [PLACE]
#include "stdafx.h"
#define private public
#define protected public
#include "../xrEngine/Feel_Vision.h"
#include "../xrEngine/xr_collide_form.h"
#undef private
#undef protected
#include "ik_foot_collider.h"
#include <fstream>

device the_device; IGameLevel* g_pGameLevel; materials GMLib; BOOL g_ai_enhanced_vision = FALSE;
static IRender the_render; IRender* Render = &the_render;
static Fmatrix one() { Fmatrix m; m.identity(); return m; }
XRCORE_API Fmatrix Fidentity = one();
// Not used here
xrXRC::xrXRC() {}
xrXRC::~xrXRC() {}
void CDB::COLLIDER::frustum_query(const CDB::MODEL*, const CFrustum&) {}
void ISpatial_DB::q_frustum(xr_vector<ISpatialShared>&, u32, u32, const CFrustum&) {}
int CObjectSpace::GetNearest(xr_vector<ISpatialShared>&, xr_vector<CObject*>&, const Fvector&, float, CObject*) { return 0; }
CObjectSpace::CObjectSpace() {}
CObjectSpace::~CObjectSpace() {}

typedef std::vector<char> bytes;
static bytes read_file(const char* name)
{
	std::ifstream f(name, std::ios::binary);
	bytes b((std::istreambuf_iterator<char>(f)), {});
	if (b.empty()) { printf("cannot read %s\n", name); exit(2); }
	return b;
}
static const char* chunk(const char* p, const char* end, u32 id, u32& size)
{
	while (p + 8 <= end)
	{
		u32 h[2]; memcpy(h, p, 8);
		if (h[0] == id) { size = h[1]; return p + 8; }
		p += 8 + h[1];
	}
	return 0;
}
// Material numbers of the level file are the ids of the library here, and the index too
static void read_materials(const bytes& b)
{
	GMLib.all.resize(1 << 14); u32 size;
	const char* list = chunk(b.data(), b.data() + b.size(), 0x1002, size);
	for (const char *p = list, *end = list + size; p < end;)
	{
		u32 h[2]; memcpy(h, p, 8); p += 8;
		u32 s, id; const char* m = chunk(p, p + h[1], 0x1000, s); memcpy(&id, m, 4);
		const char* f = chunk(p, p + h[1], 0x1003, s); float v; memcpy(&v, f + 8, 4);
		if (id < GMLib.all.size()) { GMLib.all[id].fVisTransparencyFactor = v; if (v > 0) GMLib.all[id].Flags.f = SGameMtl::flPassable; }
		p += h[1];
	}
}

#include "../xrCDB/people.h"

struct eyes : Feel::Vision
{
	eyes(CObject* o) : Feel::Vision(o) {}
	bool feel_vision_isRelevant(CObject*) override { return true; }
	float feel_vision_mtl_transp(CObject* O, u32 element) override
	{
		if (O) return GMLib.GetMaterialByIdx(PKinematics(O->Visual())->LL_GetData(u16(element)).game_mtl_idx)->fVisTransparencyFactor;
		return GMLib.GetMaterialByIdx((g_pGameLevel->ObjectSpace.GetStaticTris() + element)->material)->fVisTransparencyFactor;
	}
};

static FILE* out;
struct note
{
	std::vector<u32> words;
	template <class T> void add(const T& v) { static_assert(sizeof(T) % 4 == 0, ""); const u32* p = (const u32*)&v; words.insert(words.end(), p, p + sizeof(T) / 4); }
};

int main(int argc, char** argv)
{
	if (argc < 8) { puts("see the first lines of this file"); return 2; }
	bytes cform = read_file(argv[1]), ai = read_file(argv[2]);
	read_materials(read_file(argv[3]));
	GMLib.all[16000].fVisTransparencyFactor = 0; GMLib.all[16001].fVisTransparencyFactor = .7f; GMLib.all[16002].fVisTransparencyFactor = 1;
	out = fopen(argv[4], "wb");
	const u32 frames = atoi(argv[5]), threads = atoi(argv[6]);
	g_sight_rays = atoi(argv[7]);

	g_pGameLevel = new IGameLevel;
	u32 h[3]; memcpy(h, cform.data(), 12);
	Fvector* verts = (Fvector*)(cform.data() + 36); CDB::TRI* tris = (CDB::TRI*)(verts + h[1]);
	g_pGameLevel->ObjectSpace.GetStaticModel()->build(verts, h[1], tris, h[2]);
	g_SpatialSpace = new ISpatial_DB;
	Fbox bounds; bounds.set(-1, -1, -1, 1, 1, 1); g_SpatialSpace->initialize(bounds);
	CCF_Skeleton::wait_for_bones(true); // or the answers depend on which thread is first

	// Everybody stands on the AI map, within 50 m of one place
	u32 vc; memcpy(&vc, ai.data() + 4, 4); float cell, size_y; memcpy(&cell, ai.data() + 8, 4); memcpy(&size_y, ai.data() + 12, 4);
	Fbox bb; memcpy(&bb, ai.data() + 16, 24);
	const u32 row = u32((bb.max.z - bb.min.z) / cell + 1.5f);
	auto place = [&](u32 v)
	{
		const u8* p = (const u8*)ai.data() + 56 + v * 23 + 18; const u32 xz = p[0] | p[1] << 8 | p[2] << 16; const u32 y = p[3] | p[4] << 8;
		return Fvector().set(xz / row * cell + bb.min.x, y / 65535.f * size_y + bb.min.y, xz % row * cell + bb.min.z);
	};
	rng r(argc > 8 ? atoi(argv[8]) : 7);
	std::vector<Fvector> near_by; Fvector middle;
	while (near_by.size() < 5000)
	{
		near_by.clear(); middle = place(r() % vc);
		for (u32 i = 0; i < vc; ++i) { const Fvector p = place(i); if (p.distance_to_sqr(middle) < 50 * 50) near_by.push_back(p); }
	}

	static const u32 seen = STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE | STYPE_RENDERABLE, obstacle = STYPE_OBSTACLE | STYPE_COLLIDEABLE;
	std::vector<person*> all;
	// Side by side: the order of the addresses, which the engine sorts by, is that of the numbers in every build
	person* const objects = new person[400];
	auto put = [&](u32 kind, u32 type, float size)
	{
		person* o = &objects[all.size()]; o->kind = kind; o->alive = kind == 0; o->base = near_by[r() % near_by.size()]; o->yaw = real(r, -3, 3);
		if (kind) o->thing(r, size); else o->body(r);
		o->spatial_create(g_SpatialSpace, o, type); o->place(0, u32(all.size()));
		o->collidable.model = new CCF_Skeleton(o); o->spatial_register(); all.push_back(o);
	};
	const u32 people = 200;
	for (u32 i = 0; i < people; ++i) put(0, seen | STYPE_REACTTOSOUND, 0);
	for (u32 i = 0; i < 40; ++i) put(1, obstacle | (i % 3 ? 0 : STYPE_VISIBLEFORAI) | (i % 7 ? 0 : STYPE_FEELVISIONIGNORE), real(r, .4f, 1.2f));
	for (u32 i = 0; i < 100; ++i) put(2, seen, real(r, .1f, .4f));
	for (u32 i = 0; i < 20; ++i) put(3, seen | STYPE_FEELVISIONIGNORE, real(r, .1f, .4f));

	std::vector<eyes*> sight; std::vector<ik_foot_collider> feet(people * 2);
	for (u32 i = 0; i < people; ++i) sight.push_back(new eyes(all[i]));

	std::vector<double> t_sight, t_feet, t_mesh, t_rain; u64 items = 0, visible = 0, on_ground = 0, dynamic_hits = 0;
	for (u32 frame = 1; frame <= frames; ++frame)
	{
		++the_device.dwFrame;
		std::thread([&] { for (u32 i = 0; i < all.size(); ++i) { all[i]->place(frame, i); all[i]->spatial_move(); } }).join();
		std::vector<note> notes(people); std::vector<double> times(threads * 4);
		std::atomic<u32> next{0}, ready{0}; std::vector<std::thread> pool;
		for (u32 t = 0; t < threads; ++t)
			pool.emplace_back([&, t]
			{
				++ready; while (ready < threads) _mm_pause();
				for (u32 n; (n = next++) < people;)
				{
					points.seed(frame * 1000 + n);
					person& me = *all[n]; eyes& e = *sight[n];
					Fvector eye; me.visual->LL_GetTransform(4).transform_tiny(eye, Fvector().set(0, 0, .1f)); me.xform.transform_tiny(eye);
					e.seen.clear();
					for (person* o : all)
					{
						if (!(o->SpatialComponent->spatial.type & STYPE_VISIBLEFORAI)) continue;
						Fvector d; d.sub(o->SpatialComponent->spatial.sphere.P, eye);
						if (d.dotproduct(me.xform.k) > .5f * d.magnitude()) e.seen.push_back(o);
					}
					std::sort(e.seen.begin(), e.seen.end());
					e.seen.resize(std::remove(e.seen.begin(), e.seen.end(), &me) - e.seen.begin());
					const double t0 = now_us();
					if (frame % 3 != n % 3) e.feel_vision_update(eye, .1f, n % 5 ? .5f : .1f);
					const double t1 = now_us();
					SIKCollideData cld[2];
					for (u32 k = 0; k < 2; ++k)
					{
						ik_foot_geom g; const float x = k ? .1f : -.1f; Fvector p[3];
						me.xform.transform_tiny(p[0], Fvector().set(x, .02f, .19f)); me.xform.transform_tiny(p[1], Fvector().set(x, .02f, -.07f)); me.xform.transform_tiny(p[2], Fvector().set(x + .08f, .02f, .06f));
						g.set(p[0], p[1], p[2]); feet[n * 2 + k].collide(cld[k], g, &me, false);
					}
					const double t2 = now_us();
					times[t * 4] += t1 - t0; times[t * 4 + 1] += t2 - t1;
					// The level mesh alone, for the same lines
					collide::rq_results hits; const double t3 = now_us();
					if (frame % 3 != n % 3) for (auto& i : e.feel_visible)
					{
						Fvector d; d.sub(i.cp_LAST, eye); const float range = d.magnitude(); d.div(range);
						Level().ObjectSpace.RayQueryStatic(hits, collide::ray_defs(eye, d, range, CDB::OPT_CULL, collide::rqtStatic));
					}
					times[t * 4 + 2] += now_us() - t3;

					note& w = notes[n];
					// The order of the items follows the addresses of the objects: write them by number
					std::map<u32, note> by_number;
					for (auto& i : e.feel_visible)
					{
						note& m = by_number[u32(std::find(all.begin(), all.end(), i.O) - all.begin())];
						m.add(i.Cache); m.add(i.cp_LP); m.add(i.cp_LAST); m.add(i.cp_LR_src); m.add(i.cp_LR_dst); m.add(i.fuzzy); m.add(i.Cache_vis); m.add(u32(i.bone_id));
					}
					for (auto& m : by_number) { w.add(m.first); w.words.insert(w.words.end(), m.second.words.begin(), m.second.words.end()); }
					for (auto& c : cld) { w.add(c.m_plane); w.add(u32(c.collided)); w.add(u32(c.m_collide_point)); }

					// Drops of rain, as Rain.cpp sends them
					Fvector from[20], down[20]; collide::rq_result drop[20];
					for (u32 i = 0; i < 20; ++i)
					{
						from[i] = all[points() % all.size()]->xform.c; from[i].add(Fvector().set(real(points, -9, 9), 15, real(points, -9, 9)));
						down[i].set(real(points, -.3f, .3f), -1, real(points, -.3f, .3f)); down[i].normalize();
					}
					const double t4 = now_us();
					for (u32 i = 0; i < 20; ++i) Level().ObjectSpace.RayPick(from[i], down[i], 30, collide::rqtBoth, drop[i], &me);
					times[t * 4 + 3] += now_us() - t4;
					for (auto& q : drop) { w.add(q.O ? u32((person*)q.O - objects) : ~0u); w.add(q.range); w.add(q.element); }

					// Rays of all kinds
					for (u32 i = 0; i < 30; ++i)
					{
						Fvector from = i % 2 ? eye : all[points() % all.size()]->xform.c, to = all[points() % all.size()]->xform.c, d;
						from.y += real(points, 0, 2); to.add(Fvector().set(real(points, -.5f, .5f), real(points, 0, 2), real(points, -.5f, .5f)));
						d.sub(to, from); float range = d.magnitude(); if (range < .01f) continue; d.div(range); range *= real(points, .5f, 2);
						static const collide::rq_target targets[] = {collide::rqtBoth, collide::rqtStatic, collide::rqtObject, collide::rq_target(collide::rqtBoth | collide::rqtObstacle), collide::rqtObstacle};
						const collide::rq_target tgt = targets[points() % 5]; CObject* skip = points() % 2 ? &me : nullptr;
						auto number = [&](CObject* o) { return o ? u32(std::find(all.begin(), all.end(), o) - all.begin()) : ~0u; };
						collide::rq_result one; w.add(u32(Level().ObjectSpace.RayPick(from, d, range, tgt, one, skip))); w.add(number(one.O)); w.add(one.range); w.add(one.element);
						w.add(u32(Level().ObjectSpace.RayTest(from, d, range, tgt, nullptr, skip) != 0));
						static const u32 modes[] = {0, CDB::OPT_CULL, CDB::OPT_ONLYFIRST, CDB::OPT_ONLYNEAREST | CDB::OPT_CULL, CDB::OPT_ONLYNEAREST};
						collide::rq_results many; Level().ObjectSpace.RayQuery(many, collide::ray_defs(from, d, range, modes[points() % 5], tgt), nullptr, nullptr, nullptr, skip);
						for (int k = 0; k < many.r_count(); ++k) { const collide::rq_result& q = many.r_begin()[k]; w.add(number(q.O)); w.add(q.range); w.add(q.element); }
					}
				}
			});
		for (auto& t : pool) t.join();
		double a = 0, b = 0, c = 0, d = 0; for (u32 t = 0; t < threads; ++t) { a += times[t * 4]; b += times[t * 4 + 1]; c += times[t * 4 + 2]; d += times[t * 4 + 3]; }
		t_sight.push_back(a); t_feet.push_back(b); t_mesh.push_back(c); t_rain.push_back(d);
		for (note& n : notes) fwrite(n.words.data(), 4, n.words.size(), out);
		for (u32 n = 0; n < people; ++n) if (frame % 3 != n % 3) { items += sight[n]->feel_visible.size(); for (auto& i : sight[n]->feel_visible) visible += i.fuzzy > 0; }
	}
	fclose(out);
	std::sort(t_sight.begin(), t_sight.end()); std::sort(t_feet.begin(), t_feet.end()); std::sort(t_mesh.begin(), t_mesh.end()); std::sort(t_rain.begin(), t_rain.end());
	const double per_frame = double(items) / frames;
	printf("sight %.0f lines a frame, %.0f %% free: %5.2f us a line, the level mesh alone %5.2f; a foot %5.2f; a drop of rain %5.2f (%u threads, sight_rays %d)\n",
		per_frame, 100. * visible / items, t_sight[frames / 2] / per_frame, t_mesh[frames / 2] / per_frame, t_feet[frames / 2] / (people * 2), t_rain[frames / 2] / (people * 20), threads, g_sight_rays);
	return 0;
}
