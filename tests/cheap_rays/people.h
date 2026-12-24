// People and things with bones and shapes, that walk about
#pragma once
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
