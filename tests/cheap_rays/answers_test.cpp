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

typedef std::mt19937 rng;
static float real(rng& r, float a, float b) { return a + (b - a) * float(r() & 0xffffff) / float(0xffffff); }
static thread_local rng points; // of the calling person and frame, so that threads do not matter

Fvector CObject::get_new_local_point_on_mesh(u16& bone_id)
{
	do bone_id = u16(points() % visual->LL_BoneCount()); while (!visual->LL_GetBoneVisible(bone_id));
	return Fvector().set(real(points, -.1f, .1f), real(points, -.1f, .1f), real(points, -.1f, .1f));
}
Fvector CObject::get_last_local_point_on_mesh(const Fvector& p, u16 bone_id)
{
	Fvector r; visual->LL_GetTransform(bone_id).transform_tiny(r, p); xform.transform_tiny(r); return r;
}

struct person : CGameObject
{
	Fvector base; float yaw = 0; u32 kind = 0;
	std::vector<Fmatrix> pose;

	// A body of 20 bones: boxes, spheres and cylinders of about the size of a man's
	void body(rng& r)
	{
		static const struct { float x, y, z; u32 shape; float a, b, c; } parts[20] = {
			{0, 1, 0, SBoneShape::stBox, .17f, .12f, .1f}, {0, 1.2f, 0, SBoneShape::stBox, .18f, .12f, .12f}, {0, 1.4f, 0, SBoneShape::stBox, .2f, .12f, .13f},
			{0, 1.55f, 0, SBoneShape::stCylinder, .06f, .12f, 0}, {0, 1.7f, 0, SBoneShape::stSphere, .12f, 0, 0}, {0, 1.68f, .05f, SBoneShape::stBox, .07f, .09f, .09f},
			{.2f, 1.45f, 0, SBoneShape::stSphere, .08f, 0, 0}, {-.2f, 1.45f, 0, SBoneShape::stSphere, .08f, 0, 0},
			{.27f, 1.3f, .05f, SBoneShape::stCylinder, .055f, .3f, 0}, {-.27f, 1.3f, .05f, SBoneShape::stCylinder, .055f, .3f, 0},
			{.25f, 1.15f, .2f, SBoneShape::stCylinder, .045f, .28f, 0}, {-.2f, 1.15f, .25f, SBoneShape::stCylinder, .045f, .28f, 0},
			{.2f, 1.15f, .4f, SBoneShape::stBox, .04f, .05f, .09f}, {-.1f, 1.15f, .45f, SBoneShape::stBox, .04f, .05f, .09f},
			{.1f, .7f, 0, SBoneShape::stCylinder, .08f, .42f, 0}, {-.1f, .7f, 0, SBoneShape::stCylinder, .08f, .42f, 0},
			{.1f, .3f, 0, SBoneShape::stCylinder, .06f, .42f, 0}, {-.1f, .3f, 0, SBoneShape::stCylinder, .06f, .42f, 0},
			{.1f, .05f, .06f, SBoneShape::stBox, .05f, .05f, .13f}, {-.1f, .05f, .06f, SBoneShape::stBox, .05f, .05f, .13f}};
		visual = new IKinematics;
		for (auto& p : parts)
		{
			Fmatrix m; m.setHPB(real(r, -.5f, .5f), real(r, -.3f, .3f), real(r, -.3f, .3f)); m.c.set(p.x, p.y, p.z);
			add_bone(m, p.shape, p.a, p.b, p.c);
		}
		visual->bones.push_back(CBoneData()); pose.push_back(Fidentity); // one without a shape
		visual->visible = (u64(1) << visual->bones.size()) - 1;
		visual->vis.box.set(-.5f, 0, -.5f, .5f, 1.85f, .6f); visual->vis.box.getsphere(visual->vis.sphere.P, visual->vis.sphere.R);
	}
	void add_bone(const Fmatrix& m, u32 shape, float a, float b, float c)
	{
		CBoneData d; d.shape.type = u16(shape); d.game_mtl_idx = 0;
		d.shape.box.m_rotate.identity(); d.shape.box.m_translate.set(0, 0, 0); d.shape.box.m_halfsize.set(a, b, c);
		d.shape.sphere.P.set(0, 0, 0); d.shape.sphere.R = a;
		d.shape.cylinder.m_center.set(0, 0, 0); d.shape.cylinder.m_direction.set(0, 1, 0); d.shape.cylinder.m_radius = a; d.shape.cylinder.m_height = b;
		visual->bones.push_back(d); pose.push_back(m);
	}
	// A crate, a pane of glass or a small thing: one to three boxes, some of them scaled
	void thing(rng& r, float size)
	{
		visual = new IKinematics;
		for (u32 i = 0, n = 1 + r() % 3; i < n; ++i)
		{
			Fmatrix m; m.setHPB(real(r, -3, 3), real(r, -.2f, .2f), 0); m.c.set(0, size * (.5f + i), 0);
			if (r() % 4 == 0) { const float s = real(r, .3f, 3); m.i.mul(s); m.j.mul(s); m.k.mul(s); }
			add_bone(m, 1 + r() % 3, size * real(r, .3f, 1), size * real(r, .3f, 1), size * real(r, .1f, 1));
			visual->bones.back().game_mtl_idx = u16(16000 + r() % 3);
		}
		visual->visible = (u64(1) << visual->bones.size()) - 1;
		visual->vis.box.set(-size, 0, -size, size, 3 * size, size); visual->vis.box.getsphere(visual->vis.sphere.P, visual->vis.sphere.R);
	}
	// A zone: spheres and boxes without a visual
	void zone(rng& r)
	{
		xform.setHPB(yaw, 0, 0); xform.c.set(base);
		CCF_Shape* shape = new CCF_Shape(this);
		for (u32 i = 0, n = 1 + r() % 3; i < n; ++i)
		{
			Fsphere ball; ball.P.set(real(r, -2, 2), real(r, 0, 2), real(r, -2, 2)); ball.R = real(r, .3f, 3);
			Fmatrix box; box.setHPB(real(r, -3, 3), real(r, -1, 1), 0); box.i.mul(real(r, .5f, 5)); box.j.mul(real(r, .5f, 5)); box.k.mul(real(r, .5f, 5)); box.c.set(ball.P);
			if (r() % 2) shape->add_sphere(ball); else shape->add_box(box);
		}
		shape->ComputeBounds(); collidable.model = shape;
		Fsphere& s = SpatialComponent->spatial.sphere;
		xform.transform_tiny(s.P, shape->getSphere().P); s.R = shape->getRadius();
	}
	void place(u32 frame, u32 n)
	{
		if (!visual) return; // a zone
		const bool walks = kind == 0 && n % 3;
		// Those who stand hold still for some frames: the last answer about them counts again, unless somebody walks in between
		rng r((walks ? frame : frame / 6 * 6) * 7919 + n);
		xform.setHPB(yaw + (walks ? .02f * frame : 0), 0, 0);
		xform.c.set(base);
		if (walks) xform.c.add(Fvector().set(std::sin(frame * .1f + n) * .8f, 0, std::cos(frame * .13f + n) * .8f));
		visual->transforms = pose;
		if (kind == 0) for (auto& m : visual->transforms) m.c.add(Fvector().set(real(r, -.03f, .03f), real(r, -.03f, .03f), real(r, -.03f, .03f)));
		if (kind == 0 && (walks || frame % 6 == 0) && r() % 50 == 0) visual->visible ^= u64(1) << (r() % 20); // a bone more or less
		Fsphere& s = SpatialComponent->spatial.sphere;
		xform.transform_tiny(s.P, visual->vis.sphere.P); s.R = visual->vis.sphere.R;
	}
};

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

static void write(const note& n) { fwrite(n.words.data(), 4, n.words.size(), out); }

// The level mesh alone: blocks whose sides lie on whole metres, and rays that start there and go along the axes, so
// that they run in the planes of the boxes of the tree (0 * infinity); and others
static bool odd_opaque(const CDB::TRI& t) { return t.material & 1; }
static void whole_metres(rng& r)
{
	std::vector<Fvector> v; std::vector<CDB::TRI> t;
	for (u32 i = 0; i < 400; ++i)
	{
		const int x = r() % 40 - 20, y = r() % 12 - 6, z = r() % 40 - 20, a = 1 + r() % 4, b = 1 + r() % 3, c = 1 + r() % 4; const u32 n = u32(v.size());
		for (u32 k = 0; k < 8; ++k) v.push_back(Fvector().set(float(x + (k & 1 ? a : 0)), float(y + (k & 2 ? b : 0)), float(z + (k & 4 ? c : 0))));
		static const u32 sides[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4}, {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
		for (auto& f : sides) { CDB::TRI T; T.dummy = 0; T.material = r() % 4; for (u32 k = 0; k < 3; ++k) T.verts[k] = n + f[k]; t.push_back(T); }
	}
	CDB::MODEL* mesh = new CDB::MODEL; mesh->build(v.data(), int(v.size()), t.data(), int(t.size()));
	CDB::COLLIDER c; note w;
	for (u32 i = 0; i < 60000; ++i)
	{
		Fvector from, d; const u32 kind = r() % 4;
		for (u32 a = 0; a < 3; ++a) from[a] = kind == 3 ? real(r, -25, 25) : (int(r() % 100) - 50) * .5f;
		d.set(0, 0, 0);
		if (kind < 2) d[r() % 3] = r() % 2 ? 1.f : -1.f; // zeros of both signs
		else if (kind == 2) { d.set(float(int(r() % 3) - 1), float(int(r() % 3) - 1), float(int(r() % 3) - 1)); if (d.magnitude() < .5f) d.x = 1; d.normalize(); }
		else { d.set(real(r, -1, 1), real(r, -1, 1), real(r, -1, 1)); d.normalize(); }
		if (r() % 2) for (u32 a = 0; a < 3; ++a) if (d[a] == 0) d[a] = -0.f;
		const float range = r() % 3 ? float(r() % 60) : real(r, 0, 60);
		for (u32 mode : {0u, u32(CDB::OPT_CULL), u32(CDB::OPT_ONLYFIRST), u32(CDB::OPT_ONLYNEAREST), u32(CDB::OPT_ONLYNEAREST | CDB::OPT_CULL), u32(CDB::OPT_ONLYFIRST | CDB::OPT_CULL), 100u, 100u + CDB::OPT_CULL})
		{
			c.ray_options(mode % 100);
			if (mode < 100) c.ray_query(mesh, from, d, range); else c.ray_query_sight(mesh, from, d, range, odd_opaque);
			w.add(c.r_count()); for (int k = 0; k < c.r_count(); ++k) { w.add(c.r_begin()[k].id); w.add(c.r_begin()[k].range); }
		}
	}
	write(w);
}

// Shapes of all sizes, scaled and distorted, near and far, and rays that just touch or miss them, start inside, run
// along a cylinder's axis, are not of length 1 or very long
static void odd_shapes(rng& r)
{
	note w; u32 hits = 0, asked = 0;
	msg_off = true;
	for (u32 i = 0; i < 1500; ++i)
	{
		person o; o.visual = new IKinematics;
		o.xform.setHPB(real(r, -3, 3), real(r, -3, 3), real(r, -3, 3));
		const float far_off = r() % 2 ? 5.f : 900.f; o.xform.c.set(real(r, -far_off, far_off), real(r, -50, 50), real(r, -far_off, far_off));
		if (r() % 8 == 0) { const float s = real(r, .5f, 2); o.xform.i.mul(s); o.xform.j.mul(s); o.xform.k.mul(s); }
		const u32 bones = 1 + r() % 9;
		for (u32 b = 0; b < bones; ++b)
		{
			Fmatrix m; m.setHPB(real(r, -3, 3), real(r, -3, 3), real(r, -3, 3)); m.c.set(real(r, -1, 1), real(r, -1, 1), real(r, -1, 1));
			const u32 kind = r() % 6;
			if (kind == 0) { const float s = real(r, .2f, 3); m.i.mul(s); m.j.mul(s); m.k.mul(s); }
			if (kind == 1) { m.i.mul(real(r, .4f, 2)); m.j.mul(real(r, .4f, 2)); m.k.mul(real(r, .4f, 2)); } // not a right angle left behind o.xform
			if (kind == 2) m.i.mad(m.j, real(r, -.12f, .12f)); // askew
			if (r() % 40 == 0) m.i.mul(0); // cannot be inverted: such a box is disabled
			static const float sizes[] = {.001f, .02f, .1f, .3f, 1, 8}; const float size = sizes[r() % 6];
			o.add_bone(m, 1 + r() % 3, size * real(r, .1f, 1), size * real(r, .1f, 1), size * real(r, .1f, 1));
			if (r() % 9 == 0) { SBoneShape& s = o.visual->bones.back().shape; s.box.m_halfsize.x = 0; s.cylinder.m_height = 0; }
			o.visual->bones.back().shape.box.m_rotate.set(Fmatrix().setHPB(real(r, -3, 3), real(r, -3, 3), 0));
		}
		o.visual->transforms = o.pose; o.visual->visible = (u64(1) << bones) - 1;
		o.visual->vis.sphere.P.set(0, 0, 0); o.visual->vis.sphere.R = 40; o.visual->vis.box.set(-23, -23, -23, 23, 23, 23);
		o.spatial_create(g_SpatialSpace, &o, 0);
		CCF_Skeleton form(&o);
		for (u32 k = 0; k < 60; ++k)
		{
			const u32 b = r() % bones; const SBoneShape& s = o.visual->bones[b].shape;
			Fmatrix bone; bone.mul_43(o.xform, o.visual->transforms[b]);
			// A place on the shape's rim
			Fvector rim, on, centre; Fmatrix turned = bone;
			if (s.type == SBoneShape::stBox) { rim.set(r() % 2 ? 1.f : -1.f, r() % 2 ? 1.f : -1.f, r() % 2 ? 1.f : -1.f); if (r() % 2) rim[r() % 3] = real(r, -1, 1); rim.mul(s.box.m_halfsize); Fmatrix box; s.box.xform_get(box); turned.mul_43(bone, box); }
			else if (s.type == SBoneShape::stSphere) { rim.set(real(r, -1, 1), real(r, -1, 1), real(r, -1, 1)); rim.normalize_safe(); rim.mul(s.sphere.R); }
			else { const float a = real(r, -3.2f, 3.2f); rim.set(std::cos(a) * s.cylinder.m_radius, (r() % 2 ? .5f : -.5f) * s.cylinder.m_height, std::sin(a) * s.cylinder.m_radius); }
			static const float how[] = {0, .5f, .9f, .999f, 1, 1.0001f, 1.001f, 1.01f, 1.1f, 1.5f};
			rim.mul(how[r() % 10]); turned.transform_tiny(on, rim); centre.set(turned.c);
			Fvector from, d; const float away = r() % 3 ? real(r, 0, 3) : r() % 2 ? real(r, 0, 60) : real(r, 0, 300);
			d.set(real(r, -1, 1), real(r, -1, 1), real(r, -1, 1)); d.normalize_safe();
			if (r() % 4 == 0) { d.set(bone.j); d.normalize_safe(); if (r() % 2) { d.add(Fvector().set(real(r, -1, 1), real(r, -1, 1), real(r, -1, 1)).mul(5e-4f)); d.normalize(); } } // along the axis
			if (r() % 6 == 0) { const u32 a = r() % 3; d.set(0, 0, 0); d[a] = r() % 2 ? 1.f : -1.f; }
			from.mad(on, d, -away); if (r() % 8 == 0) from.set(centre); if (r() % 8 == 0) d.invert();
			float range = r() % 2 ? 1000.f : away * real(r, .5f, 2);
			static const float odd_ranges[] = {0, -3, 1e4f, 1e9f}; if (r() % 12 == 0) range = odd_ranges[r() % 4]; // from 1e18 on the test of a sphere overflowed and called misses hits
			static const float lengths[] = {0, .5f, .9999f, 1.000001f, 1.0001f, 2, 40}; if (r() % 8 == 0) d.mul(lengths[r() % 7]);
			static const u32 modes[] = {0, CDB::OPT_CULL, CDB::OPT_ONLYFIRST, CDB::OPT_ONLYNEAREST | CDB::OPT_CULL, CDB::OPT_ONLYNEAREST};
			collide::rq_results found; form._RayQuery(collide::ray_defs(from, d, range, modes[r() % 5], collide::rqtObject), found);
			w.add(found.r_count()); hits += found.r_count() > 0; ++asked;
			for (int n = 0; n < found.r_count(); ++n) { w.add(found.r_begin()[n].range); w.add(found.r_begin()[n].element); }
		}
		delete o.visual;
	}
	msg_off = false; write(w);
	printf("%u of %u rays hit odd shapes; ", hits, asked);
}

#if __has_include("../xrCDB/ray_four_spheres.h") // the engine's files after the change
#define SAME(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

// RayPick with the moving objects found together must be RayPick
static void among(const std::vector<person*>& all, rng& r)
{
	u32 found = 0;
	for (u32 i = 0; i < 3000; ++i)
	{
		static const collide::rq_target targets[] = {collide::rqtBoth, collide::rqtObject, collide::rq_target(collide::rqtBoth | collide::rqtObstacle), collide::rqtShape, collide::rq_target(collide::rqtBoth | collide::rqtShape), collide::rqtStatic};
		const collide::rq_target tgt = targets[r() % 6]; const u32 masks[2] = {CObjectSpace::spatial_types(tgt), 0};
		spatial_ray rays[9]; const u32 count = 1 + r() % 9; Fvector from = all[r() % all.size()]->xform.c; from.y += 1;
		for (u32 k = 0; k < count; ++k)
		{
			spatial_ray& q = rays[k]; q.start.add(from, Fvector().set(real(r, -.2f, .2f), 0, real(r, -.2f, .2f))); q.dir.sub(all[r() % all.size()]->xform.c, q.start); q.dir.y += 1;
			q.range = q.dir.magnitude(); if (q.range < .01f) { q.dir.set(0, -1, 0); q.range = 1; } else q.dir.div(q.range);
			q.range *= real(r, .5f, 2); q.wants = 1; q.skip = nullptr; q.skip_for = 0;
		}
		spatial_ray_answers answers; g_SpatialSpace->q_rays(answers, masks, rays, count, nullptr);
		CObject* without = nullptr;
		for (u32 pass = 0; pass < 2; ++pass)
			for (u32 k = 0; k < count; ++k)
			{
				collide::rq_result a, b;
				const BOOL x = Level().ObjectSpace.RayPick(rays[k].start, rays[k].dir, rays[k].range, tgt, a, without), y = Level().ObjectSpace.RayPickAmong(rays[k].start, rays[k].dir, rays[k].range, tgt, b, without, answers, k);
				SAME(x == y && a.O == b.O && a.range == b.range && a.element == b.element);
				if (a.O) { without = a.O; ++found; }
			}
	}
	SAME(found > 1000);
}

// Objects that are destroyed after the search, before the rays: another thread may do that. High above the level
static std::vector<person*> dying;
static void die(person* o) { o->spatial_unregister(); delete o->collidable.model; o->collidable.model = nullptr; delete o->visual; o->visual = nullptr; delete o; }
struct killer : eyes
{
	Fvector eye;
	killer(CObject* o) : eyes(o) {}
	float feel_vision_mtl_transp(CObject* O, u32 element) override
	{
		const float v = eyes::feel_vision_mtl_transp(O, element);
		for (person* o : dying) die(o);
		dying.clear(); eye.x += 3; // the one who looks may move too: this look goes on from where it began
		return v;
	}
};
static void destroyed(rng& r)
{
	auto put = [&](u32 type, float x, float z, float size, person* o = nullptr)
	{
		if (!o) o = new person; o->kind = 5; o->base.set(x, 500, z); o->visual = new IKinematics; o->add_bone(Fidentity, SBoneShape::stBox, size, size, .1f); o->visual->bones.back().game_mtl_idx = 16002;
		o->visual->visible = 1; o->visual->vis.box.set(-size, -size, -size, size, size, size); o->visual->vis.box.getsphere(o->visual->vis.sphere.P, o->visual->vis.sphere.R);
		o->spatial_create(g_SpatialSpace, o, type); o->place(0, 0); o->collidable.model = new CCF_Skeleton(o); o->spatial_register(); return o;
	};
	const u32 seen = STYPE_VISIBLEFORAI | STYPE_COLLIDEABLE, obstacle = STYPE_OBSTACLE | STYPE_COLLIDEABLE;
	for (u32 kill = 0; kill < 2; ++kill)
		for (int sight = 0; sight < 2; ++sight)
		{
			const int before = g_sight_rays; g_sight_rays = sight;
			person* const two = new person[2]; // the first one is looked at first
			put(seen, 0, 20, .5f, two); put(seen, 10, 20, .5f, two + 1);
			person* me = put(seen, 0, 0, .3f); person* pane = put(obstacle, 0, 10, 2); // lets everything through
			person* crate = put(seen, 5, 10, 2); person* wall = put(obstacle, 5, 11, 2); wall->visual->bones[0].game_mtl_idx = 16000;
			if (kill) dying = {crate, wall};
			killer e(me); e.seen.push_back(two); e.seen.push_back(two + 1); points.seed(1);
			e.eye = me->xform.c; e.feel_vision_update(e.eye, .1f, .5f); SAME(e.eye.x > me->xform.c.x);
			SAME(e.feel_visible.size() == 2 && e.feel_visible[0].O == two && dying.empty());
			SAME(e.feel_visible[0].fuzzy > 0);
			for (auto& i : e.feel_visible) SAME(i.cp_LR_src.x == me->xform.c.x);
			SAME((e.feel_visible[1].fuzzy > 0) == !!kill); // behind the crate, or where it was
			e.feel_vision_clear();

			// The same for a foot's ray
			spatial_ray q; q.start.set(0, 500, 0); q.dir.set(0, 0, 1); q.range = 15; q.wants = 1; q.skip = nullptr; q.skip_for = 0;
			const u32 masks[2] = {CObjectSpace::spatial_types(collide::rqtObject), 0}; spatial_ray_answers answers; collide::rq_result hit;
			g_SpatialSpace->q_rays(answers, masks, &q, 1, me->SpatialComponent.get());
			SAME(Level().ObjectSpace.RayPickAmong(q.start, q.dir, q.range, collide::rqtObject, hit, me, answers, 0) && hit.O == pane);
			die(pane);
			SAME(!Level().ObjectSpace.RayPickAmong(q.start, q.dir, q.range, collide::rqtObject, hit, me, answers, 0) && !hit.O);
			die(me); if (!kill) { die(crate); die(wall); }
			for (u32 i = 0; i < 2; ++i) { two[i].spatial_unregister(); delete two[i].collidable.model; delete two[i].visual; }
			delete[] two; g_sight_rays = before;
		}
}
#else
static void among(const std::vector<person*>&, rng&) {}
static void destroyed(rng&) {}
#endif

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
	person* const objects = new person[600];
	auto put = [&](u32 kind, u32 type, float size)
	{
		person* o = &objects[all.size()]; o->kind = kind; o->alive = kind == 0; o->base = near_by[r() % near_by.size()]; o->yaw = real(r, -3, 3);
		o->spatial_create(g_SpatialSpace, o, type);
		if (kind == 4) o->zone(r);
		else
		{
			if (kind) o->thing(r, size); else o->body(r);
			o->place(0, u32(all.size())); o->collidable.model = new CCF_Skeleton(o);
		}
		o->spatial_register(); all.push_back(o);
	};
	const u32 people = 200;
	for (u32 i = 0; i < people; ++i) put(0, seen | STYPE_REACTTOSOUND, 0);
	for (u32 i = 0; i < 40; ++i) put(1, obstacle | (i % 3 ? 0 : STYPE_VISIBLEFORAI) | (i % 7 ? 0 : STYPE_FEELVISIONIGNORE), real(r, .4f, 1.2f));
	for (u32 i = 0; i < 100; ++i) put(2, seen, real(r, .1f, .4f));
	for (u32 i = 0; i < 20; ++i) put(3, seen | STYPE_FEELVISIONIGNORE, real(r, .1f, .4f));
	for (u32 i = 0; i < 30; ++i) put(4, STYPE_SHAPE | STYPE_COLLIDEABLE, 0);
	// Some stand in one another's feet: these are passed, and the ray goes on behind them
	for (u32 i = 0; i < 25; ++i) all[i * 6 + 3]->base.add(all[i * 6]->base, Fvector().set(real(r, -.2f, .2f), 0, real(r, -.2f, .2f)));
	// Small things under and beside the feet of those who stand, so that toe, heel and side meet different ones
	for (u32 i = 0; i < 120; ++i)
	{
		const person& who = *all[i / 2 * 3]; put(2, seen, real(r, .03f, .2f));
		Fmatrix turned; turned.setHPB(who.yaw, 0, 0); Fvector by; turned.transform_dir(by, Fvector().set((i % 2 ? .1f : -.1f) + real(r, -.08f, .12f), real(r, -.2f, .2f), real(r, -.15f, .25f)));
		all.back()->base.add(who.base, by);
	}

	rng odd(5);
	whole_metres(odd); odd_shapes(odd);
	among(all, odd); destroyed(odd);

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
						static const collide::rq_target targets[] = {collide::rqtBoth, collide::rqtStatic, collide::rqtObject, collide::rq_target(collide::rqtBoth | collide::rqtObstacle), collide::rqtObstacle, collide::rqtShape, collide::rq_target(collide::rqtBoth | collide::rqtShape)};
						const collide::rq_target tgt = targets[points() % 7]; CObject* skip = points() % 2 ? &me : nullptr;
						auto number = [&](CObject* o) { return o ? u32(std::find(all.begin(), all.end(), o) - all.begin()) : ~0u; };
						collide::rq_result one; w.add(u32(Level().ObjectSpace.RayPick(from, d, range, tgt, one, skip))); w.add(number(one.O)); w.add(one.range); w.add(one.element);
						w.add(u32(Level().ObjectSpace.RayTest(from, d, range, tgt, nullptr, skip) != 0));
						// Without the two that were hit first
						xr_vector<CObject*> without; if (one.O) without.push_back(one.O);
						w.add(u32(Level().ObjectSpace.RayPick(from, d, range, tgt, one, without))); w.add(number(one.O)); w.add(one.range); w.add(one.element);
						if (one.O) without.push_back(one.O);
						w.add(u32(Level().ObjectSpace.RayPick(from, d, range, tgt, one, without))); w.add(number(one.O)); w.add(one.range); w.add(one.element);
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
