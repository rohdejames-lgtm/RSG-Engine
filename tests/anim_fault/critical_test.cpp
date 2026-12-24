// CStalkerAnimationManager::global_critical_hit when the weapon in the hands changed after the wound began.
// The answer's idx is the place in the table of global animations: 4 to 21 are "1_critical_hit_head_" to "3_..._legs_right_"
#include "common.h"
#include "animation_motion.h"

template <class T> using xr_vector = std::vector<T>;
#undef VERIFY2
#define VERIFY2(...)
typedef xr_vector<MotionID> ANIM_VECTOR;
struct CAniVector { ANIM_VECTOR A; };
template <class T> struct collection { xr_vector<T> A; };
struct body_animations { collection<CAniVector> m_global; };
struct CStalkerAnimationData { collection<body_animations> m_part_animations; };
enum EBodyState { eBodyStateCrouch, eBodyStateStand };
struct CWeapon { u32 slot; u32 animation_slot() const { return slot; } };
template <class T> T smart_cast(CWeapon* w) { return w; }
struct CInventory { CWeapon* active; CWeapon* ActiveItem() const { return active; } };
struct CAI_Stalker
{
	CInventory i; u32 type; xr_vector<float> weights;
	bool critically_wounded() { return true; }
	CInventory& inventory() { return i; }
	u32 critical_wound_type() const { return type; }
	const xr_vector<float>& critical_wound_weights() const { return weights; }
};
struct CStalkerAnimationPair
{
	MotionID animation() const { return MotionID(); }
	MotionID select(const ANIM_VECTOR& v, const xr_vector<float>*) { return v[0]; }
};
struct CStalkerAnimationManager
{
	CAI_Stalker o; CStalkerAnimationPair g; CStalkerAnimationData* m_data_storage;
	CAI_Stalker& object() { return o; }
	CStalkerAnimationPair& global() { return g; }
	MotionID global_critical_hit();
};
#include "global.inc"

int main(int, char** args)
{
	const std::string what = args[1];
	CStalkerAnimationData data;
	data.m_part_animations.A.resize(2);
	for (int i = 0; i < 23; ++i) data.m_part_animations.A[eBodyStateStand].m_global.A.push_back({{MotionID(0, u16(i))}});
	CStalkerAnimationManager m; m.m_data_storage = &data;
	int answers = 0;
	for (u32 type = 4; type < 10; ++type) for (u32 slot : what == "usual" ? xr_vector<u32>{1, 2, 3} : what == "none" ? xr_vector<u32>{0} : xr_vector<u32>{0, 4, 8, 10})
	{
		CWeapon weapon{slot};
		m.o.type = type; m.o.i.active = what == "none" ? nullptr : &weapon;
		const u32 used = what == "usual" ? slot : what == "none" ? 1 : 2;
		if (m.global_critical_hit().idx != type + 6 * (used - 1)) { printf("FAILED: type %u slot %u\n", type, slot); return 1; }
		++answers;
	}
	printf("%d of %d right\n", answers, answers);
}
