// The engine's functions that write the bone matrices for drawing, cut out by run.sh: after each of them the kept rows
// must be those of the matrices. And a model out of the pool starts like one that was never drawn.
#include "stand_in.h"
#include <xmmintrin.h>
#include "BonePalette.h"

static std::mt19937 generator(11);
static float number(float a, float b) { return std::uniform_real_distribution<float>(a, b)(generator); }
static int whole(int a, int b) { return std::uniform_int_distribution<int>(a, b)(generator); }
static Fmatrix some_matrix()
{
	Fmatrix m; m.setHPB(number(-3.f, 3.f), number(-1.5f, 1.5f), number(-3.f, 3.f));
	m.c.set(number(-9.f, 9.f), number(-9.f, 9.f), number(-9.f, 9.f));
	return m;
}

enum : u16 { BI_NONE = u16(-1) };
#define smart_cast dynamic_cast
static Fmatrix Fidentity;
static int psSkeletonUpdate = 32;
template <class T> static T* xr_alloc(u32 n) { return new T[n]; }
struct Flags64
{
	u64 flags = 0;
	void assign(u64 m) { flags = m; } bool is(u64 m) const { return (flags & m) == m; }
	void set(u64 m, BOOL on) { if (on) flags |= m; else flags &= ~m; }
};
struct CBoneData
{
	u16 id, parent; xr_vector<CBoneData*> children; Fmatrix bind_transform, m2b_transform;
	u16 GetSelfID() const { return id; } u16 GetParentID() const { return parent; }
};
struct CBoneInstance
{
	Fmatrix mTransform, mTransformHidden, mRenderTransform; void (*call)(CBoneInstance*) = nullptr; BOOL overwrite = FALSE;
	void construct() { mTransform.identity(); mTransformHidden.identity(); mRenderTransform.identity(); call = nullptr; overwrite = FALSE; }
	BOOL callback_overwrite() const { return overwrite; } auto callback() const { return call; }
};
struct IKinematics { virtual ~IKinematics() {} };
struct FHierrarhyVisual { void Spawn() {} };
struct CKinematics : FHierrarhyVisual, IKinematics
{
	typedef FHierrarhyVisual inherited;
	typedef std::vector<std::pair<std::string, u16>> accel;
	xr_vector<CBoneData*> all, *bones = &all; accel names, *bone_map_N = &names; CBoneInstance* bone_instances = nullptr;
	Flags64 visimask; u16 iRoot = 0; u32 UCalc_Time = 0, CurrentFrame = 0; int UCalc_Visibox = 0; void* Update_Callback = nullptr;
	struct { int box = 0, sphere = 0; } vis;
	BonePalette palette; xr_atomic_u32 pose_number{1};
#include "pose_changed.inc"

	explicit CKinematics(u16 count)
	{
		for (u16 i = 0; i < count; ++i)
		{
			CBoneData* b = new CBoneData{i, i ? u16(whole(0, i - 1)) : u16(BI_NONE)}; b->bind_transform = some_matrix(); b->m2b_transform = some_matrix();
			if (i) all[b->parent]->children.push_back(b);
			all.push_back(b); names.push_back({"bone" + std::to_string(i), i}); visimask.set(u64(1) << i, TRUE);
		}
		IBoneInstances_Create();
	}
	~CKinematics() { delete[] bone_instances; for (CBoneData* b : all) delete b; }
	u16 LL_BoneCount() const { return u16(all.size()); }
	CBoneData& LL_GetData(u16 b) { return *all[b]; }
	CBoneInstance& LL_GetBoneInstance(u16 b) { return bone_instances[b]; }
	const Fmatrix& LL_GetTransform(u16 b) { return bone_instances[b].mTransform; }
	BOOL LL_GetBoneVisible(u16 b) { return visimask.is(u64(1) << b); }
	u16 LL_BoneID(const std::string& n) { for (auto& x : names) if (x.first == n) return x.second; return BI_NONE; }
	void LL_SetBoneRoot(u16 b) { iRoot = b; } void ClearWallmarks() {} void Visibility_Invalidate() {}
	void CalculateBones(BOOL)
	{
		Bone_Calculate(all[iRoot], &Fidentity);
		palette.current(bone_instances, LL_BoneCount(), pose_number); // drawn by another thread at this moment, in CopyBonesFrom too
	}

	void IBoneInstances_Create(); void CalculateBones_Invalidate(); void Spawn(); bool CopyBonesFrom(IKinematics* _from);
	void LL_SetBoneVisible(u16 bone_id, BOOL val, BOOL bRecursive); void LL_SetBonesVisible(u64 mask);
	void BuildBoneMatrix(const CBoneData* bd, CBoneInstance& bi, const Fmatrix* parent, u8 mask);
	void CLBone(const CBoneData* bd, CBoneInstance& bi, const Fmatrix* parent, u8 mask);
	void Bone_Calculate(CBoneData* bd, Fmatrix* parent); void calculate_tree(CBoneData* bd, Fmatrix* parent);
};
#include "writers.inc"

static bool fresh(CKinematics& m)
{
	const u32 count = m.LL_BoneCount(); const Fvector4* rows = m.palette.current(m.bone_instances, count, m.pose_number);
	for (u32 b = 0; b < count; ++b) { Fvector4 r[3]; BonePalette::write(m.bone_instances[b].mRenderTransform, r); if (memcmp(r, rows + b * 3, sizeof(r))) return false; }
	return true;
}

int main()
{
	Fidentity.identity();
	CKinematics a(40), b(40), c(17); CKinematics* const models[] = {&a, &b, &c}; size_t tries[6] = {};
	for (int step = 0; step < 6000; ++step)
	{
		CKinematics& m = *models[whole(0, 2)]; const u16 bone = u16(whole(0, m.LL_BoneCount() - 1)); const int what = whole(0, 5);
		if (whole(0, 2) == 0) { ++m.CurrentFrame; m.palette.next_frame(m.bone_instances, m.LL_BoneCount(), m.pose_number); }
		CHECK(fresh(m));
		for (u16 i = 0; i < m.LL_BoneCount(); ++i) // what an animation or a physics callback leaves; the drawn matrices follow
			if (what == 0 || what == 4) { m.all[i]->bind_transform = some_matrix(); m.bone_instances[i].overwrite = whole(0, 5) == 0; }
		switch (what)
		{
		case 0: m.CalculateBones(TRUE); break;
		case 1: m.LL_SetBoneVisible(bone, whole(0, 1), whole(0, 1)); break;
		case 2: m.LL_SetBonesVisible(generator() | u64(generator()) << 32); break;
		case 3: m.CopyBonesFrom(models[whole(0, 2)]); break;
		case 4: m.Bone_Calculate(m.all[bone], &Fidentity); break; // only a limb, as the IK of the legs does
		case 5:
			if (whole(0, 9)) continue;
			m.Spawn(); CHECK(fresh(m) && m.CurrentFrame == 0); m.CalculateBones(TRUE); ++m.CurrentFrame;
			m.palette.next_frame(m.bone_instances, m.LL_BoneCount(), m.pose_number);
			CHECK(!memcmp(m.palette.previous(), m.palette.current(m.bone_instances, m.LL_BoneCount(), m.pose_number), m.LL_BoneCount() * 48)); // it has not moved
		}
		CHECK(fresh(m)); ++tries[what];
	}
	for (size_t t : tries) CHECK(t > 50);
	const u32 begin = a.pose_number; std::vector<std::thread> pool;
	for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (int i = 0; i < 100000; ++i) a.pose_changed(); });
	for (std::thread& t : pool) t.join();
	CHECK(a.pose_number - begin == 400000);
	std::printf("rows right after each of the 6 ways to change a pose; no change lost with 4 threads\n");
}
