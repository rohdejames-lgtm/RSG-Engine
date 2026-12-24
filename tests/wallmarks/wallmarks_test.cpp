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
// CWallmarksEngine::UpdateWallmarks for one kind of marks
void update_wallmarks()
{
	struct { std::vector<intrusive_ptr<CSkeletonWallmark>> skeleton_items; } items, *slot = &items;
	for (auto& g : RImplementation.given)
	{
		intrusive_ptr<CSkeletonWallmark> m;
		static_cast<std::shared_ptr<CSkeletonWallmark>&>(m) = std::static_pointer_cast<CSkeletonWallmark>(g.second);
		slot->skeleton_items.push_back(m);
	}
	RImplementation.given.clear();
#include "update.inc"
	for (auto& m : slot->skeleton_items) RImplementation.given.push_back({m->parent, m});
}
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
		model.bone_data = bones;
		model.instances = instances;
		model.bone_instances = model.instances.data();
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

// Marks drawn on bodies in another pose: the same vertices as before, and the place they are tested at is the right one
static void drawn(const std::vector<std::unique_ptr<before::CKinematics>>& old, const std::vector<std::unique_ptr<now::CKinematics>>& fresh)
{
	size_t vertices = 0, near_now = 0, near_before = 0, marks = 0;
	std::vector<FVF::LIT> a(100000), b(100000);
	for (size_t m = 0; m < old.size(); ++m)
	{
		for (size_t i = 0; i < old[m]->instances.size(); ++i)
		{
			CBoneInstance& bone = old[m]->instances[i];
			Fmatrix bind, turn; bind.invert(bone.mTransform); bind.mulB_43(bone.mRenderTransform); turn.setHPB(.3f, .8f, -.2f);
			bone.mTransform.mulA_43(turn); bone.mRenderTransform.mul_43(bone.mTransform, bind);
			fresh[m]->instances[i] = bone;
		}
		CHECK(old[m]->wallmarks.size() == fresh[m]->wallmarks.size());
		for (size_t w = 0; w < old[m]->wallmarks.size(); ++w)
		{
			auto& x = old[m]->wallmarks[w]; auto& y = fresh[m]->wallmarks[w];
			if (x->m_Faces.empty()) continue;
			x->end = y->end = whole(0, 3) ? number(1.f, 60.f) : -1.f; x->start = y->start = number(-60.f, 3.f);
			const Fsphere tested = x->m_Bounds; // what the old code decides with before it draws
			const u32 first = u32(whole(0, int(x->m_Faces.size()) - 1)), count = u32(whole(1, 60));
			FVF::LIT *p = a.data(), *q = b.data();
			old[m]->RenderWallmark(x, p, first, count); fresh[m]->RenderWallmark(y, q, first, count);
			CHECK(p - a.data() == q - b.data() && p > a.data() && !memcmp(a.data(), b.data(), (p - a.data()) * sizeof(FVF::LIT)));
			vertices += p - a.data();
			fresh[m]->PlaceWallmark(*y);
			const auto near_to = [&](const Fsphere& s) { for (FVF::LIT* v = a.data(); v != p; ++v) if (v->p.distance_to(s.P) > s.R + .15f) return false; return true; };
			++marks; near_now += near_to(y->m_Bounds); near_before += near_to(tested);
		}
	}
	std::printf("%zu vertices drawn as before; of %zu marks on moved bodies %zu are tested where they are, %zu by the old code\n", vertices, marks, near_now, near_before);
	CHECK(near_now == marks && near_before < marks / 2);
}

// One place hit 20 times, seen in between: how many marks are left to draw
template <class Model, class Skin> static size_t same_place(const std::vector<std::unique_ptr<body>>& bodies)
{
	RImplementation.given.clear(); ::Random.fixed = true;
	crowd<Model, Skin> c(bodies); size_t at = 0; Fmatrix x; x.translate(0.f, 0.f, 9.f);
	Fvector start, dir; start.set(0.f, .9f, 6.f); dir.set(0.f, 0.f, 1.f);
	for (;; ++at) { c.models[at]->AddWallmark(&x, start, dir, 1, .06f); if (!c.models[at]->wallmarks.empty()) break; } // some bones cannot be hit
	Model& m = *c.models[at]; m.wallmarks.clear();
	for (int i = 0; i < 20; ++i)
	{
		m.AddWallmark(&x, start, dir, 1, .06f); ++RDEVICE.dwFrame; m.CalculateWallmarks();
		CHECK(m.wallmarks.empty() && RImplementation.given.size() == size_t(i + 1));
	}
	// A replaced mark is not drawn; it stays until the next UpdateWallmarks and nobody asks for its body
	const auto drawn_ones = [&] { size_t n = 0; for (auto& g : RImplementation.given) n += !static_cast<decltype(m.wallmarks[0].get())>(g.second.get())->m_Replaced; return n; };
	const size_t left = drawn_ones();
	// Out of view it stays with the body until it is seen again
	x.translate(0.f, 0.f, -9.f); start.set(.01f, .8f, -12.f); m.AddWallmark(&x, start, dir, 1, .06f); ++RDEVICE.dwFrame; m.CalculateWallmarks();
	CHECK(m.wallmarks.size() == 1);
	RDEVICE.fTimeGlobal += 100.f; ++RDEVICE.dwFrame; m.CalculateWallmarks(); CHECK(m.wallmarks.empty()); RDEVICE.fTimeGlobal -= 100.f;
	m.ClearWallmarks();
	std::printf("one place hit 20 times: %zu marks drawn, %zu left behind by a body that is gone\n", left, drawn_ones());
	return left * 100 + drawn_ones();
}

// Bodies that were shot, drawn once and never again: when the time of a mark is over nobody may hold it any more
static void time_over(const std::vector<std::unique_ptr<body>>& bodies)
{
	const float start = RDEVICE.fTimeGlobal;
	RImplementation.given.clear(); ::Random.fixed = true;
	crowd<now::CKinematics, now::CSkeletonX> c(bodies);
	Fmatrix x; x.translate(0.f, 0.f, 9.f);
	std::vector<std::weak_ptr<now::CSkeletonWallmark>> all;
	Fvector from, dir; dir.set(0.f, 0.f, 1.f);
	const auto held = [&] { size_t n = 0; for (auto& m : c.models) n += m->wallmarks.size() + m->drawn_wallmarks.size(); return n; };
	const auto alive = [&] { size_t n = 0; for (auto& w : all) n += !w.expired(); return n; };
	for (int i = 0; i < 400; ++i)
	{
		now::CKinematics& m = *c.models[whole(0, 11)];
		from.set(number(-.1f, .1f), number(0.f, 1.8f), 6.f);
		m.AddWallmark(&x, from, dir, whole(1, 2), .06f, number(1.f, 60.f));
		if (!m.wallmarks.empty()) all.push_back(m.wallmarks.back());
		++RDEVICE.dwFrame; m.CalculateWallmarks();
	}
	now::update_wallmarks(); // the replaced ones go
	const size_t begun = held(); CHECK(begun > 100 && begun == alive() && begun == RImplementation.given.size());
	for (int second = 1; second < 62; ++second)
	{
		RDEVICE.fTimeGlobal = start + second; now::update_wallmarks();
		size_t living = 0; for (auto& w : all) if (auto m = w.lock()) { ++living; CHECK(m->start + m->end >= RDEVICE.fTimeGlobal); }
		CHECK(held() == living && RImplementation.given.size() == living);
	}
	CHECK(held() == 0 && alive() == 0);
	// A mark replaced by one that nobody has seen, then the body goes: the engine must not ask a body that is gone
	RDEVICE.fTimeGlobal = start;
	from.set(0.f, .9f, 6.f);
	for (int i = 0; i < 12; ++i)
	{
		now::CKinematics& m = *c.models[i];
		m.AddWallmark(&x, from, dir, 1, .06f); ++RDEVICE.dwFrame; m.CalculateWallmarks(); m.AddWallmark(&x, from, dir, 1, .06f);
	}
	const size_t orphans = RImplementation.given.size();
	for (auto& m : c.models) { m->ClearWallmarks(); m.reset(); }
	CHECK(orphans && RImplementation.given.size() == orphans);
	RDEVICE.fTimeGlobal = start + 100.f; now::update_wallmarks(); CHECK(RImplementation.given.empty());
	RDEVICE.fTimeGlobal = start;
	std::printf("%zu marks on bodies never drawn again: none held after their time; %zu left by bodies that are gone\n", begun, orphans);
}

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
		drawn(a.models, b.models);
		CHECK((same_place<before::CKinematics, before::CSkeletonX>(bodies)) == 2020);
		CHECK((same_place<now::CKinematics, now::CSkeletonX>(bodies)) == 100);
		time_over(bodies);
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
