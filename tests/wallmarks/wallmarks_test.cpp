// Bullet marks on bodies: the code before (one after the other, every vertex of every face skinned) and now
// (SkinnedVertexCache; mt_wallmarks 0 and 1 with 1 to 8 threads) must give the same marks, bit by bit.
#include "stand_in.h"

namespace before
{
#include "model.inc"
#include "before.inc"
#include "glue.inc"
}
#define NOW
namespace now
{
#include "model.inc"
#include "now.inc"
#include "glue.inc"
}

static std::mt19937 generator(5);
static float number(float a, float b) { return std::uniform_real_distribution<float>(a, b)(generator); }
static int whole(int a, int b) { return std::uniform_int_distribution<int>(a, b)(generator); }

static Fmatrix some_matrix(float reach)
{
	Fmatrix m;
	m.setHPB(number(-3.f, 3.f), number(-1.5f, 1.5f), number(-3.f, 3.f));
	m.c.set(number(-reach, reach), number(-reach, reach), number(-reach, reach));
	return m;
}

// A body: a column of bones, each with a tube of triangles around it whose vertices hang on up to four of them
struct body
{
	enum { bone_count = 12, around = 24, rings = 14 };
	std::vector<CBoneData> bones;
	std::vector<CBoneInstance> instances;
	std::vector<vertBoned1W> v1;
	std::vector<vertBoned2W> v2;
	std::vector<vertBoned3W> v3;
	std::vector<vertBoned4W> v4;
	std::vector<u16> indices[4];
	Fmatrix xform;

	body()
	{
		xform = some_matrix(50.f);
		for (int b = 0; b < bone_count; ++b)
		{
			CBoneInstance i;
			i.mTransform = some_matrix(.03f);
			i.mTransform.setHPB(number(-.2f, .2f), number(-.2f, .2f), number(-.2f, .2f));
			i.mTransform.c.set(number(-.02f, .02f), b * .15f, number(-.02f, .02f));
			Fmatrix bind;
			bind.translate(0.f, -b * .15f, 0.f);
			i.mRenderTransform.mul_43(i.mTransform, bind);
			instances.push_back(i);
			CBoneData d;
			d.visible = whole(0, 15) != 0;
			d.shape.flags.flag = whole(0, 15) == 0;
			d.obb.m_rotate.identity();
			d.obb.m_translate.set(0.f, 0.f, 0.f);
			d.obb.m_halfsize.set(.25f, .2f, .25f);
			d.child_faces.resize(4);
			bones.push_back(d);
		}
		const int height = bone_count * rings / 4;
		for (int child = 0; child < 4; ++child)
		{
			for (int y = 0; y <= height; ++y)
				for (int a = 0; a < around; ++a)
				{
					const float at = (child * height + y) * .15f / rings * 4.f / 4.f * 1.f;
					const float turn = a * PI_MUL_2 / around;
					const float r = .18f + .02f * _sin(turn * 5.f);
					Fvector p;
					p.set(r * _cos(turn), at, r * _sin(turn));
					u16 m[4];
					const int main = std::min(int(at / .15f), bone_count - 1);
					for (int i = 0; i < 4; ++i)
						m[i] = u16(std::max(0, std::min(main + i - 1, bone_count - 1)));
					float w[4];
					float sum = 0.f;
					for (float& x : w)
						sum += x = number(.1f, 1.f);
					for (float& x : w)
						x /= sum;
					vertBoned1W a1; a1.P = p; a1.matrix = u32(main); v1.push_back(a1);
					vertBoned2W a2; a2.P = p; a2.matrix0 = m[0]; a2.matrix1 = m[1]; a2.w = w[0]; v2.push_back(a2);
					vertBoned3W a3; a3.P = p; vertBoned4W a4; a4.P = p;
					for (int i = 0; i < 4; ++i) { if (i < 3) a3.m[i] = m[i]; a4.m[i] = m[i]; }
					for (int i = 0; i < 3; ++i) { if (i < 2) a3.w[i] = w[i]; a4.w[i] = w[i]; }
					v3.push_back(a3); v4.push_back(a4);
				}
			for (int y = 0; y < height; ++y)
				for (int a = 0; a < around; ++a)
				{
					const int base = child * (height + 1) * around;
					const u16 q[4] = {u16(base + y * around + a), u16(base + y * around + (a + 1) % around),
						u16(base + (y + 1) * around + a), u16(base + (y + 1) * around + (a + 1) % around)};
					const int main = std::min(int((child * height + y) * .15f / rings / .15f), bone_count - 1);
					for (int half = 0; half < 2; ++half)
					{
						const u16 face = u16(indices[child].size() / 3);
						const u16 t[2][3] = {{q[0], q[2], q[1]}, {q[1], q[2], q[3]}};
						indices[child].insert(indices[child].end(), t[half], t[half] + 3);
						for (int b = std::max(0, main - 1); b <= std::min(main + 1, bone_count - 1); ++b)
							bones[b].child_faces[child].push_back(face);
					}
				}
		}
	}

	template <class Model, class Skin>
	void copy_to(Model& model, Skin (&skins)[4]) const
	{
		model.bones = bones;
		model.instances = instances;
		for (int i = 0; i < 4; ++i)
		{
			skins[i].Parent = &model;
			skins[i].child = u16(i);
			skins[i].indices = indices[i];
			model.children.push_back(&skins[i]);
		}
		skins[0].Vertices1W.data = v1;
		skins[1].Vertices2W.data = v2;
		skins[2].Vertices3W.data = v3;
		skins[3].Vertices4W.data = v4;
	}
};

struct shot { int target; Fvector start, dir; ref_shader shader; float size; int clear; };

template <class Model>
static std::vector<unsigned char> bytes(const std::vector<std::unique_ptr<Model>>& models)
{
	std::vector<unsigned char> out;
	const auto put = [&out](const void* p, size_t n) { out.insert(out.end(), (const unsigned char*)p, (const unsigned char*)p + n); };
	for (const auto& m : models)
	{
		const size_t count = m->wallmarks.size();
		put(&count, sizeof(count));
		for (const auto& w : m->wallmarks)
		{
			put(&w->shader, sizeof(w->shader)); put(&w->contact, sizeof(w->contact));
			put(&w->start, 8); put(&w->m_LocalBounds, sizeof(Fsphere)); put(&w->m_Bounds, sizeof(Fsphere));
			for (const auto& f : w->m_Faces)
				put(&f, sizeof(f));
		}
	}
	return out;
}

template <class Model, class Skin>
struct crowd
{
	std::vector<std::unique_ptr<Model>> models;
	std::vector<std::unique_ptr<Skin[]>> skins;
	explicit crowd(const std::vector<std::unique_ptr<body>>& bodies)
	{
		for (const auto& b : bodies)
		{
			models.emplace_back(new Model);
			skins.emplace_back(new Skin[4]);
			b->copy_to(*models.back(), *reinterpret_cast<Skin (*)[4]>(skins.back().get()));
		}
	}
};

int main(int argc, char** argv)
{
	const bool timing = argc > 1;
	std::vector<std::unique_ptr<body>> bodies;
	for (int i = 0; i < 12; ++i)
		bodies.emplace_back(new body);

	crowd<before::CKinematics, before::CSkeletonX> old(bodies);
	std::vector<std::vector<shot>> frames;
	for (int f = 0; f < (timing ? 300 : 40); ++f)
	{
		frames.emplace_back();
		for (int n = timing ? 4 : whole(0, 14); n; --n)
		{
			shot s;
			s.target = whole(0, 11);
			const Fmatrix& x = bodies[s.target]->xform;
			Fvector from, to;
			from.set(number(-3.f, 3.f), number(0.f, 1.8f), number(-3.f, 3.f));
			// Now and then past the body, and twice at the same place
			to.set(number(-.12f, .12f), number(0.f, 1.8f), number(-.12f, .12f));
			if (!whole(0, 9)) to.add(5.f);
			x.transform_tiny(s.start, from);
			Fvector d; d.sub(to, from).normalize();
			x.transform_dir(s.dir, d);
			s.shader = whole(1, 2);
			s.size = number(.03f, .1f);
			s.clear = whole(0, 19) ? -1 : whole(0, 11);
			frames.back().push_back(s);
			if (!whole(0, 4)) frames.back().push_back(s);
		}
	}

	const auto fire = [&](auto& models, bool batch)
	{
		Random.state = 1;
		for (const auto& frame : frames)
		{
			if (batch) now::CKinematics::begin_wallmark_batch();
			for (const shot& s : frame)
			{
				models[s.target]->AddWallmark(&bodies[s.target]->xform, s.start, s.dir, s.shader, s.size);
				if (s.clear >= 0) models[s.clear]->ClearWallmarks();
			}
			if (batch) now::CKinematics::end_wallmark_batch();
		}
	};
	if (timing)
	{
		const auto run = [&](const char* name, auto& models, bool batch)
		{
			double best = 1e9;
			for (int i = 0; i < 5; ++i)
			{
				for (auto& m : models) m->ClearWallmarks();
				const auto t = std::chrono::steady_clock::now();
				fire(models, batch);
				best = std::min(best, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count());
			}
			std::printf("%-26s %7.1f us per mark\n", name, best / (frames.size() * 4.8));
		};
		crowd<now::CKinematics, now::CSkeletonX> fresh(bodies);
		run("before", old.models, false);
		run("now, one after the other", fresh.models, false);
		return 0;
	}

	// The angle is the only thing the batch may do differently (a ray that misses has drawn one); fixed here, checked below
	Random.fixed = true;
	fire(old.models, false);
	const std::vector<unsigned char> expected = bytes(old.models);
	size_t marks = 0, faces = 0;
	for (const auto& m : old.models)
		for (const auto& w : m->wallmarks)
			++marks, faces += w->m_Faces.size();
	CHECK(marks > 50 && faces > 10 * marks);
	{
		crowd<now::CKinematics, now::CSkeletonX> fresh(bodies);
		fire(fresh.models, false);
		CHECK(bytes(fresh.models) == expected);
	}
	std::vector<unsigned char> with_angles;
	for (unsigned threads : {1u, 2u, 3u, 4u, 8u})
	{
		CPU::threads = threads;
		Random.fixed = true;
		crowd<now::CKinematics, now::CSkeletonX> fresh(bodies);
		fire(fresh.models, true);
		CHECK(bytes(fresh.models) == expected);

		Random.fixed = false;
		crowd<now::CKinematics, now::CSkeletonX> turned(bodies);
		fire(turned.models, true);
		if (with_angles.empty()) with_angles = bytes(turned.models);
		CHECK(bytes(turned.models) == with_angles && with_angles != expected);
	}
	{
		// One after the other the angles come from the same places of the sequence as before
		crowd<before::CKinematics, before::CSkeletonX> a(bodies);
		crowd<now::CKinematics, now::CSkeletonX> b(bodies);
		fire(a.models, false);
		fire(b.models, false);
		CHECK(bytes(a.models) == bytes(b.models));
	}

	// The memory of skinned vertices: after its counter of rounds has run out, and with places used twice
	SkinnedVertexCache<int> cache;
	for (int i = 0; i < 140000; ++i)
	{
		cache.begin();
		for (unsigned short v : {7, 7, 4103, 7, 65535})
			CHECK(cache.get(v, [&](int& p) { p = i + v; }) == i + v);
	}
	std::printf("ok: %zu marks left of %zu frames, %zu faces\n", marks, frames.size(), faces);
}
