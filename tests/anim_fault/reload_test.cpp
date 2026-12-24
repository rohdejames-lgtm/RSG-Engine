// CStalkerAnimationManager::weapon_animation with the numbers of reload animations that GAMMA's
// stalker_animation.omf has, for every phase that a reload goes through
#include "common.h"
#include "animation_motion.h"

template <class T> using xr_vector = std::vector<T>;
typedef xr_vector<MotionID> ANIM_VECTOR;
struct CAniVector
{
	ANIM_VECTOR A;
};
template <class T> struct collection
{
	xr_vector<T> A;
};
struct CStalkerAnimationState
{
	collection<collection<CAniVector>> m_torso;
};
struct CStalkerAnimationData
{
	collection<CStalkerAnimationState> m_part_animations;
};

enum EBodyState { eBodyStateCrouch, eBodyStateStand };
enum { eMentalStateDanger, eMentalStateFree, eMentalStatePanic };
enum { eMovementTypeWalk, eMovementTypeRun, eMovementTypeStand };
struct stalker_movement_manager_smart_cover
{
	int mental_state() const { return eMentalStateDanger; }
	int movement_type() const { return eMovementTypeStand; }
	float speed(int) const { return 0; }
};
struct physics_support
{
	int movement() { return 0; }
};
struct CAI_Stalker
{
	stalker_movement_manager_smart_cover m;
	physics_support p;
	stalker_movement_manager_smart_cover& movement() { return m; }
	physics_support* character_physics_support() { return &p; }
};
bool fis_zero(float f) { return f == 0; }

struct CWeapon
{
	enum { eIdle, eShowing, eHiding, eHidden, eFire, eFire2, eReload };
#include "weapon_enum.inc"
	EWeaponSubStates phase;
	u32 GetState() const { return eReload; }
	EWeaponSubStates GetReloadState() const { return phase; }
};

struct CStalkerAnimationPair
{
	MotionID select(const ANIM_VECTOR& v) { return v[0]; }
};

const MotionID HELD(0, 999); // what an NPC shows that only holds the weapon
class CStalkerAnimationManager
{
public:
	CStalkerAnimationData data, *m_data_storage = &data;
	CAI_Stalker npc;
	CWeapon weapon, *m_weapon = &weapon;
	CStalkerAnimationPair pair;
	int m_looking_back = 0;
	CAI_Stalker& object() { return npc; }
	CStalkerAnimationPair& torso() { return pair; }
	bool standing() const { return true; }
	bool need_look_back() const { return false; }
	MotionID no_object_animation(const EBodyState&) const { return HELD; }
	MotionID unknown_object_animation(u32, const EBodyState&) const { return HELD; }
	MotionID weapon_animation(u32 slot, const EBodyState& body_state);
};

#include "torso.inc"

// stalker_animation.omf: motions norm_torso_<slot>_reload_* and cr_torso_<slot>_reload_*
const int RELOADS[11] = {0, 1, 1, 1, 1, 0, 0, 0, 1, 3, 3};

int main(int argc, char** argv)
{
	const bool only_three = argc > 1 && !strcmp(argv[1], "three");
	CStalkerAnimationManager m;
	m.data.m_part_animations.A.resize(2);
	int id = 0;
	for (auto& body : m.data.m_part_animations.A)
	{
		body.m_torso.A.resize(11);
		for (int slot = 0; slot < 11; ++slot)
		{
			body.m_torso.A[slot].A.resize(16);
			for (int i = 0; i < RELOADS[slot]; ++i)
				body.m_torso.A[slot].A[4].A.push_back(MotionID(0, id++));
		}
	}

	const CWeapon::EWeaponSubStates phases[] = {CWeapon::eSubstateReloadBegin, CWeapon::eSubstateReloadInProcess,
		CWeapon::eSubstateReloadInProcess, CWeapon::eSubstateReloadEnd, CWeapon::eSubstateReloadUnjam,
		CWeapon::eSubstateReloadInProcessEmptyEnd};
	int asked = 0;
	for (int body = 0; body < 2; ++body)
		for (int slot = 1; slot < 11; ++slot)
		{
			if (only_three && RELOADS[slot] != 3)
				continue;
			const ANIM_VECTOR& set = m.data.m_part_animations.A[body].m_torso.A[slot].A[4].A;
			for (auto phase : phases)
			{
				if (only_three && phase == CWeapon::eSubstateReloadInProcessEmptyEnd)
					continue; // the old code has no answer to it
				m.weapon.phase = phase;
				const MotionID got = m.weapon_animation(slot, EBodyState(body));
				++asked;
				const u32 wanted = phase == CWeapon::eSubstateReloadBegin ? 0 : phase == CWeapon::eSubstateReloadInProcess ? 1 : 2;
				if (set.empty())
					CHECK(got == HELD);
				else
					CHECK(got == (set.size() == 3 ? set[wanted] : set[0]));
			}
		}
	printf("%d questions, every answer is an animation of that weapon\n", asked);
}
